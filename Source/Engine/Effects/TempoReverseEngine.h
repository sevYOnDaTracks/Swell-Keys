#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include "../ReverseEngine/ReverseTypes.h"

// Tempo Reverse FX (phase 5, package B): the input is recorded continuously; during segment k the wet signal is
// segment k-1 played backwards (one segment late: the future cannot be reversed). Grid locked to the host's bars when
// synced and playing, free-running or note-anchored otherwise. Optional Grid Align reports one segment of latency and
// delays the dry path to match. In-place stage with its own on/off gate and sleep. See Documentation/PHASE5_DESIGN.md §2.
//
// SCAFFOLD STATE: no-op. process() leaves the buffer untouched, isRunning() is false, the statics return 0.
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

    void prepare (double sampleRate);                                            // allocates (not the audio thread)
    void reset() noexcept;
    void beginBlock (const FxContext&, int numSamples) noexcept;                 // once per host block, before process()
    void process (float* l, float* r, int n, const TempoReverseSettings&) noexcept;   // in place; successive sub-blocks of that block
    bool isRunning() const noexcept;                                             // false = asleep: process() leaves the buffer untouched
    float segmentPhase() const noexcept;                                         // 0..1 position in the current segment (UI), any thread
    static double segmentSeconds (const TempoReverseSettings&, double bpm, int num, int den) noexcept;   // clamped
    static int latencySamplesFor (const TempoReverseSettings&, double bpm, int num, int den, double sr) noexcept;

private:
    double sr = 48000.0;
    std::atomic<float> phase { 0.0f };
};
}
