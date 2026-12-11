#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>
#include <vector>
#include "../ReverseEngine/ReverseTypes.h"

// Tempo Reverse FX (phase 5, package B). See Documentation/PHASE5_DESIGN.md §2.
//
// The input is recorded continuously into a ring. During segment k the wet signal is segment k-1 played backwards:
// wet(b_k + j) = x(b_k - 1 - j). The reversed audio is therefore one segment late: the future cannot be reversed.
//
// Grid:
//  - G1 (Sync on, transport playing, PPQ known, musical division): the boundaries follow the host's PPQ, sample exact
//    (the first sample at or after the boundary PPQ), anchored on the bars (2 and 4 bar segments start on bars whose
//    index is a multiple of 2 or 4). Segments longer than 16 s are cut at 16 s from the start of their group.
//  - G2 (otherwise): Continuous on = free-running boundaries every S samples from the wake-up or the last jump;
//    Continuous off = a note-on starts a capture of S samples at its own sample, played reversed during the next S.
//  - Continuous off in G1: a segment that holds a note-on is played reversed during the next segment only.
//  - A transport jump (block-start PPQ off the prediction by more than 1/64 beat, or the transport starting) fades the
//    wet out over the crossfade, discards the history and starts a new segment at that sample.
//
// Every start and end of a reversed playback is an equal-power crossfade (1..50 ms; the outgoing playback reads on
// past its segment start, in the ring margin). Optional raised-cosine Fade In (first 30 %) and Fade Out (last 15 %).
//
// Grid Align: the processor reports one segment of latency (latencySamplesFor) and passes the reported value in
// FxContext; the engine delays the dry path by that much (read from the same ring), so that, once the host compensates,
// each segment's reversed audio lands on that same segment. A change of the reported latency crossfades the dry delay
// over 20 ms.
//
// In-place stage with its own on/off gate (20 ms; what was captured while on still comes back reversed after the
// switch-off: spill-over, like the other effects; note-ons are ignored while off). Sleep: once off, the gate closed, no
// latency reported and nothing captured while on left to play (at most 2 S + crossfade + gate after the switch-off),
// the buffer is left untouched and the history is forgotten. Idle: while on, with digital silence in and nothing
// audible left to play, the engine is skipped (ring time stands still); it resumes at the first non-silent sample or
// note-on with the grid where it would have been, so the output is the same as running all along.
//
// Real-time: everything is allocated in prepare(); process() and beginBlock() never allocate, lock or call the system.
// A non-finite input sample is recorded as 0.
namespace swellkeys::fx
{
struct TransportInfo
{
    bool playing = false, hasPpq = false, hasBarStart = false, hasBarCount = false, hasTimeSig = false;
    double ppqAtBlockStart = 0.0, barStartPpq = 0.0, bpm = 120.0;
    bool hostBpm = false;
    juce::int64 barCount = 0;
    int timeSigNum = 4, timeSigDen = 4;
};

struct FxContext                        // per host block, built by the processor
{
    static constexpr int kMaxNoteOns = 64;
    TransportInfo transport;
    const int* noteOnOffsets = nullptr;  // sample offsets of note-ons in this block (<= kMaxNoteOns), ascending
    int numNoteOns = 0;
    int alignLatencySamples = 0;         // latency currently reported to the host
    bool nonRealtime = false;
};

struct TempoReverseSettings
{
    bool on = false;
    int division = reverse::kFxDivisionDefault;   // index into reverse::kFxDivisions
    bool sync = true;
    float freeMs = 500.0f;
    bool continuous = false, fadeIn = true, fadeOut = false;
    float crossfadeMs = 8.0f;
    float mix = 0.5f;
    bool align = false;
};

class TempoReverseEngine
{
public:
    static constexpr double kMaxSegmentSeconds = 16.0, kMaxAlignSeconds = 4.0;
    static constexpr double kMinSegmentSeconds = 0.01, kMaxCrossfadeSeconds = 0.05;
    static constexpr double kGateSeconds = 0.02, kDryDelayGlideSeconds = 0.02;

    void prepare (double sampleRate);                                            // allocates (not the audio thread)
    void reset() noexcept;
    void beginBlock (const FxContext&, int numSamples) noexcept;                 // once per host block, before process()
    void process (float* l, float* r, int n, const TempoReverseSettings&) noexcept;   // in place; successive sub-blocks of that block
    bool isRunning() const noexcept { return running; }                          // false = asleep: process() leaves the buffer untouched
    float segmentPhase() const noexcept { return phase.load (std::memory_order_relaxed); }   // 0..1 position in the current segment (UI), any thread
    static double segmentSeconds (const TempoReverseSettings&, double bpm, int num, int den) noexcept;   // clamped
    static int latencySamplesFor (const TempoReverseSettings&, double bpm, int num, int den, double sr) noexcept;   // one grid segment
    static double gridBpm (double bpm) noexcept;                                                         // tempo of the PPQ grid (1..3000)
    static double gridSegmentSeconds (const TempoReverseSettings&, double bpm, int num, int den) noexcept;   // at gridBpm, clamped
    // What the engine uses outside the PPQ grid: gridSegmentSeconds with Grid Align (it must match the latency), else
    // segmentSeconds (BPM limited to 30..300).
    static double effectiveSegmentSeconds (const TempoReverseSettings&, double bpm, int num, int den) noexcept;

