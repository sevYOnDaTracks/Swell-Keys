#pragma once
#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>   // juce::Decibels
#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <vector>

namespace swellkeys::fx
{
// Last stage of the output: a transparent look-ahead peak limiter. The instrument levels are calibrated so that a
// single note never reaches it and loud playing at velocity 127 (ten-note chords, ten-key clusters, pedalled
// arpeggios) peaks at most a few dB above its ceiling (InstrumentLoader, LoadOptions::maxLoudPlayingPeakDb): the
// limiter takes those few dB off the attack transients instead of every note of the instrument being quieter.
//
//  - Look-ahead: the output is delayed by getLatencySamples() (1.5 ms at most, reported to the host with
//    setLatencySamples, so the host compensates it). The gain starts to fall that long before an over, along a
//    straight ramp, so the waveform is never clipped or bent abruptly.
//  - Detection: the samples and three points between each pair of samples (4x oversampled, 16-tap windowed-sinc
//    interpolation), so most inter-sample peaks are limited too. It is a sample-peak ceiling with true-peak-aware
//    detection, not a guaranteed true-peak ceiling: a 16-tap interpolator under-reads content close to Nyquist, so
//    the output true peak can exceed -1 dBTP (measured: -0.92 dBTP at most on the real library, up to about 0 dBTP on
//    full-band noise or sines near Nyquist). Both channels share one gain (the stereo image does not move).
//  - Hold 20 ms after the last over (the gain stays still through the cycles of a bass note down to 25 Hz), then a
//    program-dependent release: fast (50 ms) after a short transient, slow (400 ms) once a reduction has lasted (an
//    envelope that charges towards the held reduction with a 1 s time constant while it goes on, at any depth and
//    the same way at every sample rate, then decays with the 400 ms one; a 5 ms over leaves it at about 2.6 % of its
//    reduction, a 1 s over at about 64 %): sustained loud passages do not pump.
//  - Guarantee: no finite output sample above the ceiling (-1 dBFS), however small the over: the gain is never above
//    what the detected peak requires (any over requires at least one float epsilon of reduction), and a last guard
//    catches the float rounding of the product (an ulp or two).
//  - Below the ceiling it never multiplies: the output is the input delayed, bit for bit.
// prepare() allocates; process() does not allocate, lock or log. A non-finite sample is passed through (the
// processor clears such blocks and resets the limiter).
// Lowers an atomic to 'value' if it is smaller (lock-free compare-exchange: no update is lost when another thread
// exchanges or lowers it at the same time). Audio thread safe.
inline void lowerAtomicTo (std::atomic<float>& a, float value) noexcept
{
    float current = a.load (std::memory_order_relaxed);
    while (value < current && ! a.compare_exchange_weak (current, value)) {}
}

class OutputLimiter
{
public:
    static constexpr float kCeilingDb = -1.0f;                 // sample-peak ceiling (detection 4x oversampled; true peak not guaranteed)
    static constexpr double kMaxLatencyMs = 1.5;               // look-ahead, interpolation included
    static constexpr int kInterpHalf = 8;                      // taps on each side of an inter-sample point
    static constexpr int kOversampling = 4;
    static constexpr float kHoldSeconds = 0.02f;               // reduction held after the last over (no ripple down to 25 Hz)
    static constexpr float kFastReleaseSeconds = 0.05f;
    static constexpr float kSlowReleaseSeconds = 0.4f;
    static constexpr float kSlowChargeSeconds = 1.0f;          // how long a reduction must last to hold the slow release

    // The latency at a sample rate: 1.5 ms rounded down (at least the interpolation's own delay + 1).
    static int latencyFor (double sampleRate) noexcept
    {
        return juce::jmax (kInterpHalf + 1, (int) std::floor (kMaxLatencyMs * 0.001 * juce::jmax (1.0, sampleRate)));
    }

    OutputLimiter() { prepare (48000.0); }

