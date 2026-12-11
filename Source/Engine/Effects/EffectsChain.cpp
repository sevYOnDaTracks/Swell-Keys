#include "EffectsChain.h"
#include <cmath>

namespace swellkeys::fx
{
void EffectsChain::prepare (double sampleRate, const FxSettings* initial)
{
    sr = sampleRate;
    tempoReverse.prepare (sampleRate);
    delay.prepare (sampleRate);
    if (initial != nullptr) reverseReverb.requestSettings (initial->reverseReverb);   // its first IR is built from these
    reverseReverb.prepare (sampleRate, kSubBlock);
    reverb.prepare (sampleRate);
    for (auto* s : { &delayStage, &reverseReverbStage, &reverbStage })
    {
        s->on.reset (sampleRate, 0.02);
        s->dry.reset (sampleRate, 0.03);
        s->wet.reset (sampleRate, 0.03);
    }
    prepared = true;
    reset();
}

void EffectsChain::reset() noexcept
{
    if (! prepared) return;
    tempoReverse.reset();
    delay.reset();
    reverseReverb.reset();
    reverb.reset();
    for (auto* s : { &delayStage, &reverseReverbStage, &reverbStage })
    {
        s->running = false;
        s->idle = false;
        s->quietSamples = 0;
        s->on.setCurrentAndTargetValue (0.0f);
    }
}

double EffectsChain::delayTailSeconds (const DelaySettings& d) noexcept
{
    const double t = juce::jlimit (0.001, (double) kMaxDelaySeconds, (double) d.timeSeconds);
    const double fb = juce::jlimit (0.0, (double) kMaxFeedback, (double) d.feedback);
    if (fb < 1.0e-3) return t + 0.05;
    const double repeats = std::ceil (-3.0 / std::log10 (fb));   // repeats until -60 dB
    return juce::jmin (60.0, t * (repeats + 1.0) + 0.05);
}

double EffectsChain::reverbTailSeconds (const ReverbSettings& r) noexcept
{
    return ReverbEngine::decayCeilingSeconds (r) * 1.1 + juce::jlimit (0.0f, ReverbEngine::kMaxPredelayMs, r.predelayMs) * 0.001 + 0.2;
}

double EffectsChain::tempoReverseTailSeconds (const TempoReverseSettings& s, double bpm, int num, int den, int latencySamples, double sampleRate) noexcept
{
    const double latency = sampleRate > 0.0 ? juce::jmax (0, latencySamples) / sampleRate : 0.0;
    // The PPQ grid follows the host's real tempo (1..3000 BPM), the free-running segments 30..300 BPM (or the grid's
    // with Grid Align): the longer of the two.
    const double seg = juce::jmax (TempoReverseEngine::segmentSeconds (s, bpm, num, den), TempoReverseEngine::gridSegmentSeconds (s, bpm, num, den));
    return 2.0 * seg + latency;
}

template <typename Engine>
void EffectsChain::runStage (Stage& st, Engine& engine, bool on, float mix, int holdSamples, float* l, float* r, int n) noexcept
{
    if (! st.running)
    {
        if (! on) return;   // asleep: the signal passes untouched
        engine.wake();      // starts clean, on the current settings (no glide from stale values)
        st.running = true;
        st.idle = false;
        st.quietSamples = 0;
        st.on.setCurrentAndTargetValue (0.0f);
        st.dry.setCurrentAndTargetValue (dryGain (mix));
        st.wet.setCurrentAndTargetValue (wetGain (mix));
    }
    st.on.setTargetValue (on ? 1.0f : 0.0f);
    st.dry.setTargetValue (dryGain (mix));
    st.wet.setTargetValue (wetGain (mix));

    bool inputSilent = true;
    for (int i = 0; i < n; ++i) inputSilent = inputSilent && l[i] == 0.0f && r[i] == 0.0f;
    if (st.idle)
    {
        if (on && inputSilent)
        {
            // Idle: digital silence in, silent tail: the output is the (silent) dry signal.
            st.on.skip (n); st.dry.skip (n); st.wet.skip (n);
            return;
        }
        st.idle = false;
        st.quietSamples = 0;
        // Settings changed while idle (e.g. the reverb algorithm) take effect at once: nothing is ringing.
        engine.resumeFromIdle();
    }

    float inL[kSubBlock], inR[kSubBlock], wetL[kSubBlock], wetR[kSubBlock], gate[kSubBlock];
    for (int i = 0; i < n; ++i)
    {
        const float g = st.on.getNextValue();
        gate[i] = g;
        inL[i] = l[i] * g;
        inR[i] = r[i] * g;
    }
    engine.process (inL, inR, wetL, wetR, n);
    float peak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float d = st.dry.getNextValue(), w = st.wet.getNextValue();
        const float dm = 1.0f + (d - 1.0f) * gate[i];   // exactly 1 while the effect is off
        l[i] = l[i] * dm + wetL[i] * w;
        r[i] = r[i] * dm + wetR[i] * w;
        peak = juce::jmax (peak, std::abs (wetL[i]), std::abs (wetR[i]));
    }