    // Diagnostics (tests, UI).
    bool isIdle() const noexcept { return running && idle; }
    juce::int64 ringFrames() const noexcept { return ringSize; }
    size_t memoryBytes() const noexcept { return ring.size() * sizeof (float) + gateRing.size(); }
    int dryDelaySamples() const noexcept { return dryTo; }
    int activePlaybacks() const noexcept;

private:
    enum class GridMode { none, grid, freeRun, noteAnchored };

    struct Playback   // one reversed segment being played: wet(startT + j) = x(startT - 1 - j)
    {
        bool active = false;
        juce::int64 startT = 0, len = 0;     // len = length of the reversed segment
        juce::int64 endT = 0;                // when its end crossfade starts (startT + len, or earlier when replaced)
        juce::int64 validFrom = 0;           // ring positions before this are history from before a jump: silent
        int xfade = 1, xfadeIn = 1, fadeInLen = 0, fadeOutLen = 0;
    };

    struct GridDef
    {
        int division = -1, num = 4, den = 4;
        double segBeats = 0.0;
        bool operator== (const GridDef& o) const noexcept
        {
            return division == o.division && num == o.num && den == o.den && std::abs (segBeats - o.segBeats) < 1.0e-9;
        }
    };

    void wake (const TempoReverseSettings&, int latency) noexcept;
    void startPlayback (juce::int64 len, int xfadeSamples, const TempoReverseSettings&) noexcept;
    void endAllPlaybacks (int xfadeSamples) noexcept;
    void restartGrid (GridMode, juce::int64 segSamples) noexcept;
    // Something recorded at or before 'lastAudibleT' will still be played (now or later).
    bool pendingAudio (juce::int64 lastAudibleT, bool continuous, bool futureNotes) const noexcept;
    juce::int64 gridKey (double q, double& posInSegment) const noexcept;   // segment key at q; samples since that segment's edge
    void resumeFromIdle (int blockOffsetOfResume, juce::int64 segSamples) noexcept;
    inline size_t ringIndex (juce::int64 pos) const noexcept { return (size_t) (pos % ringSize); }

    double sr = 48000.0;
    bool prepared = false;
    juce::int64 ringSize = 1, maxSegSamples = 1;
    int maxXfadeSamples = 1, maxAlignSamples = 0;
    std::vector<float> ring;                 // interleaved stereo, ringSize frames
    std::vector<juce::uint8> gateRing;       // on/off gate at capture time (0..255), ringSize frames
    std::array<float, 256> gateLut {};

    // State (audio thread).
    bool running = false, idle = false;
    juce::int64 t = 0;                       // samples processed since reset (ring time)
    juce::int64 historyStart = 0;            // wet history before this is discarded (jump, wake)
    juce::int64 dryValidFrom = 0;            // dry delay history before this is stale (wake)
    juce::int64 lastOpenT = -1;              // last sample captured with the gate open
    juce::int64 lastLoudT = -1;              // last sample with non-silent input
    juce::int64 silentRun = 0;               // consecutive digital-silence input samples (idle)
    juce::int64 idleSkipped = 0;             // samples skipped while idle since the grid last restarted (ring time stands still)
    juce::SmoothedValue<float> gate, dryGainS, wetGainS;
    std::array<Playback, 4> playbacks;

    GridMode mode = GridMode::none;
    juce::int64 segStart = 0, segLen = 1;    // current segment (grid and free-running)
    juce::int64 currentKey = 0;
    bool keyInitPending = true, armed = false;
    GridDef lastDef;
    bool captureActive = false;              // note-anchored capture
    juce::int64 captureStart = 0, captureLen = 0;

    // Dry delay (Grid Align).
    int dryFrom = 0, dryTo = 0, dryGlidePos = -1, dryGlideLen = 1;

    // Per host block (beginBlock).
    TransportInfo transport;
    std::array<int, FxContext::kMaxNoteOns> notes {};
    int numNotes = 0, noteCursor = 0;
    int blockLatency = 0, blockOffset = 0;
    bool playingPpq = false, prevPlayingPpq = false, jumpPending = false, startPending = false;
    double predictedPpq = 0.0, bpmReal = 120.0, spb = 24000.0;
    double barStart0 = 0.0, q0 = 0.0;        // q = samples since barStart0 at block offset 0
    juce::int64 barIdx0 = 0;
    int num = 4, den = 4;

    // Grid geometry of the current sub-block (G1).
    double barSamples = 96000.0, segSamplesG = 24000.0;
    int groupBars = 1;
    bool divInBars = false;

    std::atomic<float> phase { 0.0f };
};
}
