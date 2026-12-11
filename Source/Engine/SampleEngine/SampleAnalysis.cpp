#include "SampleAnalysis.h"
#include <juce_audio_basics/juce_audio_basics.h>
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