    // Allocates (message thread / prepareToPlay only).
    void prepare (double sampleRate)
    {
        latency = latencyFor (sampleRate);
        window = latency - kInterpHalf + 1;   // the gain ramp: hold and average over this many samples
        int size = 1;
        while (size < latency + 2 * kInterpHalf + 2) size <<= 1;
        mask = size - 1;
        ringL.assign ((size_t) size, 0.0f);
        ringR.assign ((size_t) size, 0.0f);
        box.assign ((size_t) window, 0.0f);
        const double sr = juce::jmax (1.0, sampleRate);
        holdLength = window + (int) std::lround (kHoldSeconds * sr);
        holdValue.assign ((size_t) holdLength + 1, 0.0f);
        holdPos.assign ((size_t) holdLength + 1, 0);
        fastCoef = (float) std::exp (-1.0 / (kFastReleaseSeconds * sr));
        slowCoef = (float) std::exp (-1.0 / (kSlowReleaseSeconds * sr));
        chargeCoef = (float) (1.0 - std::exp (-1.0 / (kSlowChargeSeconds * sr)));

        // Interpolation filters: 16-tap Kaiser-windowed sinc (beta 6) at 1/4, 1/2, 3/4 of a sample, each normalised to unity
        // gain at DC. 'bound' is the largest sum of absolute taps: an interpolated point can never exceed
        // bound x the largest neighbouring sample, which lets the detection skip the filters on quiet passages.
        bound = 0.0f;
        for (int ph = 1; ph < kOversampling; ++ph)
        {
            const double f = (double) ph / kOversampling;
            double dc = 0.0, h[2 * kInterpHalf];
            for (int t = 0; t < 2 * kInterpHalf; ++t)
            {
                const double x = (double) (t - kInterpHalf + 1) - f;   // tap at sample m + (t - H + 1), point at m + f
                const double sinc = std::abs (x) < 1.0e-12 ? 1.0 : std::sin (juce::MathConstants<double>::pi * x) / (juce::MathConstants<double>::pi * x);
                const double u = x / (kInterpHalf + 0.5);
                const double w = besselI0 (6.0 * std::sqrt (juce::jmax (0.0, 1.0 - u * u))) / besselI0 (6.0);
                h[t] = sinc * w;
                dc += h[t];
            }
            float absSum = 0.0f;
            for (int t = 0; t < 2 * kInterpHalf; ++t) { taps[ph - 1][t] = (float) (h[t] / dc); absSum += std::abs (taps[ph - 1][t]); }
            bound = juce::jmax (bound, absSum);
        }
        reset();
    }

    void reset() noexcept
    {
        std::fill (ringL.begin(), ringL.end(), 0.0f);
        std::fill (ringR.begin(), ringR.end(), 0.0f);
        clearGain();
        pos = 0;
        lastGain = 1.0f;
        minGain = 1.0f;
    }

    int getLatencySamples() const noexcept { return latency; }

    // Processes in place ('right' may be null: mono). active = false: the output is only delayed (same latency, no
    // gain change; tests compare limited and unlimited renders sample for sample). Returns the number of samples
    // whose gain was below unity.
    int process (float* left, float* right, int numSamples, bool active = true) noexcept
    {
        int limited = 0;
        const bool stereo = right != nullptr;
        for (int i = 0; i < numSamples; ++i)
        {
            ringL[(size_t) (pos & mask)] = left[i];
            if (stereo) ringR[(size_t) (pos & mask)] = right[i];

            if (active) detect (stereo);
            else if (nonZero > 0 || holdCount > 0 || fast > 0.0f || slow > 0.0f) clearGain();

            const auto out = (size_t) ((pos - latency) & mask);
            float l = ringL[out], r = stereo ? ringR[out] : 0.0f;
            if (nonZero > 0)
            {
                // Average reduction over the window, never less than the required one (see detect()).
                const float g = (float) (1.0 - sum / (double) window);
                l *= g; r *= g;
                if (std::abs (l) > ceiling) { l = std::copysign (ceiling, l); ++guarded; }   // float rounding only
                if (std::abs (r) > ceiling) { r = std::copysign (ceiling, r); ++guarded; }
                lastGain = g;
                minGain = juce::jmin (minGain, g);
                ++limited;
            }
            else lastGain = 1.0f;
            left[i] = l;
            if (stereo) right[i] = r;
            ++pos;
        }
        return limited;
    }

    float getGain() const noexcept { return lastGain; }                   // gain of the last output sample
    float takeMinGain() noexcept { const float g = minGain; minGain = 1.0f; return g; }   // lowest gain since the last call
    juce::int64 getGuardedSamples() const noexcept { return guarded; }    // samples the rounding guard touched

private:
    static double besselI0 (double x) noexcept
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 40; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
        return sum;
    }

    void clearGain() noexcept
    {
        std::fill (box.begin(), box.end(), 0.0f);
        boxPos = 0; nonZero = 0; sum = 0.0;
        holdHead = 0; holdCount = 0;
        fast = slow = 0.0f;
        prevInter = 0.0f;
    }

