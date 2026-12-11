#include "DelayEngine.h"
#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>

// Adapted from Swell Vintage Delay's DelayEngine.h (Swell Audio): see DelayEngine.h.
namespace swellkeys::fx
{
namespace
{
constexpr float kPi = 3.14159265358979f;
// Keeps the loop bounded whatever the feedback (|x| < 1.5), transparent for normal levels.
inline float safe (float x) noexcept { return 1.5f * std::tanh (x / 1.5f); }
}

float delaySecondsFor (bool sync, int division, float timeMs, double bpm) noexcept
{
    if (! sync) return juce::jlimit (0.001f, kMaxDelaySeconds, timeMs * 0.001f);
    const double tempo = (bpm > 0.0 && std::isfinite (bpm)) ? juce::jlimit (20.0, 999.0, bpm) : 120.0;
    const auto& d = kDivisions[(size_t) juce::jlimit (0, (int) kDivisions.size() - 1, division)];
    return juce::jlimit (0.001f, kMaxDelaySeconds, d.beats * (float) (60.0 / tempo));
}

void DelayEngine::Biquad::set (bool highPass, float f, float rate) noexcept
{
    f = juce::jlimit (10.0f, rate * 0.45f, f);
    const float w = 2.0f * kPi * f / rate, c = std::cos (w), alpha = std::sin (w) / (2.0f * 0.7071f), a0 = 1.0f + alpha;
    if (highPass) { b0 = (1.0f + c) / 2.0f / a0; b1 = -(1.0f + c) / a0; }
    else          { b0 = (1.0f - c) / 2.0f / a0; b1 = (1.0f - c) / a0; }
    b2 = b0;
    a1 = -2.0f * c / a0;
    a2 = (1.0f - alpha) / a0;
}

void DelayEngine::Line::prepare (int samples)
{
    int n = 1;
    while (n < samples) n <<= 1;
    buf.assign ((size_t) n, 0.0f);
    mask = n - 1;
    w = 0;
}

void DelayEngine::Line::clear() noexcept
{
    std::fill (buf.begin(), buf.end(), 0.0f);
    w = 0;
}

void DelayEngine::Line::clearRecent (int samples) noexcept
{
    const int n = std::min ((int) buf.size(), samples);
    for (int i = -4; i < n; ++i) buf[(size_t) ((w - 1 - i) & mask)] = 0.0f;
}

float DelayEngine::Line::read (double d) const noexcept
{
    // Integer and fractional parts kept apart: (float) w - d would lose the fraction once the write index is large
    // (a 4 s line at 192 kHz has 2^20 slots).
    const int di = (int) d;
    const float frac = (float) (d - (double) di);
    const int i = frac > 0.0f ? w - di - 1 : w - di;
    const float f = frac > 0.0f ? 1.0f - frac : 0.0f;
    const float xm1 = buf[(size_t) ((i - 1) & mask)], x0 = buf[(size_t) (i & mask)], x1 = buf[(size_t) ((i + 1) & mask)], x2 = buf[(size_t) ((i + 2) & mask)];
    const float c1 = 0.5f * (x1 - xm1), c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * f + c2) * f + c1) * f + x0;
}

void DelayEngine::prepare (double sampleRate)
{
    sr = (float) sampleRate;
    const int maxSamples = (int) (sr * (kMaxDelaySeconds + 0.2f)) + 16;
    lineL.prepare (maxSamples);
    lineR.prepare (maxSamples);
    timeGlide = 1.0 - std::exp (-1.0 / (0.08 * (double) sr));
    paramGlide = 1.0f - std::exp (-1.0f / (0.02f * sr));
    modeStep = 1.0f / (0.01f * sr);
    prepared = true;
    reset();
}

void DelayEngine::reset() noexcept
{
    if (! prepared) return;
    lineL.clear();
    lineR.clear();
    for (auto* f : { &hpL, &hpR, &lpL, &lpR }) f->reset();
    primed = true;
    modeFade = 1.0f;
    setSettings (p);
}

void DelayEngine::wake() noexcept
{
    if (! prepared) return;
    for (auto* f : { &hpL, &hpR, &lpL, &lpR }) f->reset();
    primed = true;
    modeFade = 1.0f;
    setSettings (p);   // snaps the time to its target
    const int reach = (int) dSm + 16;
    lineL.clearRecent (reach);
    lineR.clearRecent (reach);
}