    const bool offSettled = ! on && ! st.on.isSmoothing();
    const bool onSettled = on && ! st.on.isSmoothing();
    if ((offSettled || (onSettled && inputSilent)) && peak < 1.0e-6f) st.quietSamples += n;
    else st.quietSamples = 0;
    if (st.quietSamples > holdSamples)
    {
        st.quietSamples = 0;
        if (offSettled)
        {
            st.running = false;   // tail gone: skipped from now on (cleared when it wakes up)
        }
        else
            st.idle = true;
    }
}

void EffectsChain::process (float* left, float* right, int numSamples, const FxSettings& s, const FxContext& context) noexcept
{
    if (! prepared || numSamples <= 0) return;
    tempoReverse.beginBlock (context, numSamples);   // every host block (transport tracking), even when everything is off
    // Every host block too: a Length / Tone / Fade / Pre-delay change made while every effect is off is built and
    // installed now (the engine only polls its worker and advances a pending swap on silence: output untouched).
    reverseReverb.setSettings (s.reverseReverb);
    if (! s.tempoReverse.on && ! s.delayOn && ! s.reverseReverbOn && ! s.reverbOn
        && ! tempoReverse.isRunning() && ! delayStage.running && ! reverseReverbStage.running && ! reverbStage.running)
        return;   // bit-exact dry

    delay.setSettings (s.delay);
    reverb.setSettings (s.reverb);
    // How long a silent tail must last before the stage may sleep: longer than any gap between two echoes.
    const int delayHold = (int) ((juce::jmax (s.delay.timeSeconds, delay.currentDelaySeconds()) + 0.1f) * (float) sr);
    const int reverbHold = (int) ((s.reverb.predelayMs * 0.001f + 0.5f) * (float) sr);
    const float delayMix = juce::jlimit (0.0f, 1.0f, s.delayMix), reverbMix = juce::jlimit (0.0f, 1.0f, s.reverbMix);
    // The reverse reverb's swell starts very quietly: it may only sleep after its whole IR (pre-delay + length) passed.
    const double rrLength = juce::jlimit ((double) ReverseReverbEngine::kMinLengthSeconds, (double) ReverseReverbEngine::kMaxLengthSeconds,
                                          (double) s.reverseReverb.lengthSeconds);
    const double rrPredelay = juce::jlimit (0.0, (double) ReverseReverbEngine::kMaxPredelayMs, (double) s.reverseReverb.predelayMs) * 0.001;
    const int reverseReverbHold = (int) ((rrPredelay + rrLength + 0.25) * sr);
    const float reverseReverbMix = juce::jlimit (0.0f, 1.0f, s.reverseReverbMix);

    for (int pos = 0; pos < numSamples; pos += kSubBlock)
    {
        const int n = juce::jmin (kSubBlock, numSamples - pos);
        float l[kSubBlock], r[kSubBlock];
        std::copy (left + pos, left + pos + n, l);
        std::copy ((right != nullptr ? right : left) + pos, (right != nullptr ? right : left) + pos + n, r);
        tempoReverse.process (l, r, n, s.tempoReverse);   // in place, own gate / sleep (untouched while asleep)
        runStage (delayStage, delay, s.delayOn, delayMix, delayHold, l, r, n);
        runStage (reverseReverbStage, reverseReverb, s.reverseReverbOn, reverseReverbMix, reverseReverbHold, l, r, n);
        runStage (reverbStage, reverb, s.reverbOn, reverbMix, reverbHold, l, r, n);
        if (right != nullptr)
        {
            std::copy (l, l + n, left + pos);
            std::copy (r, r + n, right + pos);
        }
        else
            for (int i = 0; i < n; ++i) left[pos + i] = 0.5f * (l[i] + r[i]);
    }
}
}
