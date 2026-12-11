#include "ReverbEngine.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <cmath>

// Adapted from Swell Vintage Reverb's ReverbEngine.h (Swell Audio): see ReverbEngine.h.
namespace swellkeys::fx
{
namespace
{
constexpr float kPi = 3.14159265358979f;

// One algorithm = one complete configuration of the engine (the character of the space).
struct Algorithm
{
    const char* name;
    float minMs, maxMs;          // FDN line lengths at size factor 1: shortest .. longest (density and colour)
    float sizeLo, sizeHi;        // size factor covered by the Size control (scales lines and reflections)
    float diffusion;             // input diffuser feedback
    int diffusers;               // input diffusers (HQ adds two)
    float diffScale;             // diffuser lengths (long = softer, slower attack)
    float modulation;            // tail chorus depth 0..1
    float erLevel, erFeed;       // early reflections: level in the output, feed into the tail
    int erStyle;                 // 0 natural, 1 clustered, 2 slap, 3 lateral, -1 none
    float erSpanMs;              // span of the reflections at size factor 1
    float erGapMs;               // initial time gap before the first reflection at size factor 1 (large in halls)
    float lowFreq, lowMul;       // low band: crossover, decay multiplier
    float highFreq, highMul;     // high band: crossover, decay multiplier (at Damping 50 %)
    float vlfDb;                 // level of the very low frequencies of the tail
    float toneScale;             // roll-off scale (plates are brighter)
    float outGain;               // level match between algorithms
};

constexpr std::array<Algorithm, kReverbAlgorithmCount> algorithms = {{
    //  name        minMs  maxMs  sizeLo sizeHi diff  nDif dScl  mod   erLvl erFd  style span  gap    lowF  lowM  highF highM vlf    tone  out
    { "Room",       9.0f,  33.0f, 0.50f, 1.30f, .60f, 3,   0.7f, .12f, 0.80f, .35f, 0,   45.f, 1.0f,  300.f, 1.00f, 4200.f, .58f, -6.f, 0.95f, 0.80f },
    { "Hall",       24.0f, 79.0f, 0.65f, 1.50f, .72f, 4,   1.0f, .32f, 0.50f, .25f, 3,   75.f, 14.f,  420.f, 1.25f, 3800.f, .62f, -3.f, 0.90f, 0.95f },
    { "Plate",      10.0f, 37.0f, 0.70f, 1.35f, .80f, 6,   0.8f, .28f, 0.00f, .00f, -1,  0.f,  0.0f,  320.f, 0.85f, 6500.f, .92f, -9.f, 1.25f, 1.20f },
    { "Chamber",    16.0f, 53.0f, 0.60f, 1.30f, .78f, 5,   0.9f, .18f, 0.45f, .30f, 1,   55.f, 4.0f,  380.f, 1.10f, 5000.f, .80f, -5.f, 1.10f, 0.95f },
    { "Ambient",    31.0f, 97.0f, 0.60f, 1.50f, .76f, 6,   2.2f, .60f, 0.25f, .15f, 3,   90.f, 7.0f,  350.f, 0.90f, 3200.f, .55f, -8.f, 0.85f, 1.18f },
}};

// Irregular positions of the 16 lines between the shortest and the longest length (no common periods).
constexpr float linePos[16] = { 0.000f, 0.071f, 0.137f, 0.209f, 0.268f, 0.343f, 0.419f, 0.487f,
                                0.553f, 0.631f, 0.694f, 0.761f, 0.829f, 0.883f, 0.942f, 1.000f };
// Normal mode uses every other line (same spread, half the density).
constexpr int normalLines[8] = { 0, 2, 4, 6, 9, 11, 13, 15 };
constexpr float difMs[8] = { 1.31f, 2.17f, 3.83f, 5.71f, 7.43f, 9.97f, 11.3f, 12.9f };
constexpr float signIn[16] = { 1, 1, -1, 1, 1, -1, -1, -1, -1, 1, 1, -1, 1, -1, -1, 1 };

float sizeFactor (const Algorithm& a, float size) noexcept
{
    return a.sizeLo * std::pow (a.sizeHi / a.sizeLo, juce::jlimit (0.0f, 1.0f, size));
}
}

const char* reverbAlgorithmName (int index) noexcept
{
    return algorithms[(size_t) juce::jlimit (0, kReverbAlgorithmCount - 1, index)].name;
}

void ReverbEngine::OnePole::set (float hz, float rate) noexcept
{
    const float g = std::tan (kPi * std::min (hz, rate * 0.45f) / rate);
    G = g / (1.0f + g);
}

void ReverbEngine::Line::init (int maxLen)
{
    int n = 1;
    while (n < maxLen + 8) n <<= 1;
    b.assign ((size_t) n, 0.0f);
    mask = n - 1;
    w = 0;
}

void ReverbEngine::Line::clear() noexcept
{
    std::fill (b.begin(), b.end(), 0.0f);
    w = 0;
}

float ReverbEngine::decayCeilingSeconds (const ReverbSettings& s) noexcept
{
    const auto& a = algorithms[(size_t) juce::jlimit (0, kReverbAlgorithmCount - 1, s.algorithm)];
    return juce::jlimit (0.05f, 60.0f, s.lengthSeconds) * std::max (1.0f, a.lowMul);
}

void ReverbEngine::prepare (double sampleRate)
{
    sr = (float) sampleRate;
    float maxLineMs = 0.0f, maxSpanMs = 0.0f, maxDifMs = 0.0f;
    for (auto& a : algorithms)
    {
        maxLineMs = std::max (maxLineMs, a.maxMs * a.sizeHi);
        maxSpanMs = std::max (maxSpanMs, (a.erSpanMs + a.erGapMs + 2.0f) * a.sizeHi);
        maxDifMs = std::max (maxDifMs, difMs[kMaxDiffusers - 1] * a.diffScale * 1.13f);
    }
    // Room for the modulation (at most 1.1 ms) on top of the longest line.
    maxLineSamples = (maxLineMs + 2.0f) * 0.001f * sr;
    for (auto& l : fdn) l.init ((int) maxLineSamples + 4);
    maxInSamples = (kMaxPredelayMs + maxSpanMs + 4.0f) * 0.001f * sr;
    inL.init ((int) maxInSamples + 4);
    inR.init ((int) maxInSamples + 4);
    for (auto* d : { &difL, &difR })
        for (auto& ap : *d) ap.l.init ((int) ((maxDifMs + 1.0f) * 0.001f * sr) + 4);
    fadeStep = 1.0f / (0.015f * sr);
    glidePre = 1.0 - std::exp (-1.0 / (0.08 * (double) sr));
    glideSize = 1.0f - std::exp (-1.0f / (0.15f * sr));
    prepared = true;
    reset();
}

void ReverbEngine::reset() noexcept
{
    if (! prepared) return;
    active = target;
    applyAlgorithm();
    preSm = predelayTargetSamples();
    sizeSm = sizeFactor (algorithms[(size_t) active.algorithm], target.size);
    widthSm = juce::jlimit (0.0f, 1.5f, target.width);
    fade = 1.0f;
    switching = false;
    gainsDirty = true;
}

void ReverbEngine::wake() noexcept
{
    if (! prepared) return;
    if (target.algorithm != active.algorithm || target.hq != active.hq) { reset(); return; }
    preSm = predelayTargetSamples();
    sizeSm = sizeFactor (algorithms[(size_t) active.algorithm], target.size);
    widthSm = juce::jlimit (0.0f, 1.5f, target.width);
    fade = 1.0f;
    switching = false;
    gainsDirty = true;
}

void ReverbEngine::setSettings (const ReverbSettings& s) noexcept
{
    const bool decayChanged = ! juce::exactlyEqual (s.lengthSeconds, target.lengthSeconds) || ! juce::exactlyEqual (s.damping, target.damping)
                              || ! juce::exactlyEqual (s.tone, target.tone);
    target = s;
    target.algorithm = juce::jlimit (0, kReverbAlgorithmCount - 1, s.algorithm);
    if (decayChanged) gainsDirty = true;
    if (prepared && (target.algorithm != active.algorithm || target.hq != active.hq)) switching = true;
}

void ReverbEngine::applyAlgorithm() noexcept
{
    active.algorithm = juce::jlimit (0, kReverbAlgorithmCount - 1, active.algorithm);
    const auto& a = algorithms[(size_t) active.algorithm];
    numLines = active.hq ? 16 : 8;
    numDiffusers = std::min (kMaxDiffusers, a.diffusers + (active.hq ? 2 : 0));
    const float n = (float) numLines;
    householder = 2.0f / n;
    injGain = 0.35f * std::sqrt (8.0f / n);
    outScale = 0.3f * std::sqrt (8.0f / n) * a.outGain;
    for (int k = 0; k < numLines; ++k)
    {
        const int idx = active.hq ? k : normalLines[k];
        baseLen[(size_t) k] = (a.minMs + (a.maxMs - a.minMs) * linePos[idx]) * 0.001f * sr;
        // Quadrature oscillator per line: slow, different rates (the tail's chorus).
        const float hz = (0.21f + 0.13f * (float) idx * 0.5f) * (0.6f + 0.8f * a.modulation);
        const float w = 2.0f * kPi * hz / sr;
        lfoCos[(size_t) k] = std::cos (w);
        lfoSin[(size_t) k] = std::sin (w);
        lfoC[(size_t) k] = std::cos ((float) idx * 0.77f);
        lfoS[(size_t) k] = std::sin ((float) idx * 0.77f);
        fdn[(size_t) k].clear();
        lowLP[(size_t) k].reset();
        highLP[(size_t) k].reset();
    }
    modDepth = a.modulation * 0.0011f * sr;
    for (int k = 0; k < kMaxDiffusers; ++k)
    {
        auto& l = difL[(size_t) k];
        auto& r = difR[(size_t) k];
        l.len = std::max (2, (int) (difMs[k] * a.diffScale * 0.001f * sr));
        r.len = std::max (2, (int) (difMs[k] * a.diffScale * 1.13f * 0.001f * sr));
        l.g = r.g = a.diffusion;
        l.l.clear();
        r.l.clear();
    }
    erLevel = a.erLevel;
    erFeed = a.erFeed;
    inL.clear();
    inR.clear();
    for (auto* f : { &vlfL, &vlfR, &revL1, &revL2, &revR1, &revR2, &refL1, &refL2, &refR1, &refR2 }) f->reset();
    buildTaps();
    gainsDirty = true;
}

// Deterministic early reflections (four families, as in Swell Vintage Reverb), stored at size factor 1: the read
// position scales with the Size glide, so the pattern breathes with the room instead of jumping.
void ReverbEngine::buildTaps() noexcept
{
    const auto& a = algorithms[(size_t) active.algorithm];
    if (a.erStyle < 0)
    {
        for (auto* taps : { &tapsL, &tapsR }) for (auto& t : *taps) t = {};
        return;
    }
    juce::Random r (active.algorithm * 7919 + 13);
    const float span = a.erSpanMs * 0.001f * sr, gap = a.erGapMs * 0.001f * sr;
    const int style = a.erStyle;
    for (int side = 0; side < 2; ++side)
    {
        auto& taps = side ? tapsR : tapsL;
        float energy = 0.0f;
        for (int k = 0; k < (int) taps.size(); ++k)
        {
            const float u = ((float) k + r.nextFloat()) / (float) taps.size();
            const float t = style == 0 ? std::pow (u, 1.4f) : style == 1 ? 0.7f * std::pow (u, 2.2f) : style == 2 ? u : std::pow (u, 1.1f);
            auto& tap = taps[(size_t) k];
            tap.d = 1.0f + gap + t * span + (side ? r.nextFloat() * 0.002f * sr : 0.0f);
            tap.g = std::exp (-2.2f * t) * (0.55f + 0.45f * r.nextFloat()) * (r.nextBool() ? 1.0f : -1.0f);
            if (style == 2 && k % 3) tap.g *= 0.25f;
            tap.cross = style == 3 ? k % 2 == 0 : r.nextFloat() < 0.3f;
            energy += tap.g * tap.g;
        }
        const float scale = 0.8f / std::sqrt (energy + 1e-9f);
        for (auto& t : taps) t.g *= scale;
    }
}

void ReverbEngine::updateGains() noexcept
{
    const auto& a = algorithms[(size_t) active.algorithm];
    const float rt = juce::jlimit (0.05f, 60.0f, target.lengthSeconds);
    const float damp = juce::jlimit (0.0f, 1.0f, target.damping);
    lowFreq = a.lowFreq;
    lowMul = a.lowMul;
    highMul = juce::jlimit (0.12f, 1.0f, a.highMul * std::exp2 ((0.5f - damp) * 2.0f));
    highFreq = juce::jlimit (500.0f, sr * 0.4f, a.highFreq * std::exp2 ((0.5f - damp) * 1.2f));
    const float rtLow = juce::jlimit (0.05f, 60.0f, rt * lowMul), rtHigh = juce::jlimit (0.05f, 60.0f, rt * highMul);
    for (int k = 0; k < numLines; ++k)
    {
        const float s = baseLen[(size_t) k] * sizeSm / sr;
        const float gm = std::pow (10.0f, -3.0f * s / rt), gl = std::pow (10.0f, -3.0f * s / rtLow), gh = std::pow (10.0f, -3.0f * s / rtHigh);
        float mid = std::min (gm, 0.9995f);
        const float lr = std::min (gl, 0.9995f) / mid, hr = std::min (gh, 0.9995f) / mid;
        // Both shelves boosting at once could push a band above unity: the loop stays strictly lossy.
        const float bound = mid * std::max (1.0f, lr) * std::max (1.0f, hr);
        if (bound > 0.9995f) mid *= 0.9995f / bound;
        gainMid[(size_t) k] = mid;
        lowRatio[(size_t) k] = lr;
        highRatio[(size_t) k] = hr;
        lowLP[(size_t) k].set (lowFreq, sr);
        highLP[(size_t) k].set (highFreq, sr);
    }
    vlfGain = juce::Decibels::decibelsToGain (a.vlfDb, -60.0f);
    vlfL.set (120.0f, sr); vlfR.set (120.0f, sr);
    rollRev = juce::jlimit (800.0f, sr * 0.45f, a.toneScale * 1200.0f * std::pow (15.0f, juce::jlimit (0.0f, 1.0f, target.tone)));
    for (auto* f : { &revL1, &revL2, &revR1, &revR2 }) f->set (rollRev, sr);
    for (auto* f : { &refL1, &refL2, &refR1, &refR2 }) f->set (std::min (rollRev * 1.5f, sr * 0.45f), sr);
    // Level match: with the same RT, short lines recirculate more often and build a louder tail (the steady-state
    // energy grows like RT / line length). Scaling by the square root of the mean line length keeps every algorithm
    // and every Size at the same loudness.
    float meanMs = 0.0f;
    for (int k = 0; k < numLines; ++k) meanMs += baseLen[(size_t) k] * sizeSm;
    meanMs = meanMs / (float) numLines * 1000.0f / sr;
    lateScale = outScale * std::sqrt (meanMs / 40.0f);
    sizeAtGains = sizeSm;
    gainsDirty = false;
}

void ReverbEngine::process (const float* xl, const float* xr, float* outL, float* outR, int n) noexcept
{
    if (! prepared)
    {
        std::fill (outL, outL + n, 0.0f);
        std::fill (outR, outR + n, 0.0f);
        return;
    }
    // A pending algorithm / HQ change takes effect once the fade-out is complete.
    if (switching && fade <= 0.0f)
    {
        active.algorithm = target.algorithm;
        active.hq = target.hq;
        applyAlgorithm();
        sizeSm = sizeFactor (algorithms[(size_t) active.algorithm], target.size);
        switching = false;
    }
    const auto& a = algorithms[(size_t) active.algorithm];
    const float sizeTarget = sizeFactor (a, target.size);
    if (gainsDirty || std::abs (sizeSm - sizeAtGains) > 1e-4f * sizeSm) updateGains();

    const double preTarget = predelayTargetSamples();
    const float widthTarget = juce::jlimit (0.0f, 1.5f, target.width);
    const bool er = erLevel > 0.0f || erFeed > 0.0f;
    const int lines = numLines, difs = numDiffusers;
    const float maxRead = maxLineSamples, maxIn = maxInSamples - 2.0f;

    for (int i = 0; i < n; ++i)
    {
        // Pre-delay glide with a speed limit: a large jump (preset, typed value, stepped automation) would otherwise
        // move the read head faster than real time and play the input backwards, pitch-shifted, into the tail.
        preSm += juce::jlimit (-kMaxPredelayRate, kMaxPredelayRate, (preTarget - preSm) * glidePre);
        const float pre = (float) preSm;
        sizeSm += (sizeTarget - sizeSm) * glideSize;
        widthSm += (widthTarget - widthSm) * glideSize;
        inL.push (xl[i]);
        inR.push (xr[i]);

        // Early reflections read from the input history, after the pre-delay (fractional: glides are smooth).
        float eL = 0.0f, eR = 0.0f;
        if (er)
        {
            for (auto& t : tapsL) eL += t.g * (t.cross ? inR : inL).agof (std::min (maxIn, pre + t.d * sizeSm));
            for (auto& t : tapsR) eR += t.g * (t.cross ? inL : inR).agof (std::min (maxIn, pre + t.d * sizeSm));
        }
        float dL = inL.agof (pre) + erFeed * eL, dR = inR.agof (pre) + erFeed * eR;
        for (int k = 0; k < difs; ++k) dL = difL[(size_t) k].process (dL);
        for (int k = 0; k < difs; ++k) dR = difR[(size_t) k].process (dR);

        // Feedback delay network: Householder mixing, three-band damping per line, modulated lengths.
        float filt[kMaxLines];
        float sum = 0.0f, lateL = 0.0f, lateR = 0.0f;
        for (int k = 0; k < lines; ++k)
        {
            const size_t q = (size_t) k;
            const float c = lfoC[q] * lfoCos[q] - lfoS[q] * lfoSin[q];
            lfoS[q] = lfoS[q] * lfoCos[q] + lfoC[q] * lfoSin[q];
            lfoC[q] = c;
            const float d = std::min (maxRead, baseLen[q] * sizeSm + modDepth * (1.0f + lfoS[q]));
            const float o = fdn[q].agof (d);
            const float lo = lowLP[q].lp (o);
            float y = lowRatio[q] * lo + (o - lo);
            const float hi = highLP[q].lp (y);
            y = (hi + highRatio[q] * (y - hi)) * gainMid[q];
            filt[k] = y;
            sum += y;
            lateL += (k & 1) ? -o : o;
            lateR += (k & 2) ? -o : o;
        }
        sum *= householder;
        for (int k = 0; k < lines; ++k)
            fdn[(size_t) k].push (filt[k] - sum + ((k & 1) ? dR : dL) * signIn[k] * injGain);
        lateL *= lateScale;
        lateR *= lateScale;

        // Very low frequencies of the tail at their own level, then the roll-off (Tone).
        const float loL = vlfL.lp (lateL), loR = vlfR.lp (lateR);
        lateL += (vlfGain - 1.0f) * loL;
        lateR += (vlfGain - 1.0f) * loR;
        lateL = revL2.lp (revL1.lp (lateL));
        lateR = revR2.lp (revR1.lp (lateR));
        float wl = lateL, wr = lateR;
        if (er)
        {
            wl += erLevel * refL2.lp (refL1.lp (eL));
            wr += erLevel * refR2.lp (refR1.lp (eR));
        }
        // Width (mid / side): 0 = mono.
        const float mid = 0.5f * (wl + wr), side = 0.5f * (wl - wr) * widthSm;
        wl = mid + side;
        wr = mid - side;

        if (switching) fade = std::max (0.0f, fade - fadeStep);
        else if (fade < 1.0f) fade = std::min (1.0f, fade + fadeStep);
        outL[i] = wl * fade;
        outR[i] = wr * fade;
    }
    // Glides land exactly on their target (width 0 must give an exactly mono output).
    if (std::abs (widthSm - widthTarget) < 1.0e-4f) widthSm = widthTarget;
    if (std::abs (preSm - preTarget) < 1.0e-3) preSm = preTarget;
    // Keeps the quadrature oscillators on the unit circle (rounding drift).
    for (int k = 0; k < lines; ++k)
    {
        const size_t q = (size_t) k;
        const float g = 1.5f - 0.5f * (lfoC[q] * lfoC[q] + lfoS[q] * lfoS[q]);
        lfoC[q] *= g;
        lfoS[q] *= g;
    }
}
}
