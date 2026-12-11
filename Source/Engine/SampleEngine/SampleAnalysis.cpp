#include "SampleAnalysis.h"
#include "SampleDecode.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>
#include <vector>

namespace swellkeys
{
float detectPitchYin (const float* x, int n, double sr, float minHz, float maxHz, float& confidence)
{
    confidence = 0;
    const int W = n / 2;
    const int maxLag = juce::jmin ((int) (sr / minHz) + 2, W - 1);
    const int minLag = juce::jmax (2, (int) (sr / maxHz));
    if (W < 64 || maxLag <= minLag + 2) return 0;

    std::vector<double> d ((size_t) maxLag + 1, 0.0), cmnd ((size_t) maxLag + 1, 1.0);
    for (int tau = 1; tau <= maxLag; ++tau)
    {
        double s = 0;
        for (int i = 0; i < W; ++i) { const double diff = (double) x[i] - (double) x[i + tau]; s += diff * diff; }
        d[(size_t) tau] = s;
    }
    double running = 0;
    for (int tau = 1; tau <= maxLag; ++tau)
    {
        running += d[(size_t) tau];
        cmnd[(size_t) tau] = running > 0 ? d[(size_t) tau] * tau / running : 1.0;
    }
    int best = -1;
    for (int tau = minLag; tau < maxLag; ++tau)
        if (cmnd[(size_t) tau] < 0.15)
        {
            while (tau + 1 < maxLag && cmnd[(size_t) tau + 1] < cmnd[(size_t) tau]) ++tau;
            best = tau; break;
        }
    if (best < 0)
    {
        best = minLag;
        for (int tau = minLag; tau < maxLag; ++tau) if (cmnd[(size_t) tau] < cmnd[(size_t) best]) best = tau;
    }
    double t = best;
    if (best > 1 && best < maxLag)
    {
        const double a = cmnd[(size_t) best - 1], b = cmnd[(size_t) best], c = cmnd[(size_t) best + 1];
        const double den = a - 2 * b + c;
        if (std::abs (den) > 1e-12) t += 0.5 * (a - c) / den;
    }
    confidence = (float) juce::jlimit (0.0, 1.0, 1.0 - cmnd[(size_t) best]);
    return t > 0 ? (float) (sr / t) : 0.0f;
}

float usefulEndThreshold (float peakGain) noexcept
{
    static const float minus60 = juce::Decibels::decibelsToGain (-60.0f);
    static const float minus90 = juce::Decibels::decibelsToGain (-90.0f);
    return juce::jmax (peakGain * minus60, minus90);
}

juce::int64 usefulEndPostRoll (double sampleRate) noexcept
{
    return (juce::int64) std::lround (0.010 * juce::jmax (1.0, sampleRate));
}

juce::int64 computeUsefulEndFromTail (juce::AudioFormatReader& reader, float peakDb, int* chunksRead)
{
    if (chunksRead != nullptr) *chunksRead = 0;
    const auto total = reader.lengthInSamples;
    if (total <= 0 || reader.numChannels == 0) return 0;
    const int numCh = decode::channelsFor (reader);
    const bool i16 = decode::storesInt16 (reader);
    const float thr = usefulEndThreshold (std::isfinite (peakDb) ? juce::Decibels::decibelsToGain (peakDb, -150.0f) : 0.0f);
    const auto postRoll = usefulEndPostRoll (reader.sampleRate);
    constexpr int chunk = kUsefulEndChunkFrames;

    // Values exactly as the RAM decode stores them (same as the analysis copy: int16 / 32768, or sanitised float).
    juce::HeapBlock<juce::int16> s16;
    juce::HeapBlock<int> scratch;
    juce::AudioBuffer<float> fbuf;
    std::vector<std::vector<float>> f32;
    if (i16) { s16.calloc ((size_t) chunk * 2); scratch.calloc ((size_t) chunk * 2); }
    else f32.assign ((size_t) numCh, std::vector<float> ((size_t) chunk));

    for (juce::int64 end = total; end > 0;)
    {
        const auto start = juce::jmax<juce::int64> (0, end - chunk);
        const int n = (int) (end - start);
        if (chunksRead != nullptr) ++*chunksRead;
        if (i16)
        {
            juce::int16* d[2] = { s16.get(), s16.get() + chunk };
            if (! decode::readInt16 (reader, numCh, start, n, scratch.get(), d)) return 0;
            for (int i = n; --i >= 0;)
                for (int c = 0; c < numCh; ++c)
                    if (std::abs ((float) d[c][i] * (1.0f / 32768.0f)) >= thr) return juce::jmin (total, start + i + 1 + postRoll);
        }
        else
        {
            float* d[2] = { f32[0].data(), f32[(size_t) (numCh - 1)].data() };
            if (! decode::readFloat (reader, numCh, start, n, fbuf, d)) return 0;
            for (int i = n; --i >= 0;)
                for (int c = 0; c < numCh; ++c)
                    if (std::abs (d[c][i]) >= thr) return juce::jmin (total, start + i + 1 + postRoll);
        }
        end = start;
    }
    return juce::jmin (total, postRoll);   // nothing useful (silent file): same value as analyseSample
}

SampleAnalysis analyseSample (const float* const* ch, int numCh, juce::int64 numFrames, double sr, int rootNote)
{
    SampleAnalysis a;
    a.done = true;
    if (numFrames <= 0 || numCh <= 0) return a;
    const auto n = (size_t) numFrames;

    std::vector<float> env (n), mono (n);
    float peak = 0;
    for (size_t i = 0; i < n; ++i)
    {
        float m = 0, s = 0;
        for (int c = 0; c < numCh; ++c) { const float v = ch[c][i]; m = juce::jmax (m, std::abs (v)); s += v; }
        env[i] = m; mono[i] = s / (float) numCh;
        peak = juce::jmax (peak, m);
    }
    a.peakDb = juce::Decibels::gainToDecibels (peak, -150.0f);

    // Onset: first frame above -50 dB relative to the peak (and above -80 dBFS absolute), minus 0.5 ms of pre-roll
    // so the very first wavefront is kept. Nothing audible is removed.
    const float thr = juce::jmax (peak * 0.0031623f, 0.0001f);
    size_t onset = 0;
    while (onset < n && env[onset] < thr) ++onset;
    if (onset >= n) onset = 0;
    const auto preRoll = (size_t) (0.0005 * sr);
    a.onsetFrame = (juce::int64) (onset > preRoll ? onset - preRoll : 0);

    size_t tail = n;
    while (tail > 0 && env[tail - 1] < 0.0001f) --tail;
    a.tailEndFrame = (juce::int64) tail;

    // Sample Reverse: the reverse starts at the useful end, not seconds of near-silent noise later.
    {
        const float uthr = usefulEndThreshold (peak);
        size_t last = n;
        while (last > 0 && env[last - 1] < uthr) --last;   // 'last' = index of the last useful frame + 1 (0 = none)
        a.usefulEndFrame = juce::jmin ((juce::int64) n, (juce::int64) last + usefulEndPostRoll (sr));
    }

    const size_t rmsLen = juce::jmin (n - onset, (size_t) (0.4 * sr));
    double acc = 0;
    for (size_t i = 0; i < rmsLen; ++i) for (int c = 0; c < numCh; ++c) acc += (double) ch[c][onset + i] * ch[c][onset + i];
    a.attackRmsDb = rmsLen > 0 ? (float) (10.0 * std::log10 (acc / (double) (rmsLen * (size_t) numCh) + 1e-30)) : -150.0f;

    if (rootNote >= 0)
    {
        const float expected = 440.0f * std::pow (2.0f, (float) (rootNote - 69) / 12.0f);
        const auto start = onset + (size_t) (0.08 * sr);
        const int len = (int) juce::jmin<double> (juce::jmax (0.12 * sr, 8.0 * sr / expected), 0.5 * sr);
        if (start + (size_t) len < n)
        {
            float conf = 0;
            const float hz = detectPitchYin (mono.data() + start, len, sr, expected / 2.3f, juce::jmin (expected * 2.3f, (float) sr * 0.45f), conf);
            a.detectedHz = hz;
            a.pitchConfidence = conf;
            if (hz > 0)
            {
                const float cents = 1200.0f * std::log2 (hz / expected);
                a.octaveOffset = (int) std::lround (cents / 1200.0f);
                a.centsFromRoot = cents - 1200.0f * (float) a.octaveOffset;
            }
        }
    }
    return a;
}
}
