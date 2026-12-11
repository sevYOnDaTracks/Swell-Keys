#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <memory>

// Reverse Reverb (phase 5, package C): a real reverse reverb by zero-latency convolution with a generated, rising,
// stereo-decorrelated noise IR (post-swell: it rises after each note, then cuts). Wet-only engine run by
// EffectsChain::runStage. See Documentation/PHASE5_DESIGN.md §3.
//
// The impulse response (built at the host sample rate, never resampled):
//  - pre-delay: leading zeros (0..500 ms);
//  - two independent white-noise sequences (fixed seeds: reproducible), one per channel, so a mono note comes back wide;
//  - a time-varying one-pole low-pass on the noise, fc(t) = toneHz * (0.25 + 0.75 (t/T)^2), toneHz = 2 kHz .. 16 kHz
//    (Tone 0..100 %, exponential): the swell starts dark and brightens, like a natural decay played backwards. The
//    filter's power loss is compensated sample by sample, so the tone changes the colour and not the level curve;
//  - a fixed 120 Hz high-pass (2nd-order Butterworth) against mud;
//  - the gain envelope envelopeAt(): an exponential rise from -60 dB at the pre-delay to 0 dB at the start of the end
//    fade, then a raised-cosine fade to 0 at pre-delay + T (fade length 2 ms at Fade 0 %, 30 % of T at Fade 100 %);
//  - normalised so that white noise at Mix 100 % comes out 6 dB under the input (energy of each channel = 10^(-6/10)).
//
// The convolution, zero latency, in two parts that sum exactly to the IR:
//  - head, IR [0, 2P): juce::dsp::Convolution, NonUniform head 1024 (32-sample sub-blocks), shared message queue;
//  - tail, IR [2P, N): a uniformly partitioned overlap-save convolution of our own with P = ~43 ms (2048 samples at
//    44.1/48 kHz, 4096 at 88.2/96, 8192 at 176.4/192). The tail's output is due 2P after its input, so its
//    multiply-accumulate is spread evenly over each partition period: no CPU burst. (JUCE's own uniform tail does the
//    whole multiply-accumulate of the IR in one sub-block every 1024 samples: measured 2.2 ms bursts and 40 % of the
//    block budget at 192 kHz with an 8 s IR, before this split.) Its input spectra do not depend on the IR, so a new
//    IR applies to the whole history at once (crossfaded over one partition): changing Length / Tone / Fade /
//    Pre-delay while notes ring does not restart their swell. Only the head (first ~85 ms of the IR, the quiet start
//    of the swell) starts empty after a change, crossfaded by JUCE over 50 ms.
//
// Threading:
//  - prepare() (message thread / prepareToPlay) builds the first IR and loads it synchronously: ready at once.
//  - setSettings() (audio thread, once per host block, even while the stage is idle or asleep) publishes changed IR
//    parameters (tolerances: length and pre-delay 1 %, tone and fade 0.5 %) through atomics and a generation counter,
//    and picks up finished IRs.
//  - A worker thread owned by the engine polls every 25 ms (5 ms offline); when the generation changed and at least
//    120 ms passed since its last build (no debounce offline) it builds the IR, splits it (head buffer, tail spectra)
//    and hands it to the audio thread through a lock-free slot. The audio thread passes the head to
//    juce::dsp::Convolution (wait-free, no allocation: JUCE requires loads to be synchronised with process(), so they
//    are made there); JUCE builds that engine on its background queue. The tail switches at the next partition boundary.
//  - Finished packets go back to the worker through a second slot: nothing is freed on the audio thread.
//  - While the stage is idle (silent history), setSettings feeds silence so that a new IR is fully installed before
//    the next note.
// Offline: the processor waits (up to 2 s) until the IR for the block's parameters is built (requestSettings +
// isLatestImpulseBuilt) before rendering it, and prepare() builds the first IR from the project's parameters.
// Known limit (documented): JUCE still builds the new head engine on its background queue, so in an offline bounce
// the head (first ~85 ms of the swell) of an automated Length / Tone / Fade / Pre-delay change crossfades in after
// that wall-clock build; the tail switches at the next partition. Mix and on/off automation are immediate.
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
    static constexpr float kMinToneHz = 2000.0f, kMaxToneHz = 16000.0f, kHighPassHz = 120.0f;
    static constexpr float kNoiseGainDb = -6.0f;          // wet RMS for white noise at Mix 100 %, relative to the input
    static constexpr int kHeadSize = 1024;                // JUCE NonUniform head (the head part's own partitioning)
    static constexpr int kPollMs = 25, kPollMsOffline = 5, kDebounceMs = 120;

    ReverseReverbEngine();
    ~ReverseReverbEngine();

    void prepare (double sampleRate, int maxBlock);    // builds and loads the first IR synchronously (not the audio thread)
    void reset() noexcept;
    void wake() noexcept;
    void resumeFromIdle() noexcept;
    void setSettings (const ReverseReverbSettings&) noexcept;   // audio thread
    // Only publishes the IR parameters (the first half of setSettings): before prepare() (the first IR is then built
    // from them, not from the defaults) or from the audio thread ahead of an offline wait. No allocation, no lock.
    void requestSettings (const ReverseReverbSettings&) noexcept;
    bool isLatestImpulseBuilt() const noexcept;   // any thread: the latest requested IR is built (installed, or waiting to be)
    void process (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept;   // wet only
    void setNonRealtime (bool) noexcept;
    bool isImpulseReady() const noexcept;    // any thread: the latest requested IR runs alone (all crossfades done)
    static float envelopeAt (const ReverseReverbSettings&, float tSeconds) noexcept;
    static double tailSeconds (const ReverseReverbSettings&) noexcept;

    // Diagnostics (tests, any thread).
    int latencySamples() const noexcept;           // the convolution's latency: always 0
    int currentImpulseSamples() const noexcept;    // length of the IR in use (pre-delay + T, in samples)
    int impulseBuildCount() const noexcept;        // IRs built so far (prepare + worker)
    int tailPartitionSamples() const noexcept;     // P (after prepare)
    static ReverseReverbSettings sanitised (const ReverseReverbSettings&) noexcept;
    // The IR exactly as the engine builds it (2 channels, pre-delay + T at 'sampleRate'). Message / worker thread.
    static juce::AudioBuffer<float> buildImpulse (const ReverseReverbSettings&, double sampleRate);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    JUCE_DECLARE_NON_COPYABLE (ReverseReverbEngine)
};
}
