#pragma once
#include "Instrument.h"
#include "../../Library/LibraryScanner/LibraryModel.h"
#include <atomic>
#include <functional>

namespace swellkeys
{
enum class StreamingMode { off, automatic, always };

struct LoadOptions
{
    // Disk streaming (see Documentation/PHASE3_DESIGN.md §5). Looped samples always stay fully in RAM.
    StreamingMode streaming = StreamingMode::automatic;
    int preloadFrames = 65536;                          // frames kept in RAM from each sample's playback start
    juce::int64 streamAboveBytes = (juce::int64) 512 * 1024 * 1024;   // automatic: stream instruments bigger than this (decoded)

    int maxStretchSemitones = 24;           // keys beyond the sampled range are transposed this far at most
    bool loudnessMatch = true;              // bring every instrument to the same attack loudness
    float targetAttackRmsDb = -23.0f;       // reference loudness of a single note (calibrated, see Documentation/TEST_REPORT.md)
    float maxPeakAfterGainDb = -3.0f;       // never push the loudest single note above this (2 dB under the output limiter)
    // Nor the estimated peak of loud playing at velocity 127 (chords / clusters / arpeggios, see below), entering the
    // output limiter (ceiling -1 dBFS sample peak, Engine/Effects/OutputLimiter.h): the limiter takes about 4 dB off
    // those gestures released after 1.5 s, up to about 5 dB when they are held 3 s (sustained partials and effects
    // keep building up), and at most a few tenths of a dB off a ten-note chord at velocity 100 (measured on 3 of 34
    // instruments when held; see Documentation/TEST_REPORT.md).
    float maxLoudPlayingPeakDb = 3.5f;
    float maxGainDb = 12.0f;                // limits of the loudness correction
    bool trimLeadingSilence = true;         // start playback at the analysed onset (files untouched)
    // Sample Reverse (phase 5, package A): when > 0, a streamed sample keeps frames
    // [0, startFrame + max (preloadFrames, reverseResidentSeconds * sampleRate)) in RAM, so reverse heads (RAM only)
    // can read that far. Scaled down to fit kReverseResidentBudgetBytes (at least 1.5 s); the value used goes into
    // Instrument::reverseResidentSeconds. 0 = the normal resident part only.
    double reverseResidentSeconds = 0.0;
    juce::int64 reverseResidentBudgetBytes = (juce::int64) 1024 * 1024 * 1024;   // = kReverseResidentBudgetBytes (tests lower it)
};

// Extra RAM a reverse-resident instrument may use over all its streamed samples.
inline constexpr juce::int64 kReverseResidentBudgetBytes = (juce::int64) 1024 * 1024 * 1024;
inline constexpr double kMinReverseResidentSeconds = 1.5;   // the memory guard never goes below this

// Seconds a reverse-resident load of 'entry' really keeps (LoadOptions::reverseResidentSeconds scaled down so the
// extra RAM over the samples that stream fits LoadOptions::reverseResidentBudgetBytes, at least 1.5 s).
// 0 when opt.reverseResidentSeconds is 0. Estimated from the scanned headers (and cached onsets) before decoding.
double reverseResidentSecondsFor (const InstrumentEntry& entry, const LoadOptions& opt);
// Extra RAM, over the normal preload, of a reverse-resident load keeping 'seconds' (same estimate).
juce::int64 reverseResidentExtraBytes (const InstrumentEntry& entry, const LoadOptions& opt, double seconds);

struct LoadResult
{
    Instrument::Ptr instrument;
    juce::String error;                     // empty on success
    std::vector<std::pair<juce::String, SampleAnalysis>> analyses;   // fresh analysis results for the index cache
};

// Decodes every sample of 'entry' and builds the zones. Runs on a background thread.
// Streaming (LoadOptions::streaming): 'always' streams every sample longer than its playback start + preloadFrames
// (+ a margin), 'automatic' does the same when estimateDecodedBytes(entry) > streamAboveBytes, 'off' never streams.
// Looped samples always stay fully in RAM. A streamed sample keeps frames [0, start + preloadFrames) in RAM; its
// analysis uses the whole file unless the entry carries a cached analysis (SampleEntry::analysis.done), in which
// case only the resident part is read. LoadResult::analyses lists fresh analyses, and cached ones completed with a
// useful end (Sample Reverse) read from the end of the file when the index had none.
// Reverse-resident load (opt.reverseResidentSeconds > 0): streamed samples keep
// [0, start + max (preload, seconds x rate)) in RAM, seconds from reverseResidentSecondsFor().
// 'cancel' is polled between files; 'progress' receives 0..1.
LoadResult loadInstrument (const InstrumentEntry& entry, const juce::File& libraryRoot, const LoadOptions&,
                           std::function<bool()> cancel, std::atomic<float>* progress);

// Peak (dBFS, before the level gain) of loud playing estimated from the decoded samples: short renders at velocity
// 127 of two-hand chords, ten-key clusters in the middle register and pedalled arpeggios, through the key map (round
// robins, layers) with the default envelope. Streamed samples are read past their resident part from their files
// (loader thread only), so RAM, streamed and cached loads agree. Deterministic, a few tens of milliseconds.
// -150 if nothing sounds.
float estimateLoudPlayingPeakDb (const Instrument&);

// The gestures behind that estimate, and the same estimate for any list of gestures (tests: compare with the engine).
struct LoudGesture
{
    static constexpr double kRate = 48000.0;   // the estimate's render rate (frames below)
    struct Note { int key; int at; };          // struck at velocity 127, held to the end of the gesture
    std::vector<Note> notes;
    int length = 0;
};
std::vector<LoudGesture> loudPlayingGestures();
float estimateGesturePeakDb (const Instrument&, const std::vector<LoudGesture>&);

// Decoded size in RAM of every sample of the entry if nothing were streamed (from the scanned headers).
juce::int64 estimateDecodedBytes (const InstrumentEntry&);

// Builds the zones / key map / level of an instrument whose samples are already filled (also used by tests).
void finaliseInstrument (Instrument&, const std::vector<int>& sampleRoots, const std::vector<int>& sampleVelocities,
                         const std::vector<int>& sampleRoundRobins, const std::vector<bool>& sampleIsRelease,
                         const std::vector<float>& sampleTuneCents, const std::vector<SampleAnalysis>&, const LoadOptions&);
}
