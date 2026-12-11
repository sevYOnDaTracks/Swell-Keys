#pragma once
#include <juce_audio_basics/juce_audio_basics.h>

// Reverse Reverb (phase 5, package C): a real reverse reverb by zero-latency convolution with a generated, rising,
// stereo-decorrelated noise IR (post-swell: it rises after each note, then cuts). Wet-only engine run by
// EffectsChain::runStage. The IR is rebuilt on the engine's own worker thread. See Documentation/PHASE5_DESIGN.md §3.
//
// SCAFFOLD STATE: process() outputs silence, isImpulseReady() is true, envelopeAt() and tailSeconds() return 0.
namespace swellkeys::fx
{
struct ReverseReverbSettings
{
    float lengthSeconds = 2.0f;   // 0.2 .. 8 s (Sync is resolved by the processor)
    float predelayMs = 0.0f;      // 0 .. 500 ms
    float tone = 0.6f;            // 0..1
    float fade = 0.2f;            // 0..1
};

class ReverseReverbEngine
{
public:
    static constexpr float kMinLengthSeconds = 0.2f, kMaxLengthSeconds = 8.0f, kMaxPredelayMs = 500.0f;

    ReverseReverbEngine();
    ~ReverseReverbEngine();

    void prepare (double sampleRate, int maxBlock);    // builds and loads the first IR synchronously (not the audio thread)
    void reset() noexcept;
    void wake() noexcept;
    void resumeFromIdle() noexcept;
    void setSettings (const ReverseReverbSettings&) noexcept;   // audio thread
    void process (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept;   // wet only
    void setNonRealtime (bool) noexcept;
    bool isImpulseReady() const noexcept;
    static float envelopeAt (const ReverseReverbSettings&, float tSeconds) noexcept;
    static double tailSeconds (const ReverseReverbSettings&) noexcept;

private:
    double sr = 48000.0;
    JUCE_DECLARE_NON_COPYABLE (ReverseReverbEngine)
};
}
