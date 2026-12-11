#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include "DelayEngine.h"
#include "ReverbEngine.h"
#include "TempoReverseEngine.h"
#include "ReverseReverbEngine.h"
#include <array>

// The effects of Swell Keys, in signal order (Documentation/PHASE5_DESIGN.md §4):
//   voices -> Tempo Reverse -> Delay -> Reverse Reverb -> Reverb (then the processor applies the master volume).
// Tempo Reverse reverses the instrument itself, so the echoes and spaces that follow apply to the reversed material.
// It is an in-place stage with its own gate and sleep (its Grid Align owns the dry path); the three others are
// wet-only engines run by the generic stage below.
//
// Each effect is a stage with:
//  - a power switch that crossfades (20 ms): switching on fades the effect's input in and the dry level to the mix
//    value; switching off fades the input out and the dry level back to unity, while the tail already in the effect
//    rings out (spill-over, no cut);
//  - a mix (dry = min (1, 2 (1 - mix)), wet = min (1, 2 mix): the dry signal stays at full level up to 50 %), smoothed;
//  - a sleep state: once an effect is off and its tail has stayed below -120 dBFS for longer than it could hide an
//    echo, it is cleared and skipped (no CPU). With both effects asleep the buffer is not touched (bit-exact dry);
//  - an idle state: an effect that is on, gets digital silence and has a silent tail is skipped too (frozen, not
//    cleared) until sound comes in again.
// Audio thread only (after prepare); no allocation, no lock.
namespace swellkeys::fx
{
struct FxSettings
{
    bool reverbOn = false;
    float reverbMix = 0.25f;    // 0..1
    ReverbSettings reverb;
    bool delayOn = false;
    float delayMix = 0.2f;      // 0..1
    DelaySettings delay;
    TempoReverseSettings tempoReverse;   // on / mix inside (in-place stage)
    bool reverseReverbOn = false;
    float reverseReverbMix = 0.5f;       // 0..1
    ReverseReverbSettings reverseReverb;
};

class EffectsChain
{
public:
    static constexpr int kSubBlock = 32;   // parameters are refreshed every 32 samples whatever the host block size
    static constexpr std::array<const char*, 4> kStageOrder { "tempoReverse", "delay", "reverseReverb", "reverb" };

    // Allocates (message thread / prepareToPlay), then reset(). 'initial': the settings the first block will use, so
    // the Reverse Reverb's first IR (built synchronously here) is the project's, not the defaults'.
    void prepare (double sampleRate, const FxSettings* initial = nullptr);
    // Audio thread, offline only: publishes the Reverse Reverb IR parameters ahead of process(), so the processor can
    // wait (bounded) for the worker to build that IR before rendering.
    void requestReverseReverb (const ReverseReverbSettings& s) noexcept { reverseReverb.requestSettings (s); }
    void reset() noexcept;                 // clears every tail; every effect asleep
    // In place. 'right' may be null (mono output: the effects run in stereo and are folded back to mono).
    // 'context': the host block's transport and note-ons (Tempo Reverse); one call per host block.
    void process (float* left, float* right, int numSamples, const FxSettings&, const FxContext& context = {}) noexcept;
    void setNonRealtime (bool offline) noexcept { reverseReverb.setNonRealtime (offline); }

    bool isDelayRunning() const noexcept  { return delayStage.running; }
    bool isReverbRunning() const noexcept { return reverbStage.running; }
    bool isDelayProcessing() const noexcept  { return delayStage.running && ! delayStage.idle; }
    bool isReverbProcessing() const noexcept { return reverbStage.running && ! reverbStage.idle; }
    bool isTempoReverseRunning() const noexcept  { return tempoReverse.isRunning(); }
    bool isReverseReverbRunning() const noexcept { return reverseReverbStage.running; }
    const TempoReverseEngine& tempoReverseEngine() const noexcept   { return tempoReverse; }
    const ReverseReverbEngine& reverseReverbEngine() const noexcept { return reverseReverb; }

    static float dryGain (float mix) noexcept { return juce::jmin (1.0f, 2.0f * (1.0f - mix)); }
    static float wetGain (float mix) noexcept { return juce::jmin (1.0f, 2.0f * mix); }
    // What the effects add to the tail of a note (seconds): echoes down by 60 dB, the reverb's longest band decay.
    static double delayTailSeconds (const DelaySettings&) noexcept;
    static double reverbTailSeconds (const ReverbSettings&) noexcept;
    // Tempo Reverse: the last segment comes back reversed one segment later (2 segments) plus the Grid Align latency.
    static double tempoReverseTailSeconds (const TempoReverseSettings&, double bpm, int num, int den, int latencySamples, double sampleRate) noexcept;
    static double reverseReverbTailSeconds (const ReverseReverbSettings& s) noexcept { return ReverseReverbEngine::tailSeconds (s); }

private:
    struct Stage
    {
        juce::SmoothedValue<float> on, dry, wet;
        bool running = false, idle = false;
        int quietSamples = 0;
    };
    template <typename Engine>
    void runStage (Stage&, Engine&, bool on, float mix, int holdSamples, float* l, float* r, int n) noexcept;

    double sr = 48000.0;
    bool prepared = false;
    Stage delayStage, reverbStage, reverseReverbStage;
    TempoReverseEngine tempoReverse;
    DelayEngine delay;
    ReverseReverbEngine reverseReverb;
    ReverbEngine reverb;
};
}