    // Detection of the sample m = pos - H (the newest sample is pos): its level, the inter-sample peaks on both
    // sides, the reduction it requires; that reduction is held over the next 'window' positions, smoothed by the
    // release and averaged over 'window' samples. The output sample o = m - window + 1 then gets the average of the
    // reductions of positions o .. m, each of which holds at least the requirement of o: the gain applied to o is at
    // most ceiling / peak(o).
    void detect (bool stereo) noexcept
    {
        constexpr int n = 2 * kInterpHalf;
        float xl[n], xr[n];
        float nearby = 0.0f;
        const juce::int64 first = pos - n + 1;   // samples m - H + 1 .. m + H
        for (int t = 0; t < n; ++t)
        {
            xl[t] = ringL[(size_t) ((first + t) & mask)];
            xr[t] = stereo ? ringR[(size_t) ((first + t) & mask)] : 0.0f;
            nearby = juce::jmax (nearby, std::abs (xl[t]), std::abs (xr[t]));
        }
        const float level = juce::jmax (std::abs (xl[kInterpHalf - 1]), std::abs (xr[kInterpHalf - 1]));   // sample m
        float inter = 0.0f;   // largest point between m and m + 1
        if (nearby * bound > ceiling)
            for (int ph = 0; ph < kOversampling - 1; ++ph)
            {
                float a = 0.0f, b = 0.0f;
                for (int t = 0; t < n; ++t) { a += taps[ph][t] * xl[t]; b += taps[ph][t] * xr[t]; }
                inter = juce::jmax (inter, std::abs (a), std::abs (b));
            }
        const float peak = juce::jmax (level, inter, prevInter);
        prevInter = inter;

        const juce::int64 m = pos - kInterpHalf;
        float req = 0.0f;
        // NaN never compares greater: not limited. An over of an ulp can round 1 - ceiling / peak to 0: at least one
        // epsilon, so the gain stage (and its rounding guard) always runs on an over.
        if (peak > ceiling) req = juce::jmax (1.0f - ceiling / peak, std::numeric_limits<float>::epsilon());

        // Hold: running maximum of the requirements of the last 'holdLength' positions (the window + 20 ms; monotonic
        // queue, no allocation).
        const int cap = (int) holdValue.size();
        if (holdCount > 0 && holdPos[(size_t) holdHead] <= m - holdLength) { holdHead = (holdHead + 1) % cap; --holdCount; }
        if (req > 0.0f)
        {
            while (holdCount > 0 && holdValue[(size_t) ((holdHead + holdCount - 1) % cap)] <= req) --holdCount;
            const int at = (holdHead + holdCount) % cap;
            holdValue[(size_t) at] = req; holdPos[(size_t) at] = m;
            ++holdCount;
        }
        const float held = holdCount > 0 ? holdValue[(size_t) holdHead] : 0.0f;

        // Release: fast follower, plus a slow one that only charges while a reduction lasts. The reduction kept is
        // the larger of the two (never below the held requirement). Back to exactly 0 once negligible (bit-exact),
        // but only while decaying: zeroing a charging envelope (its first steps are held x chargeCoef, about 2e-5 x
        // held at 48 kHz) would stop it from ever charging below a sample-rate-dependent depth, and zeroing a held
        // requirement below the threshold would let a tiny over through.
        fast = juce::jmax (held, fast * fastCoef);
        if (held <= 0.0f && fast < kNegligible) fast = 0.0f;
        if (held > slow) slow += (held - slow) * chargeCoef;
        else
        {
            slow *= slowCoef;
            if (slow < kNegligible) slow = 0.0f;
        }
        const float reduction = juce::jmax (fast, slow);

        // Average over the window (straight gain ramps). The count of non-zero entries makes the idle state exact.
        const float old = box[(size_t) boxPos];
        box[(size_t) boxPos] = reduction;
        boxPos = boxPos + 1 == window ? 0 : boxPos + 1;
        nonZero += (reduction > 0.0f ? 1 : 0) - (old > 0.0f ? 1 : 0);
        sum += (double) reduction - (double) old;
        if (nonZero == 0) sum = 0.0;
    }

    static constexpr float kNegligible = 1.0e-5f;   // reduction of 0.0001 dB
    const float ceiling = juce::Decibels::decibelsToGain (kCeilingDb);
    int latency = 0, window = 1, holdLength = 1, mask = 0;
    std::vector<float> ringL, ringR, box, holdValue;
    std::vector<juce::int64> holdPos;
    float taps[kOversampling - 1][2 * kInterpHalf] {};
    float bound = 2.0f;
    float fastCoef = 0.0f, slowCoef = 0.0f, chargeCoef = 0.0f;
    juce::int64 pos = 0;
    int boxPos = 0, nonZero = 0, holdHead = 0, holdCount = 0;
    double sum = 0.0;
    float fast = 0.0f, slow = 0.0f, prevInter = 0.0f;
    float lastGain = 1.0f, minGain = 1.0f;
    juce::int64 guarded = 0;
};
}