void DelayEngine::setSettings (const DelaySettings& np) noexcept
{
    p = np;
    p.timeSeconds = juce::jlimit (0.001f, kMaxDelaySeconds, p.timeSeconds);
    p.feedback = juce::jlimit (0.0f, kMaxFeedback, p.feedback);
    p.lowCut = juce::jlimit (10.0f, 20000.0f, p.lowCut);
    p.highCut = juce::jlimit (200.0f, 22000.0f, p.highCut);
    p.mode = juce::jlimit (0, 2, p.mode);
    p.width = juce::jlimit (0.0f, 1.0f, p.width);
    if (primed && prepared)
    {
        // First settings after a reset: no glide from stale values.
        dSm = (double) p.timeSeconds * (double) sr;
        fbSm = p.feedback;
        lowSm = p.lowCut;
        highSm = p.highCut;
        widthSm = p.width;
        mode = p.mode;
        hpL.set (true, lowSm, sr); hpR.set (true, lowSm, sr);
        lpL.set (false, highSm, sr); lpR.set (false, highSm, sr);
        primed = false;
    }
}

void DelayEngine::updateFilters (int n) noexcept
{
    // Cutoffs glide in the log domain (30 ms), coefficients follow per call (the chain calls with <= 32 samples).
    const float a = 1.0f - std::exp (-(float) n / (0.03f * sr));
    const float lo = lowSm * std::pow (p.lowCut / lowSm, a), hi = highSm * std::pow (p.highCut / highSm, a);
    const bool changed = std::abs (lo - lowSm) > 1.0e-4f * lowSm || std::abs (hi - highSm) > 1.0e-4f * highSm;
    lowSm = std::abs (lo - p.lowCut) < 1.0e-3f * p.lowCut ? p.lowCut : lo;
    highSm = std::abs (hi - p.highCut) < 1.0e-3f * p.highCut ? p.highCut : hi;
    if (changed)
    {
        hpL.set (true, lowSm, sr); hpR.set (true, lowSm, sr);
        lpL.set (false, highSm, sr); lpR.set (false, highSm, sr);
    }
}

void DelayEngine::process (const float* inL, const float* inR, float* wetL, float* wetR, int n) noexcept
{
    if (! prepared)
    {
        std::fill (wetL, wetL + n, 0.0f);
        std::fill (wetR, wetR + n, 0.0f);
        return;
    }
    updateFilters (n);
    const double maxD = (double) sr * (kMaxDelaySeconds + 0.1);
    const double target = (double) p.timeSeconds * (double) sr;
    for (int s = 0; s < n; ++s)
    {
        // Time glide: smooth, and never faster than 0.75 sample per sample (pitch stays within 0.25x .. 1.75x).
        const double step = juce::jlimit (-maxRate, maxRate, (target - dSm) * timeGlide);
        dSm = std::abs (target - dSm) < 1.0e-3 ? target : dSm + step;
        fbSm += (p.feedback - fbSm) * paramGlide;
        widthSm += (p.width - widthSm) * paramGlide;
        // A mode change fades the echoes out (10 ms), switches the routing, then fades them back in.
        if (mode != p.mode)
        {
            modeFade -= modeStep;
            if (modeFade <= 0.0f) { modeFade = 0.0f; mode = p.mode; }
        }
        else if (modeFade < 1.0f) modeFade = std::min (1.0f, modeFade + modeStep);

        const float xl = inL[s], xr = inR[s];
        const double d = juce::jlimit (2.0, maxD, dSm);
        const float yl = lpL.process (hpL.process (lineL.read (d)));
        float ol, orr;
        if (mode == (int) DelayMode::mono)
        {
            lineL.push (safe (0.5f * (xl + xr) + yl * fbSm));
            lineR.push (0.0f);
            ol = orr = yl;
        }
        else
        {
            const float yr = lpR.process (hpR.process (lineR.read (d)));
            if (mode == (int) DelayMode::stereo)
            {
                lineL.push (safe (xl + yl * fbSm));
                lineR.push (safe (xr + yr * fbSm));
            }
            else
            {
                // Ping-pong: the input enters on the left, every repeat crosses to the other side.
                lineL.push (safe (0.5f * (xl + xr) + yr * fbSm));
                lineR.push (safe (yl * fbSm));
            }
            ol = yl;
            orr = yr;
        }
        const float mid = 0.5f * (ol + orr), side = 0.5f * (ol - orr) * widthSm;
        wetL[s] = (mid + side) * modeFade;
        wetR[s] = (mid - side) * modeFade;
    }
    if (std::abs (widthSm - p.width) < 1.0e-4f) widthSm = p.width;
    if (std::abs (fbSm - p.feedback) < 1.0e-5f) fbSm = p.feedback;
}
}
