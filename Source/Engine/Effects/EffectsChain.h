#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include "DelayEngine.h"
#include "ReverbEngine.h"

// The effects of Swell Keys: voices -> Delay -> Reverb (then the processor applies the master volume).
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
};

class EffectsChain
{
public:
    static constexpr int kSubBlock = 32;   // parameters are refreshed every 32 samples whatever the host block size

    void prepare (double sampleRate);      // allocates (message thread / prepareToPlay), then reset()
    void reset() noexcept;                 // clears every tail; both effects asleep
    // In place. 'right' may be null (mono output: the effects run in stereo and are folded back to mono).
    void process (float* left, float* right, int numSamples, const FxSettings&) noexcept;

    bool isDelayRunning() const noexcept  { return delayStage.running; }
    bool isReverbRunning() const noexcept { return reverbStage.running; }
    bool isDelayProcessing() const noexcept  { return delayStage.running && ! delayStage.idle; }
    bool isReverbProcessing() const noexcept { return reverbStage.running && ! reverbStage.idle; }

    static float dryGain (float mix) noexcept { return juce::jmin (1.0f, 2.0f * (1.0f - mix)); }
    static float wetGain (float mix) noexcept { return juce::jmin (1.0f, 2.0f * mix); }
    // What the effects add to the tail of a note (seconds): echoes down by 60 dB, the reverb's longest band decay.
    static double delayTailSeconds (const DelaySettings&) noexcept;
    static double reverbTailSeconds (const ReverbSettings&) noexcept;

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
    Stage delayStage, reverbStage;
    DelayEngine delay;
    ReverbEngine reverb;
};
}
