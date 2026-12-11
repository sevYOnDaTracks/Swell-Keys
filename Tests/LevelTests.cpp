// Swell Keys - output level tests: loudness matching between instruments and what leaves the plug-in when a pianist
// plays loud (chords, clusters, pedalled arpeggios, glissandi), with the default effects; the chord-peak estimator of
// the loader on synthetic instruments; the look-ahead output limiter (latency, bit-exact delay below its ceiling,
// true peak, attack / release, distortion) and its work on the real library.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "Engine/SampleEngine/InstrumentLoader.h"
#include "Engine/SampleEngine/SampleAnalysis.h"
#include "Engine/VoiceManager/VoiceManager.h"
#include "Engine/Effects/OutputLimiter.h"
#include "Utilities/AppPaths.h"
#include "Library/LibraryScanner/LibraryScanner.h"
#include "Library/Metadata/DisplayNames.h"
#include "TestCommon.h"
#include <complex>
#include <thread>

float standaloneLimiterPeak (float inputDb);   // Tests/StandaloneHeaders.cpp

using namespace swellkeys;

namespace
{
struct Stereo
{
    std::vector<float> l, r;
    explicit Stereo (size_t n = 0) : l (n, 0.0f), r (n, 0.0f) {}
    size_t size() const { return l.size(); }
};

using Events = std::vector<std::pair<int, juce::MidiMessage>>;

bool waitUntil (std::function<bool()> cond, int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (! cond())
    {
        if (juce::Time::getMillisecondCounter() > end) return false;
        pumpMessages (10);
    }
    return true;
}

void setParam (SwellKeysProcessor& p, const char* id, float realValue)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (realValue));
}

float param (SwellKeysProcessor& p, const char* id) { return p.apvts.getRawParameterValue (id)->load(); }

Stereo renderProc (SwellKeysProcessor& p, const Events& events, int total, int block = 512)
{
    Stereo out ((size_t) total);
    juce::AudioBuffer<float> buf (2, block);
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = juce::jmin (block, total - pos);
        buf.setSize (2, n, false, false, true);
        juce::MidiBuffer midi;
        for (auto& [t, m] : events) if (t >= pos && t < pos + n) midi.addEvent (m, t - pos);
        p.processBlock (buf, midi);
        std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + n, out.l.begin() + pos);
        std::copy (buf.getReadPointer (1), buf.getReadPointer (1) + n, out.r.begin() + pos);
    }
    return out;
}

float peakOf (const Stereo& s, size_t from = 0, size_t to = SIZE_MAX)
{
    float p = 0.0f;
    for (size_t i = from; i < std::min (to, s.size()); ++i) p = std::max ({ p, std::abs (s.l[i]), std::abs (s.r[i]) });
    return p;
}

bool allFinite (const Stereo& s)
{
    for (size_t i = 0; i < s.size(); ++i) if (! std::isfinite (s.l[i]) || ! std::isfinite (s.r[i])) return false;
    return true;
}

bool same (float a, float b) { return ! (a < b) && ! (b < a); }   // exact equality (no -Wfloat-equal)
float db (float g) { return juce::Decibels::gainToDecibels (g, -200.0f); }
juce::String dbs (float d, int width = 6) { return juce::String (d, 1).paddedLeft (' ', width); }

//==============================================================================
// What a pianist plays loud (velocity 127): each scenario starts at frame 0 and is measured over 'length' frames.
constexpr int kSr = 48000;

Events twoHandChord()   // the fortissimo chord of Tests/FxTests.cpp
{
    Events ev;
    for (int k : { 36, 43, 48, 52, 55, 60, 64, 67, 72, 76 }) ev.push_back ({ 0, juce::MidiMessage::noteOn (1, k, (juce::uint8) 127) });
    ev.push_back ({ (int) (1.5 * kSr), juce::MidiMessage::allNotesOff (1) });
    return ev;
}

Events middleCluster()  // ten adjacent keys (C4..A4) struck together: palm / forearm cluster
{
    Events ev;
    for (int k = 60; k < 70; ++k) ev.push_back ({ 0, juce::MidiMessage::noteOn (1, k, (juce::uint8) 127) });
    ev.push_back ({ (int) (1.5 * kSr), juce::MidiMessage::allNotesOff (1) });
    return ev;
}

Events pedalArpeggio()  // sustain pedal down, 16 notes up four octaves, one every 50 ms, forte
{
    Events ev;
    ev.push_back ({ 0, juce::MidiMessage::controllerEvent (1, 64, 127) });
    const int notes[] = { 36, 40, 43, 48, 52, 55, 60, 64, 67, 72, 76, 79, 84, 88, 91, 96 };
    for (int i = 0; i < 16; ++i)
    {
        const int t = 1 + i * (int) (0.05 * kSr);
        ev.push_back ({ t, juce::MidiMessage::noteOn (1, notes[i], (juce::uint8) 127) });
        ev.push_back ({ t + (int) (0.1 * kSr), juce::MidiMessage::noteOff (1, notes[i]) });
    }
    ev.push_back ({ (int) (2.5 * kSr), juce::MidiMessage::controllerEvent (1, 64, 0) });
    return ev;
}

Events singleNote()
{
    return { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 127) }, { (int) (1.5 * kSr), juce::MidiMessage::noteOff (1, 60) } };
}

// Gestures the loader does not estimate (it renders chords, ten-key clusters and pedalled arpeggios): a 20-key white
// glissando up from C3, a note every 30 ms, every key held; twelve adjacent keys (C4..B4).
Events glissando()
{
    Events ev;
    int key = 48;
    for (int i = 0; i < 20; ++i)
    {
        ev.push_back ({ i * (int) (0.03 * kSr), juce::MidiMessage::noteOn (1, key, (juce::uint8) 127) });
        key += (key % 12 == 4 || key % 12 == 11) ? 1 : 2;   // white keys
    }
    ev.push_back ({ (int) (2.0 * kSr), juce::MidiMessage::allNotesOff (1) });
    return ev;
}

Events twelveKeyCluster()
{
    Events ev;
    for (int k = 60; k < 72; ++k) ev.push_back ({ 0, juce::MidiMessage::noteOn (1, k, (juce::uint8) 127) });
    ev.push_back ({ (int) (1.5 * kSr), juce::MidiMessage::allNotesOff (1) });
    return ev;
}

// The same events at another host rate (same times in seconds).
Events atRate (const Events& ev, double rate)
{
    Events out;
    for (auto& [t, m] : ev) out.push_back ({ (int) std::llround (t * rate / kSr), m });
    return out;
}

//==============================================================================
// Test meters: 4x oversampled true peak (a 96-tap windowed-sinc interpolator per phase, far longer than the
// limiter's 12-tap detector), a radix-2 FFT, THD+N of a sine.
struct TruePeakMeter
{
    static constexpr int H = 48;
    float taps[3][2 * H] {};
    float sumAbs = 0.0f;
    TruePeakMeter()
    {
        auto i0 = [] (double x) { double s = 1, t = 1; for (int k = 1; k < 50; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; } return s; };
        for (int ph = 1; ph < 4; ++ph)
        {
            double h[2 * H], sum = 0;
            for (int t = 0; t < 2 * H; ++t)
            {
                const double x = (double) (t - H + 1) - ph / 4.0, u = x / (H + 0.5);
                h[t] = (std::abs (x) < 1e-12 ? 1.0 : std::sin (juce::MathConstants<double>::pi * x) / (juce::MathConstants<double>::pi * x))
                       * i0 (9.0 * std::sqrt (std::max (0.0, 1.0 - u * u))) / i0 (9.0);
                sum += h[t];
            }
            float a = 0;
            for (int t = 0; t < 2 * H; ++t) { taps[ph - 1][t] = (float) (h[t] / sum); a += std::abs (taps[ph - 1][t]); }
            sumAbs = std::max (sumAbs, a);
        }
    }
    float peak (const std::vector<float>& x, size_t from = 0, size_t to = SIZE_MAX) const
    {
        to = std::min (to, x.size());
        float pk = 0;
        for (size_t i = from; i < to; ++i) pk = std::max (pk, std::abs (x[i]));
        constexpr size_t B = 32;
        std::vector<float> bm ((x.size() + B - 1) / B, 0.0f);
        for (size_t i = 0; i < x.size(); ++i) bm[i / B] = std::max (bm[i / B], std::abs (x[i]));
        for (size_t i = from; i + 1 < to; ++i)
        {
            const size_t lo = i >= (size_t) H ? i - H + 1 : 0, hi = std::min (x.size() - 1, i + H);
            float local = 0;
            for (size_t b = lo / B; b <= hi / B; ++b) local = std::max (local, bm[b]);
            if (local * sumAbs <= pk) continue;   // no point between i and i + 1 can beat the peak found so far
            for (int ph = 0; ph < 3; ++ph)
            {
                float v = 0;
                for (int t = 0; t < 2 * H; ++t)
                {
                    const auto k = (long long) i - H + 1 + t;
                    if (k >= 0 && k < (long long) x.size()) v += taps[ph][t] * x[(size_t) k];
                }
                pk = std::max (pk, std::abs (v));
            }
        }
        return pk;
    }
    float peak (const Stereo& s, size_t from = 0, size_t to = SIZE_MAX) const { return std::max (peak (s.l, from, to), peak (s.r, from, to)); }
};
const TruePeakMeter& truePeakMeter() { static TruePeakMeter m; return m; }

void fft (std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * juce::MathConstants<double>::pi / (double) len;
        const std::complex<double> wl (std::cos (ang), std::sin (ang));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w (1.0);
            for (size_t k = 0; k < len / 2; ++k, w *= wl)
            {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v; a[i + k + len / 2] = u - v;
            }
        }
    }
}

// THD+N of a sine of known frequency over [from, to): least-squares fit of sin, cos and DC, residual / fit (dB).
double thdN (const std::vector<float>& x, size_t from, size_t to, double hz, double sr)
{
    double ss = 0, cc = 0, sc = 0, xs = 0, xc = 0;
    for (size_t i = from; i < to; ++i)
    {
        const double ph = juce::MathConstants<double>::twoPi * hz * (double) i / sr, s = std::sin (ph), c = std::cos (ph);
        ss += s * s; cc += c * c; sc += s * c; xs += x[i] * s; xc += x[i] * c;
    }
    const double det = ss * cc - sc * sc, a = (xs * cc - xc * sc) / det, b = (xc * ss - xs * sc) / det;
    double e = 0, f = 0;
    for (size_t i = from; i < to; ++i)
    {
        const double ph = juce::MathConstants<double>::twoPi * hz * (double) i / sr, fit = a * std::sin (ph) + b * std::cos (ph);
        e += (x[i] - fit) * (x[i] - fit); f += fit * fit;
    }
    return 10.0 * std::log10 (e / f + 1e-30);
}

//==============================================================================
void testOutputLimiter()
{
    section ("Output look-ahead limiter");
    using fx::OutputLimiter;
    const float ceiling = juce::Decibels::decibelsToGain (OutputLimiter::kCeilingDb);
    juce::Random rnd (11);
    const int n = 4 * kSr;
    const auto& tp = truePeakMeter();

    // Latency: 1.5 ms at most at every common rate, reported by the processor to the host.
    {
        bool ok = true;
        juce::String detail;
        for (double rate : { 22050.0, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        {
            OutputLimiter lim; lim.prepare (rate);
            const int l = lim.getLatencySamples();
            ok &= l == OutputLimiter::latencyFor (rate) && l > OutputLimiter::kInterpHalf && l * 1000.0 / rate <= OutputLimiter::kMaxLatencyMs + 1e-9;
            detail << juce::String (rate / 1000.0, 1) << " kHz " << l << "  ";
        }
        check (ok, "latency: 1.5 ms at most (look-ahead + interpolation)", detail.trim());
        SwellKeysProcessor p;
        bool reported = true;
        juce::String rd;
        for (double rate : { 44100.0, 48000.0, 96000.0 })
        {
            p.setPlayConfigDetails (0, 2, rate, 256);
            p.prepareToPlay (rate, 256);
            reported &= p.getLatencySamples() == OutputLimiter::latencyFor (rate);
            rd << p.getLatencySamples() << " at " << juce::String (rate / 1000.0, 1) << " kHz  ";
            p.releaseResources();
        }
        check (reported, "processor reports the limiter latency to the host (setLatencySamples) at every rate", rd.trim());
        // An impulse below the ceiling comes out exactly 'latency' samples later, unchanged.
        OutputLimiter lim; lim.prepare (kSr);
        std::vector<float> l (1000, 0.0f), r (1000, 0.0f);
        l[100] = 0.5f; r[100] = -0.25f;
        lim.process (l.data(), r.data(), 1000);
        const int lat = lim.getLatencySamples();
        int nonZero = 0; for (auto v : l) nonZero += v != 0.0f;
        check (same (l[(size_t) (100 + lat)], 0.5f) && same (r[(size_t) (100 + lat)], -0.25f) && nonZero == 1, "an impulse below the ceiling comes out 'latency' samples later, unchanged",
               juce::String (lat) + " samples at 48 kHz (" + juce::String (lat / 48.0, 2) + " ms)");
    }

    // Below the ceiling: bit-exact delay, whatever the block size (multi-sine peaking at -1.1 dBFS whose true peak is
    // the sample peak; white noise at -10 dBFS).
    {
        Stereo in ((size_t) n);
        float pk = 0;
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) i / kSr;
            in.l[(size_t) i] = (float) (0.5 * std::sin (2 * juce::MathConstants<double>::pi * 110 * t) + 0.3 * std::sin (2 * juce::MathConstants<double>::pi * 331 * t + 1) + 0.2 * std::sin (2 * juce::MathConstants<double>::pi * 997 * t));
            in.r[(size_t) i] = i < n / 2 ? in.l[(size_t) i] * -0.9f : juce::Decibels::decibelsToGain (-10.0f) * (rnd.nextFloat() * 2 - 1);
            pk = std::max (pk, std::abs (in.l[(size_t) i]));
        }
        const float scale = juce::Decibels::decibelsToGain (-1.1f) / pk;
        for (int i = 0; i < n; ++i) { in.l[(size_t) i] *= scale; if (i < n / 2) in.r[(size_t) i] *= scale; }
        auto out = in;
        OutputLimiter lim; lim.prepare (kSr);
        int limited = 0;
        for (int pos = 0; pos < n;)
        {
            const int b = juce::jmin (n - pos, 1 + rnd.nextInt (1024));
            limited += lim.process (out.l.data() + pos, out.r.data() + pos, b);
            pos += b;
        }
        const int lat = lim.getLatencySamples();
        const bool exact = std::equal (in.l.begin(), in.l.end() - lat, out.l.begin() + lat) && std::equal (in.r.begin(), in.r.end() - lat, out.r.begin() + lat);
        check (limited == 0 && exact && tp.peak (in) < ceiling, "below the ceiling: bit-exact delay (random block sizes, never multiplies)",
               "input " + juce::String (db (peakOf (in)), 2) + " dBFS, true peak " + juce::String (db (tp.peak (in)), 2) + " dBTP");
    }

    // True peak: a sine at fs/4 sampled 45 degrees off its crests has samples 3 dB below its true peak. Sample peak
    // -1.5 dBFS (below the ceiling), true peak +1.5 dBTP: a sample-peak limiter would not act; this one must.
    {
        std::vector<float> m ((size_t) kSr);
        const float a = juce::Decibels::decibelsToGain (1.5f);
        for (int i = 0; i < kSr; ++i) m[(size_t) i] = a * (float) std::sin (juce::MathConstants<double>::halfPi * i + juce::MathConstants<double>::pi / 4);
        float sp = 0; for (auto v : m) sp = std::max (sp, std::abs (v));
        const float inTp = tp.peak (m, 1000, m.size() - 1000);
        OutputLimiter lim; lim.prepare (kSr);
        lim.process (m.data(), nullptr, (int) m.size());
        const float outTp = tp.peak (m, 2000, m.size() - 1000);
        check (db (sp) < OutputLimiter::kCeilingDb && db (inTp) > 1.0f && db (outTp) <= -0.5f,
               "inter-sample peaks: fs/4 sine with samples below the ceiling but a true peak above it is limited (true peak <= -0.5 dBTP)",
               "in: sample " + juce::String (db (sp), 2) + " dBFS, true " + juce::String (db (inTp), 2) + " dBTP -> out true " + juce::String (db (outTp), 2) + " dBTP");
    }

    // Overs: sines, noise bursts and clicks up to +12 dBFS, random block sizes: no output sample above the ceiling,
    // both channels share the gain, the rounding guard (float product) almost never needed. True peak <= -0.5 dBTP
    // once the signal is band-limited to 18 kHz (any recorded instrument); with full-band white noise and one-sample
    // clicks (energy up to Nyquist, where a 16-tap interpolator under-reads), reported and held below 0 dBTP.
    for (bool fullBand : { false, true })
    {
        Stereo in ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) i / kSr;
            const float env = (float) juce::Decibels::decibelsToGain (12.0 * std::abs (std::sin (0.7 * t)) - 6.0);
            const float burst = (i / 2400) % 7 == 3 ? (rnd.nextFloat() * 2 - 1) : 0.0f;
            const float click = i % 9601 == 0 ? 4.0f : 0.0f;
            in.l[(size_t) i] = env * (0.6f * (float) std::sin (2 * juce::MathConstants<double>::pi * 220 * t) + 0.4f * burst) + click;
            in.r[(size_t) i] = env * (0.6f * (float) std::sin (2 * juce::MathConstants<double>::pi * 3520 * t + 0.4) + 0.4f * burst) - click;
        }
        if (! fullBand)   // 18 kHz low-pass (127-tap Blackman-windowed sinc)
        {
            constexpr int K = 63;
            std::vector<float> h (2 * K + 1);
            for (int k = -K; k <= K; ++k)
            {
                const double x = 2.0 * 18000.0 / kSr * k, w = 0.42 + 0.5 * std::cos (juce::MathConstants<double>::pi * k / K) + 0.08 * std::cos (2 * juce::MathConstants<double>::pi * k / K);
                h[(size_t) (k + K)] = (float) (2.0 * 18000.0 / kSr * (k == 0 ? 1.0 : std::sin (juce::MathConstants<double>::pi * x) / (juce::MathConstants<double>::pi * x)) * w);
            }
            for (auto* ch : { &in.l, &in.r })
            {
                const auto src = *ch;
                for (int i = 0; i < n; ++i)
                {
                    double acc = 0;
                    for (int k = -K; k <= K; ++k) if (i - k >= 0 && i - k < n) acc += h[(size_t) (k + K)] * src[(size_t) (i - k)];
                    (*ch)[(size_t) i] = (float) acc;
                }
            }
        }
        auto out = in;
        OutputLimiter lim; lim.prepare (kSr);
        for (int pos = 0; pos < n;)
        {
            const int b = juce::jmin (n - pos, 1 + rnd.nextInt (700));
            lim.process (out.l.data() + pos, out.r.data() + pos, b);
            pos += b;
        }
        const int lat = lim.getLatencySamples();
        bool linked = true;
        for (int i = 0; i + lat < n; ++i)
            if (std::abs (in.l[(size_t) i]) > 0.05f && std::abs (in.r[(size_t) i]) > 0.05f)
                linked &= std::abs (out.l[(size_t) (i + lat)] / in.l[(size_t) i] - out.r[(size_t) (i + lat)] / in.r[(size_t) i]) < 1.0e-4f;
        const float outTp = tp.peak (out);
        const float tpLimit = fullBand ? 0.0f : -0.5f;
        check (peakOf (out) <= ceiling && db (outTp) <= tpLimit && peakOf (in) > 3.0f,
               juce::String (fullBand ? "full-band" : "18 kHz band-limited") + " overs up to +12 dBFS (sines, noise bursts, clicks): no sample above -1 dBFS, true peak <= "
                   + juce::String (tpLimit, 1) + " dBTP",
               "in " + juce::String (db (peakOf (in)), 1) + " dBFS, true " + juce::String (db (tp.peak (in)), 1) + " dBTP -> out sample " + juce::String (db (peakOf (out)), 3)
                   + " dBFS, true " + juce::String (db (outTp), 2) + " dBTP; rounding guard " + juce::String (lim.getGuardedSamples()) + " of " + juce::String (2 * n) + " samples");
        check (linked, "both channels share the gain (the stereo image does not move)");
        check (lim.getGuardedSamples() * 10000 < 2 * (juce::int64) n, "the guard only catches float rounding (fewer than 1 sample in 10 000)",
               juce::String (lim.getGuardedSamples()) + " samples");
    }

    // Smooth attack (look-ahead): a step to +6 dB above the ceiling. The gain starts falling before the over and
    // changes by at most 1 / window of the reduction per sample; no sample above the ceiling.
    {
        std::vector<float> m ((size_t) kSr, 0.0f), gains;
        for (int i = 0; i < kSr; ++i) m[(size_t) i] = (i < 10000 ? 0.3f : 2.0f * ceiling) * (float) std::sin (2 * juce::MathConstants<double>::pi * 80 * i / kSr);
        const auto in = m;
        OutputLimiter lim; lim.prepare (kSr);
        for (int i = 0; i < kSr; ++i) { lim.process (&m[(size_t) i], nullptr, 1); gains.push_back (lim.getGain()); }
        const int lat = lim.getLatencySamples();
        int firstReduced = -1;
        for (int i = 0; i < kSr && firstReduced < 0; ++i) if (gains[(size_t) i] < 1.0f) firstReduced = i - lat;   // in input time
        float maxStep = 0;
        for (size_t i = 1; i < gains.size(); ++i) maxStep = std::max (maxStep, std::abs (gains[i] - gains[i - 1]));
        int firstOver = 10000; while (std::abs (in[(size_t) firstOver]) <= ceiling) ++firstOver;
        float sp = 0; for (auto v : m) sp = std::max (sp, std::abs (v));
        check (firstReduced >= 0 && firstReduced < firstOver && maxStep <= 0.5f / (float) (lat - OutputLimiter::kInterpHalf + 1) + 1e-4f && sp <= ceiling,
               "look-ahead attack: the gain ramps down before the first over, no step, no sample above the ceiling",
               "ramp starts " + juce::String (firstOver - firstReduced) + " samples before the over; largest gain step " + juce::String (maxStep, 5) + " per sample");
    }

    // Program-dependent release: after a 5 ms transient 6 dB over, the gain is back within 0.1 dB in well under
    // 300 ms; after 1.5 s of sustained over, it recovers slowly (no pumping), still reduced 300 ms later.
    {
        auto recovery = [&] (int overSamples, float& reducedAt300)
        {
            std::vector<float> m ((size_t) (5 * kSr), 0.0f);
            for (int i = 0; i < (int) m.size(); ++i)
                m[(size_t) i] = (i >= 1000 && i < 1000 + overSamples ? 2.0f * ceiling : 0.1f) * (float) std::sin (2 * juce::MathConstants<double>::pi * 200 * i / kSr);
            OutputLimiter lim; lim.prepare (kSr);
            const int lat = lim.getLatencySamples();
            int back = -1;
            for (int i = 0; i < (int) m.size(); ++i)
            {
                lim.process (&m[(size_t) i], nullptr, 1);
                const int t = i - lat - (1000 + overSamples);   // input time after the end of the over
                if (t == (int) (0.3 * kSr)) reducedAt300 = -db (lim.getGain());
                if (t > 0 && back < 0 && lim.getGain() > juce::Decibels::decibelsToGain (-0.1f)) back = t;
            }
            return back;
        };
        float r1 = 0, r2 = 0;
        const int shortBack = recovery (240, r1), longBack = recovery (int (1.5 * kSr), r2);
        check (shortBack > 0 && shortBack < (int) (0.3 * kSr) && longBack > shortBack * 2 && r2 > 0.3f,
               "program-dependent release: fast after a transient, slow after a sustained over",
               "back within 0.1 dB " + juce::String (shortBack / 48.0, 0) + " ms after a 5 ms over, " + juce::String (longBack / 48.0, 0)
                   + " ms after 1.5 s (still " + juce::String (r2, 2) + " dB down at 300 ms)");
    }

    // Slow release at any depth and any rate (regression: the slow envelope was zeroed while charging whenever
    // held x chargeCoef < 1e-5, so it only built up above about 5.7 dB of reduction at 44.1 / 48 kHz and 28 dB at
    // 96 kHz; a 1 s over of 4 dB then released like a 5 ms one). Over 4 dB above the ceiling (and 12 dB at 96 kHz),
    // 5 ms or 1 s long: reduction 100 ms and 400 ms after the end of the over, in input time.
    {
        auto releaseAt = [&] (double rate, double overSeconds, float overDb, float& at100, float& at400)
        {
            const int sr = (int) rate, start = sr / 10, over = (int) std::lround (overSeconds * rate);
            std::vector<float> m ((size_t) (start + over + sr), 0.0f);
            const float hot = ceiling * juce::Decibels::decibelsToGain (overDb);
            for (int i = 0; i < (int) m.size(); ++i)
                m[(size_t) i] = (i >= start && i < start + over ? hot : 0.1f) * (float) std::sin (2 * juce::MathConstants<double>::pi * 200 * i / rate);
            OutputLimiter lim; lim.prepare (rate);
            const int lat = lim.getLatencySamples();
            at100 = at400 = -1.0f;
            for (int i = 0; i < (int) m.size(); ++i)
            {
                lim.process (&m[(size_t) i], nullptr, 1);
                const int t = i - lat - (start + over);
                if (t == (int) std::lround (0.1 * rate)) at100 = -db (lim.getGain());
                if (t == (int) std::lround (0.4 * rate)) at400 = -db (lim.getGain());
            }
        };
        juce::String detail;
        bool ok = true;
        float lo400 = 1.0e9f, hi400 = -1.0e9f;
        for (double rate : { 44100.0, 48000.0, 96000.0 })
        {
            float s100, s400, l100, l400;
            releaseAt (rate, 0.005, 4.0f, s100, s400);
            releaseAt (rate, 1.0, 4.0f, l100, l400);
            ok &= s400 < 0.1f && l400 > 0.6f && l100 > s100 + 0.6f;
            lo400 = std::min (lo400, l400); hi400 = std::max (hi400, l400);
            detail << juce::String (rate / 1000.0, 1) << " kHz: 5 ms over " << juce::String (s100, 2) << " / " << juce::String (s400, 3) << " dB, 1 s over "
                   << juce::String (l100, 2) << " / " << juce::String (l400, 2) << " dB;  ";
        }
        float h100, h400;
        releaseAt (96000.0, 1.0, 12.0f, h100, h400);
        ok &= hi400 - lo400 < 0.15f && h400 > 1.5f;
        detail << "96 kHz, 1 s 12 dB over " << juce::String (h100, 2) << " / " << juce::String (h400, 2) << " dB (at 100 / 400 ms)";
        check (ok, "slow release charges at any depth, the same at 44.1, 48 and 96 kHz: a 1 s over of 4 dB still > 0.6 dB down 400 ms later, a 5 ms one < 0.1 dB",
               detail.trim());
    }

    // An over far below the old 'negligible' threshold (1e-5 relative, 0.0001 dB) and an over of one ulp are limited
    // too (regression: samples at ceiling x (1 + 5e-6) passed through untouched).
    {
        juce::String detail;
        bool ok = true;
        for (float a : { ceiling * (1.0f + 5.0e-6f), std::nextafter (ceiling, 2.0f), std::nextafter (std::nextafter (ceiling, 2.0f), 2.0f) })
        {
            std::vector<float> l ((size_t) kSr, 0.0f), r ((size_t) kSr, 0.0f);
            for (int k = 0; k < 20; ++k) { l[(size_t) (1000 + k * 2000)] = a; r[(size_t) (1500 + k * 2000)] = -a; }
            OutputLimiter lim; lim.prepare (kSr);
            lim.process (l.data(), r.data(), kSr);
            int above = 0;
            for (int i = 0; i < kSr; ++i) above += (std::abs (l[(size_t) i]) > ceiling) + (std::abs (r[(size_t) i]) > ceiling);
            ok &= above == 0;
            detail << "input " << juce::String (db (a), 6) << " dBFS: " << above << " of 40 above the ceiling;  ";
        }
        check (ok, "tiny overs (5e-6 relative, one or two ulps) never pass: no output sample above the ceiling", detail.trim());
    }

    // The ceiling is a sample-peak one: a 16-tap interpolator under-reads content close to Nyquist, so the true peak
    // of the output is not guaranteed below -1 dBTP. Sines near Nyquist and full-band white noise, 12 dB over, at
    // three rates: reported; the sample peak is held.
    {
        juce::String detail;
        float worstTp = 0, worstSp = 0;
        for (double rate : { 44100.0, 48000.0, 96000.0 })
            for (double frac : { 0.40, 0.45, 0.48, -1.0 })
            {
                const int len = (int) rate;
                std::vector<float> m ((size_t) len);
                for (int i = 0; i < len; ++i)
                    m[(size_t) i] = juce::Decibels::decibelsToGain (11.0f) * (frac > 0 ? (float) std::sin (2 * juce::MathConstants<double>::pi * frac * i + 0.3) : rnd.nextFloat() * 2 - 1);
                OutputLimiter lim; lim.prepare (rate);
                lim.process (m.data(), nullptr, len);
                float sp = 0; for (int i = len / 4; i < len; ++i) sp = std::max (sp, std::abs (m[(size_t) i]));
                const float t = tp.peak (m, (size_t) len / 4, (size_t) len - 200);
                worstTp = std::max (worstTp, t); worstSp = std::max (worstSp, sp);
                detail << juce::String (rate / 1000.0, 1) << " kHz " << (frac > 0 ? juce::String (frac, 2) + " fs" : juce::String ("noise")) << " " << juce::String (db (t), 2) << " dBTP  ";
            }
        std::cout << "    true peak of near-Nyquist sines and full-band noise 12 dB over the ceiling: " << detail << "\n";
        check (worstSp <= ceiling && db (worstTp) <= 1.0f, "near-Nyquist sines and full-band noise 12 dB over: sample peak <= -1 dBFS; true peak not guaranteed (reported, < +1 dBTP)",
               "sample " + juce::String (db (worstSp), 3) + " dBFS, true peak up to " + juce::String (db (worstTp), 2) + " dBTP");
    }

    // The processor's deepest-reduction statistic (fx::lowerAtomicTo, regression: it was a separate load and store,
    // so a lower value written between them by one thread, or an exchange by the taking thread, could be overwritten
    // or skipped). Three threads lower one atomic with distinct descending values while a fourth exchanges it: the
    // lowest value written must come out, in a take or at the end, in every round.
    {
        constexpr int writes = 100000, rounds = 8;
        int exact = 0;
        size_t takes = 0;
        for (int round = 0; round < rounds; ++round)
        {
            std::atomic<float> shared { 1.0f };
            std::atomic<bool> done { false };
            std::atomic<int> ready { 0 };
            std::vector<float> taken;
            taken.reserve (1 << 21);
            std::thread taker ([&] { ++ready; while (ready.load() < 4) {} while (! done.load()) { taken.push_back (shared.exchange (1.0f)); std::this_thread::yield(); } });
            std::vector<std::thread> writers;
            for (int w = 0; w < 3; ++w)
                writers.emplace_back ([&, w]
                {
                    ++ready; while (ready.load() < 4) {}
                    for (int i = writes - 1; i >= 0; --i) fx::lowerAtomicTo (shared, 0.25f + (float) (3 * i + w) * (0.5f / (3.0f * writes)));
                });
            for (auto& t : writers) t.join();
            done = true;
            taker.join();
            taken.push_back (shared.exchange (1.0f));
            takes += taken.size();
            float lowest = 1.0f;
            for (auto v : taken) lowest = std::min (lowest, v);
            exact += same (lowest, 0.25f);
        }
        std::atomic<float> single { 1.0f };
        for (float v : { 0.9f, 0.7f, 0.8f, 0.6f, 0.95f }) fx::lowerAtomicTo (single, v);
        check (exact == rounds && same (single.load(), 0.6f), "deepest-reduction statistic: lock-free atomic minimum, no lowest value lost against concurrent writes and takes",
               juce::String (exact) + " of " + juce::String (rounds) + " rounds exact; " + juce::String ((int) takes) + " takes during " + juce::String (rounds * 3 * writes) + " writes");
    }

    // Distortion: THD+N of sines held 3 dB over the ceiling (steady state, slow release charged) and of the same
    // sines below it (the meter's own floor).
    {
        juce::String detail;
        double worst = -200;
        for (double hz : { 50.0, 200.0, 1000.0, 5000.0 })
        {
            std::vector<float> m ((size_t) (3 * kSr));
            for (int i = 0; i < (int) m.size(); ++i) m[(size_t) i] = juce::Decibels::decibelsToGain (OutputLimiter::kCeilingDb + 3.0f) * (float) std::sin (2 * juce::MathConstants<double>::pi * hz * i / kSr);
            OutputLimiter lim; lim.prepare (kSr);
            lim.process (m.data(), nullptr, (int) m.size());
            const double d = thdN (m, (size_t) (1.5 * kSr), (size_t) (2.5 * kSr), hz, kSr);
            worst = std::max (worst, d);
            detail << juce::String (hz, 0) << " Hz " << juce::String (d, 1) << " dB (GR " << juce::String (-db (lim.getGain()), 1) << ")  ";
        }
        std::cout << "    THD+N, sine 3 dB over the ceiling, steady: " << detail << "\n";
        check (worst < -80.0, "distortion: sines held 3 dB over the ceiling: THD+N below -80 dB at 50 Hz .. 5 kHz (the 20 ms hold keeps the gain still)", detail.trim());
    }

    // Mono, non-finite input, reset, bypass (same delay, no gain).
    {
        std::vector<float> m (1000, 0.0f);
        m[100] = 3.0f;
        OutputLimiter lim; lim.prepare (kSr);
        lim.process (m.data(), nullptr, 1000);
        float sp = 0; for (auto v : m) sp = std::max (sp, std::abs (v));
        check (sp <= ceiling && sp > 0.5f * ceiling, "mono: a +9.5 dBFS click is held at or below the ceiling");
        std::vector<float> l (2048, 0.1f), r (2048, 0.1f);
        l[10] = std::numeric_limits<float>::infinity(); r[20] = std::numeric_limits<float>::quiet_NaN();
        lim.reset();
        lim.process (l.data(), r.data(), 2048);
        lim.reset();
        std::vector<float> l2 (2048, 0.1f), r2 (2048, 0.1f);
        lim.process (l2.data(), r2.data(), 2048);
        check (same (l2[2000], 0.1f) && same (lim.getGain(), 1.0f), "non-finite input: after the reset the processor does, unity gain again (no stuck state)");
        std::vector<float> b (1000, 0.0f);
        b[100] = 3.0f;
        lim.reset();
        lim.process (b.data(), nullptr, 1000, false);
        check (same (b[(size_t) (100 + lim.getLatencySamples())], 3.0f), "inactive (tests only): same delay, no gain change");
        check (standaloneLimiterPeak (8.0f) <= ceiling, "OutputLimiter.h compiles on its own (first include of its translation unit)");
    }

    // CPU: the limiter alone on a loud stereo signal (detection runs on every sample near the ceiling).
    {
        Stereo in ((size_t) n);
        for (int i = 0; i < n; ++i) { in.l[(size_t) i] = 1.5f * (rnd.nextFloat() * 2 - 1); in.r[(size_t) i] = 1.5f * (rnd.nextFloat() * 2 - 1); }
        OutputLimiter lim; lim.prepare (kSr);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int pos = 0; pos + 512 <= n; pos += 512) lim.process (in.l.data() + pos, in.r.data() + pos, 512);
        const double us = (juce::Time::getMillisecondCounterHiRes() - t0) * 1000.0 / (n / 512);
        check (us < 100.0, "CPU: a 512-sample stereo block limited all the time", juce::String (us, 1) + " us per block (" + juce::String (us / 10667.0 * 100.0, 2) + " % of real time at 48 kHz)");
    }
}

//==============================================================================
// Synthetic instruments: one sample every 3 semitones (C1..C7), 1.5 s, 48 kHz stereo float.
// 'impulsive': a mallet-like click of the same polarity on every note (high crest factor) + a short decaying tone.
// Otherwise a smooth tone (10 ms attack, 4 s decay, a phase of its own per note), no transient.
Instrument::Ptr makeInstrument (bool impulsive, const LoadOptions& opt, double level = 1.0)
{
    auto inst = Instrument::Ptr (new Instrument());
    inst->id = impulsive ? "synthetic/mallet" : "synthetic/smooth";
    std::vector<int> roots, vels, rrs;
    std::vector<bool> rel;
    std::vector<float> tunes;
    std::vector<SampleAnalysis> an;
    const double sr = 48000.0;
    for (int root = 24; root <= 96; root += 3)
    {
        SampleData d;
        d.isInt16 = false;
        d.numChannels = 2;
        d.numFrames = (juce::int64) (1.5 * sr);
        d.sampleRate = sr;
        d.f32.calloc ((size_t) d.stride() * 2);
        const double hz = 440.0 * std::pow (2.0, (root - 69) / 12.0);
        const double phase = juce::MathConstants<double>::twoPi * std::fmod (root * 0.618034, 1.0);
        std::vector<std::vector<float>> copy (2, std::vector<float> ((size_t) d.numFrames));
        for (int c = 0; c < 2; ++c)
        {
            auto* p = d.f32.get() + (size_t) c * (size_t) d.stride() + SampleData::kPadBefore;
            for (juce::int64 n = 0; n < d.numFrames; ++n)
            {
                const double t = (double) n / sr;
                const double tone = std::sin (juce::MathConstants<double>::twoPi * hz * t + 0.7 * c);
                const double tone2 = std::sin (juce::MathConstants<double>::twoPi * hz * t + phase + 0.7 * c);   // own phase per note
                const double v = impulsive ? 0.9 * std::exp (-t / 0.0004) + 0.08 * std::exp (-t / 0.12) * tone
                                           : 0.3 * (1.0 - std::exp (-t / 0.01)) * std::exp (-t / 4.0) * tone2;
                p[n] = (float) (level * v);
                copy[(size_t) c][(size_t) n] = (float) (level * v);
            }
        }
        d.startFrame = 0;
        d.endFrame = d.numFrames;
        const float* chans[] = { copy[0].data(), copy[1].data() };
        an.push_back (analyseSample (chans, 2, d.numFrames, sr, root));
        inst->samples.push_back (std::move (d));
        roots.push_back (root); vels.push_back (-1); rrs.push_back (-1); rel.push_back (false); tunes.push_back (0.0f);
    }
    finaliseInstrument (*inst, roots, vels, rrs, rel, tunes, an, opt);
    return inst;
}

// Renders notes (all struck at frame 0 unless 'spacing' > 0) through the voice engine at velocity 127; returns the peak.
float renderPeak (const Instrument& inst, const std::vector<int>& keys, int spacing = 0, bool pedal = false, double seconds = 2.0)
{
    VoiceManager vm;
    vm.prepare (kSr);
    if (pedal) vm.setSustainPedal (true);
    const int total = (int) (seconds * kSr), block = 256;
    std::vector<float> l ((size_t) block), r ((size_t) block);
    float pk = 0.0f;
    size_t next = 0;
    for (int pos = 0; pos < total; pos += block)
    {
        while (next < keys.size() && (int) next * spacing < pos + block)
        {
            // Notes inside a block start at its beginning: spacing is rounded to the block (256 frames, 5 ms).
            vm.noteOn (&inst, 0, keys[next], 127);
            ++next;
        }
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        vm.render (l.data(), r.data(), block, 0.0f, 0.0f);
        for (int i = 0; i < block; ++i) pk = std::max ({ pk, std::abs (l[(size_t) i]), std::abs (r[(size_t) i]) });
    }
    vm.resetImmediately();
    return pk;
}

void testEstimatorSynthetic()
{
    section ("Loud-playing peak estimator (synthetic instruments)");
    LoadOptions before;                      // the calibration before the estimator existed: single-note peak cap only
    before.maxLoudPlayingPeakDb = 1000.0f;
    const LoadOptions now;
    const std::vector<int> cluster { 60, 61, 62, 63, 64, 65, 66, 67, 68, 69 }, chord { 36, 43, 48, 52, 55, 60, 64, 67, 72, 76 };

    auto oldMallet = makeInstrument (true, before);
    const float oldCluster = renderPeak (*oldMallet, cluster);
    check (oldCluster > 1.0f, "impulsive instrument, old calibration: a ten-key cluster at velocity 127 clips",
           "peak " + juce::String (db (oldCluster), 1) + " dBFS (single-note peak cap " + juce::String (before.maxPeakAfterGainDb, 1) + " dBFS)");

    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    const float est = estimateLoudPlayingPeakDb (*oldMallet);
    const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
    const float est2 = estimateLoudPlayingPeakDb (*oldMallet);
    // The estimate (worst gesture) is at least the rendered cluster and the rendered chord, and close to them (same
    // polarity clicks: every ten-key gesture is equally bad).
    const float rendered = std::max (oldCluster, renderPeak (*oldMallet, chord));
    const float estAfterGain = est + oldMallet->levelGainDb;
    check (same (est, est2) && estAfterGain >= db (rendered) - 0.1f && estAfterGain <= db (rendered) + 1.0f,
           "estimate: deterministic, matches the rendered chord / cluster (old gain applied in both)",
           "estimate " + juce::String (estAfterGain, 2) + " dBFS, rendered " + juce::String (db (rendered), 2) + " dBFS, "
               + juce::String (ms, 1) + " ms");
    check (ms < 250.0, "estimate: cheap at load time", juce::String (ms, 1) + " ms for " + juce::String ((int) oldMallet->samples.size()) + " samples");

    auto mallet = makeInstrument (true, now);
    const float c1 = renderPeak (*mallet, cluster), c2 = renderPeak (*mallet, chord), c3 = renderPeak (*mallet, { 36, 40, 43, 48, 52, 55, 60, 64, 67, 72, 76, 79, 84, 88, 91, 96 }, 2400, true, 3.0);
    const float worst = std::max ({ c1, c2, c3 });
    check (worst < juce::Decibels::decibelsToGain (now.maxLoudPlayingPeakDb + 0.5f) && std::abs (mallet->loudPlayingPeakDb - now.maxLoudPlayingPeakDb) < 0.01f,
           "impulsive instrument, new calibration: cluster / chord / pedalled arpeggio at most the estimate cap ("
               + juce::String (now.maxLoudPlayingPeakDb, 1) + " dBFS before the limiter)",
           "cluster " + juce::String (db (c1), 1) + ", chord " + juce::String (db (c2), 1) + ", arpeggio " + juce::String (db (c3), 1) + " dBFS; gain "
               + juce::String (oldMallet->levelGainDb, 1) + " -> " + juce::String (mallet->levelGainDb, 1) + " dB");

    // An instrument with headroom: recorded so quietly that the loudness correction stops at its limit (+12 dB).
    auto oldQuiet = makeInstrument (false, before, 0.0003), quiet = makeInstrument (false, now, 0.0003);
    check (same (quiet->levelGainDb, oldQuiet->levelGainDb) && same (quiet->levelGainDb, now.maxGainDb) && quiet->loudPlayingPeakDb < now.maxLoudPlayingPeakDb,
           "instrument with headroom: level unchanged",
           "gain " + juce::String (quiet->levelGainDb, 2) + " dB, estimated loud-playing peak " + juce::String (quiet->loudPlayingPeakDb, 1) + " dBFS");
    check (mallet->loudnessDb < oldMallet->loudnessDb && std::abs (mallet->loudnessDb - (oldMallet->loudnessDb + mallet->levelGainDb - oldMallet->levelGainDb)) < 0.01f,
           "matched loudness reported: lowered by exactly what the headroom cap takes",
           juce::String (oldMallet->loudnessDb, 1) + " -> " + juce::String (mallet->loudnessDb, 1) + " dB RMS");

    LoadOptions off; off.loudnessMatch = false;
    auto raw = makeInstrument (true, off);
    check (same (raw->levelGainDb, 0.0f) && same (raw->levelGain, 1.0f), "loudness matching off: no level gain, no cap");
}

// A slowly swelling sound (peak about 0.8 s after the onset), streamed with a short preload: the estimate must read
// the files past the resident part, otherwise its level would depend on the streaming settings.
void testEstimatorStreamed()
{
    section ("Loud-playing peak estimator: streamed samples are read past their resident part");
    auto lib = testTempFolder().getChildFile ("swellkeys-level-swell");
    lib.deleteRecursively();
    bool written = true;
    for (int root : { 48, 54, 60, 66, 72, 78 })
    {
        auto f = lib.getChildFile ("Pads").getChildFile ("Swell").getChildFile ("Swell_" + juce::MidiMessage::getMidiNoteName (root, true, true, 3) + ".wav");
        f.getParentDirectory().createDirectory();
        std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
        juce::WavAudioFormat wav;
        auto w = out != nullptr ? wav.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (kSr).withNumChannels (2).withBitsPerSample (16)) : nullptr;
        if (w == nullptr) { written = false; continue; }
        const int n = 3 * kSr;
        juce::AudioBuffer<float> b (2, n);
        const double hz = 440.0 * std::pow (2.0, (root - 69) / 12.0);
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) i / kSr, env = std::pow (std::sin (juce::MathConstants<double>::pi * juce::jmin (1.0, t / 1.6)), 2.0);
            for (int c = 0; c < 2; ++c) b.setSample (c, i, (float) (0.5 * env * std::sin (juce::MathConstants<double>::twoPi * hz * t + 0.5 * c + root)));
        }
        written &= w->writeFromAudioSampleBuffer (b, 0, n);
    }
    DisplayNames names; names.loadBuiltIn();
    const auto model = LibraryScanner::scan (lib, names);
    check (written && model.instruments.size() == 1 && model.instruments.front().samples.size() == 6, "slow-swell library written and scanned");
    if (model.instruments.size() != 1) return;
    LoadOptions ram; ram.streaming = StreamingMode::off;
    LoadOptions st; st.streaming = StreamingMode::always; st.preloadFrames = 4096;
    auto a = loadInstrument (model.instruments.front(), lib, ram, {}, nullptr), b = loadInstrument (model.instruments.front(), lib, st, {}, nullptr);
    if (a.instrument == nullptr || b.instrument == nullptr) { check (false, "slow-swell instrument loads", a.error + b.error); return; }
    const float ea = estimateLoudPlayingPeakDb (*a.instrument), eb = estimateLoudPlayingPeakDb (*b.instrument);
    check (b.instrument->streamedSampleCount() == 6 && same (ea, eb) && same (a.instrument->levelGainDb, b.instrument->levelGainDb),
           "streamed with a 4096-frame preload: same estimate and level as in RAM",
           juce::String (ea, 3) + " / " + juce::String (eb, 3) + " dBFS, gain " + juce::String (a.instrument->levelGainDb, 2) + " / "
               + juce::String (b.instrument->levelGainDb, 2) + " dB, " + juce::String (b.instrument->streamedSampleCount()) + " streamed");
    // What the resident part alone could give (the first 85 ms of a swell, at most 16 voices of its peak): far lower,
    // so the files were really read.
    float residentOnly = 0.0f;
    for (auto& smp : b.instrument->samples)
        for (juce::int64 i = smp.startFrame; i < smp.numFrames; ++i)
            residentOnly = std::max ({ residentOnly, std::abs ((float) smp.channel16 (0)[i]) / 32768.0f, std::abs ((float) smp.channel16 (1)[i]) / 32768.0f });
    check (eb > db (residentOnly) + 24.1f, "the estimate sees the swell, not only the resident 85 ms (16 voices of it: +24 dB at most)",
           "resident peak " + juce::String (db (residentOnly), 1) + " dBFS, estimate " + juce::String (eb, 1) + " dBFS");
    lib.deleteRecursively();
}

//==============================================================================
// Real library through the processor with the current defaults (each instrument's preset: reverb and delay on).
// Two processors play exactly the same events: A with the output limiter, B without (same latency, no gain), so B
// is the signal entering the limiter and A what leaves the plug-in.
// Largest difference of matched loudness between two instruments of the library (headroom cap included).
constexpr float kMaxLoudnessSpreadDb = 8.0f;

// (a)..(e) release their keys (and the pedal) at 1.5 s (2.5 s); (f)..(h) are (a), (c), (d) held through the whole
// 3 s window, worst of kHeldRepeats repetitions: chords held long keep building up on some instruments (sustained
// partials, delay and reverb), so the limiter works harder and longer than on the short gestures.
enum Gesture { gChord, gCluster, gArpeggio, gChord100, gGlissando, gChordHeld, gArpeggioHeld, gChord100Held, gSingle, kGestures };
const char* const gestureNames[kGestures] = { "(a) 10-note chord vel 127", "(b) 10-key cluster vel 127", "(c) pedalled 16-note arpeggio vel 127",
                                              "(d) 10-note chord vel 100", "(e) 20-note glissando vel 127", "(f) 10-note chord vel 127 held 3 s",
                                              "(g) pedalled arpeggio vel 127, pedal held 3 s", "(h) 10-note chord vel 100 held 3 s", "single C4 vel 127" };

// Held gestures are played kHeldRepeats times in a row (the round robins move on between them) and the worst
// repetition is kept: which sample of each key sounds changes how the partials of a long chord add up.
constexpr int kHeldRepeats = 4;
bool isHeldGesture (int g) { return g == gChordHeld || g == gArpeggioHeld || g == gChord100Held; }

// The same gesture with its keys and pedal held to the end of the measuring window (no note-off, no pedal up).
Events heldThroughWindow (const Events& ev)
{
    Events out;
    for (auto& e : ev)
        if (! e.second.isNoteOff() && ! e.second.isAllNotesOff() && ! (e.second.isSustainPedalOff())) out.push_back (e);
    return out;
}

Events withVelocity (Events ev, int velocity)
{
    for (auto& [t, m] : ev) if (m.isNoteOn()) m = juce::MidiMessage::noteOn (m.getChannel(), m.getNoteNumber(), (juce::uint8) velocity);
    return ev;
}

Events gestureEvents (int g)
{
    switch (g)
    {
        case gChord:     return twoHandChord();
        case gCluster:   return middleCluster();
        case gArpeggio:  return pedalArpeggio();
        case gChord100:  return withVelocity (twoHandChord(), 100);
        case gGlissando: return glissando();
        case gChordHeld:     return heldThroughWindow (twoHandChord());
        case gArpeggioHeld:  return heldThroughWindow (pedalArpeggio());
        case gChord100Held:  return heldThroughWindow (withVelocity (twoHandChord(), 100));
        default:         return singleNote();
    }
}

struct GestureResult
{
    float inPeak = 0, inTp = 0;     // entering the limiter (B): sample peak, true peak (linear)
    float outPeak = 0, outTp = 0;   // leaving the plug-in (A)
    float grDb = 0;                 // deepest gain reduction (dB, >= 0)
    double grMs = 0;                // time with the gain below unity (until exactly back to unity)
    double gr01Ms = 0;              // time with more than 0.1 dB of reduction (from the limited / unlimited ratio)
};

struct Distortion
{
    int gesture = -1;
    float grDb = 0;
    double residualDb = 0, residualLimitedDb = 0;  // A - k B relative to A (k: energy match), whole window / where the gain is reduced
    double bandRiseDb = -200, bandDropDb = 0;      // largest rise / drop of an octave band of A vs B (bands within 60 dB of the loudest)
    double addedDb = -200;                         // largest energy created in an octave band (A - B > 0), relative to the loudest band
    double addedADb = -200;                        // the same, A-weighted (band and loudest band weighted at their centres)
    juce::String bands;
};

struct InstrumentLevels
{
    juce::String id, error;
    float levelGainDb = 0;
    float loudnessDb = -150, estimatedPeakDb = -150;   // the loader's matched loudness and loud-playing peak estimate (before the limiter)
    float headroomCutDb = 0;                          // what the loud-playing estimate took from the loudness match
    double estimateMs = 0;                            // estimateLoudPlayingPeakDb on the loaded instrument
    float singleRmsDb = -200;   // single C4 at velocity 127, 400 ms from its onset, as heard (effects on)
    GestureResult g[kGestures];
    Distortion distortion;
    float extremeLimited = 0, extremeLimitedTp = 0, extremeOpen = 0, extremeGrDb = 0;   // 20 notes ff, master +6 dB, effects on
    float glissandoDry = 0, cluster12Dry = 0;   // gestures outside the estimate, dry, entering the limiter (linear)
    struct AtRate { double rate; float chord, cluster; };
    std::vector<AtRate> rates;                  // estimated chord / cluster, dry, entering the limiter, at 48 / 44.1 / 96 kHz
    float estChord = -150, estCluster = -150;   // the loader's estimate of those two exact gestures, after the level gain (dB)
};

Events twentyNotes()
{
    Events ev;
    for (int k : { 36, 43, 48, 52, 55, 60, 62, 64, 65, 67, 69, 71, 72, 74, 76, 79, 81, 84, 88, 91 })
        ev.push_back ({ 0, juce::MidiMessage::noteOn (1, k, (juce::uint8) 127) });
    ev.push_back ({ (int) (1.5 * kSr), juce::MidiMessage::allNotesOff (1) });
    ev.push_back ({ 3 * kSr, juce::MidiMessage::allSoundOff (1) });
    return ev;
}

double energy (const Stereo& s, size_t from, size_t to)
{
    double e = 0;
    for (size_t i = from; i < std::min (to, s.size()); ++i) e += (double) s.l[i] * s.l[i] + (double) s.r[i] * s.r[i];
    return e;
}

// Limited (a) vs unlimited (b) render of the same gesture: residual after an energy-matched scale, and the octave
// band spectra (Welch, 4096-point Hann) of a against b over the 2 s after the onset. A gain at or below unity can
// only take energy away from a band; energy the limited render has in excess of the unlimited one in any band was
// created by the gain modulation (sidebands, distortion).
Distortion compareRenders (const Stereo& a, const Stereo& b, size_t onset, size_t reducedFrom, size_t reducedTo)
{
    Distortion d;
    auto residual = [&] (size_t from, size_t to)
    {
        const double k = std::sqrt (energy (a, from, to) / std::max (1e-30, energy (b, from, to)));
        double e = 0;
        for (size_t i = from; i < std::min (to, a.size()); ++i)
        {
            const double dl = a.l[i] - k * b.l[i], dr = a.r[i] - k * b.r[i];
            e += dl * dl + dr * dr;
        }
        return 10.0 * std::log10 (e / std::max (1e-30, energy (a, from, to)) + 1e-30);
    };
    d.residualDb = residual (onset, onset + (size_t) (3 * kSr));
    d.residualLimitedDb = reducedTo > reducedFrom ? residual (reducedFrom, reducedTo) : -300.0;
    const size_t from = onset, to = std::min (a.size(), onset + (size_t) (2 * kSr));
    constexpr size_t N = 4096;
    std::vector<double> pa (N / 2, 0.0), pb (N / 2, 0.0);
    for (size_t start = from; start + N <= to; start += N / 2)
        for (int c = 0; c < 2; ++c)
        {
            std::vector<std::complex<double>> fa (N), fb (N);
            const auto& xa = c == 0 ? a.l : a.r;
            const auto& xb = c == 0 ? b.l : b.r;
            for (size_t i = 0; i < N; ++i)
            {
                const double w = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * (double) i / (double) N);
                fa[i] = w * xa[start + i]; fb[i] = w * xb[start + i];
            }
            fft (fa); fft (fb);
            for (size_t i = 0; i < N / 2; ++i) { pa[i] += std::norm (fa[i]); pb[i] += std::norm (fb[i]); }
        }
    std::vector<std::pair<double, double>> bands;   // (a, b) energy per octave band, 31.25 Hz .. 16 kHz
    // A-weighting at the octave centres (IEC 61672: 31.5 Hz .. 16 kHz), as power ratios.
    const double aWeightDb[] = { -39.4, -26.2, -16.1, -8.6, -3.2, 0.0, 1.2, 1.0, -1.1, -6.6 };
    double loudest = 0, loudestA = 0;
    for (double fc = 31.25; fc <= 16000.0; fc *= 2.0)
    {
        double ea = 0, eb = 0;
        for (size_t i = 1; i < N / 2; ++i)
        {
            const double f = (double) i * kSr / (double) N;
            if (f >= fc / std::sqrt (2.0) && f < fc * std::sqrt (2.0)) { ea += pa[i]; eb += pb[i]; }
        }
        bands.push_back ({ ea, eb });
        loudest = std::max (loudest, eb);
        loudestA = std::max (loudestA, eb * std::pow (10.0, aWeightDb[bands.size() - 1] / 10.0));
    }
    double fc = 31.25;
    size_t bi = 0;
    for (auto [ea, eb] : bands)
    {
        const double wA = std::pow (10.0, aWeightDb[bi++] / 10.0);
        if (eb > loudest * 1e-6 && eb > 0)
        {
            const double diff = 10.0 * std::log10 (ea / eb);
            d.bandRiseDb = std::max (d.bandRiseDb, diff);
            d.bandDropDb = std::min (d.bandDropDb, diff);
            if (ea > eb)
            {
                d.addedDb = std::max (d.addedDb, 10.0 * std::log10 ((ea - eb) / loudest));
                d.addedADb = std::max (d.addedADb, 10.0 * std::log10 ((ea - eb) * wA / loudestA));
            }
            d.bands << (fc < 1000 ? juce::String (fc, 0) : juce::String (fc / 1000.0, 0) + "k") << " " << (diff >= 0 ? "+" : "") << juce::String (diff, 2)
                    << " (" << juce::String (10.0 * std::log10 (ea / loudest), 0) << ")  ";
        }
        fc *= 2.0;
    }
    return d;
}

bool loadInto (SwellKeysProcessor& p, const juce::String& id)
{
    p.setNonRealtime (true);   // offline: a streamed sample never fades out on late disk data
    p.setPlayConfigDetails (0, 2, kSr, 512);
    p.prepareToPlay (kSr, 512);
    waitUntil ([&] { return p.getLibrary().hasScanned(); }, 60000);
    p.loadPreset ("inst:" + id, false);
    if (! waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == id; }, 120000)) return false;
    renderProc (p, {}, kSr / 2);   // the audio thread takes the instrument, the effects wake up (20 ms fade-in)
    return true;
}

InstrumentLevels measureInstrument (const juce::String& id)
{
    InstrumentLevels L;
    L.id = id;
    SwellKeysProcessor a, b;   // a: as shipped; b: same, limiter inactive
    b.setOutputLimiterEnabled (false);
    if (! loadInto (a, id) || ! loadInto (b, id)) { L.error = "not loaded"; return L; }
    if (auto inst = a.getLoadedInstrument())
    {
        L.levelGainDb = inst->levelGainDb; L.loudnessDb = inst->loudnessDb; L.estimatedPeakDb = inst->loudPlayingPeakDb; L.headroomCutDb = inst->headroomCutDb;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const float again = estimateLoudPlayingPeakDb (*inst) + inst->levelGainDb;
        L.estimateMs = juce::Time::getMillisecondCounterHiRes() - t0;
        if (std::abs (again - L.estimatedPeakDb) > 0.001f) L.error = "estimate not reproducible";
        auto exact = [&] (const Events& ev)   // the note-ons of a scenario as one estimator gesture, held over the window
        {
            LoudGesture g;
            g.length = 3 * kSr;
            for (auto& [t, m] : ev) if (m.isNoteOn()) g.notes.push_back ({ m.getNoteNumber(), t });
            return estimateGesturePeakDb (*inst, { g }) + inst->levelGainDb;
        };
        L.estChord = exact (twoHandChord());
        L.estCluster = exact (middleCluster());
    }
    if (param (a, params::id::revOn) < 0.5f && param (a, params::id::dlyOn) < 0.5f) L.error = "the instrument preset has no effect on";

    // The gestures, one after the other, each followed by silence for the voices and the effect tails to die away.
    const auto& tp = truePeakMeter();
    const int window = 3 * kSr, gap = 4 * kSr;
    float deepest = 0;
    for (int step = 0; step < kGestures * kHeldRepeats; ++step)
    {
        const int gi = step / kHeldRepeats;
        if (step % kHeldRepeats > 0 && ! isHeldGesture (gi)) continue;
        auto events = gestureEvents (gi);
        events.push_back ({ window, juce::MidiMessage::controllerEvent (1, 64, 0) });
        events.push_back ({ window, juce::MidiMessage::allSoundOff (1) });
        a.takeLimiterMaxReductionDb();
        const auto limitedBefore = a.getLimitedSampleCount();
        const auto outA = renderProc (a, events, window + gap), outB = renderProc (b, events, window + gap);
        GestureResult r;
        size_t reducedFrom = 0, reducedTo = 0;
        if (! allFinite (outA) || ! allFinite (outB)) { L.error = "non-finite output"; continue; }
        const size_t end = (size_t) (window + a.getLatencySamples());
        r.outPeak = peakOf (outA, 0, end); r.inPeak = peakOf (outB, 0, end);
        r.outTp = tp.peak (outA, 0, end); r.inTp = tp.peak (outB, 0, end);
        r.grDb = a.takeLimiterMaxReductionDb();
        r.grMs = (double) (a.getLimitedSampleCount() - limitedBefore) * 1000.0 / kSr;
        {
            // Both channels share one gain: wherever the unlimited signal is clearly audible, |A| / |B| is that gain.
            const float g01 = juce::Decibels::decibelsToGain (-0.1f);
            int below = 0;
            size_t firstBelow = 0, lastBelow = 0;
            for (size_t i = 0; i < outA.size(); ++i)
            {
                const bool useL = std::abs (outB.l[i]) >= std::abs (outB.r[i]);
                const float bv = useL ? outB.l[i] : outB.r[i], av = useL ? outA.l[i] : outA.r[i];
                if (std::abs (bv) > 1.0e-3f && std::abs (av) < g01 * std::abs (bv))
                {
                    if (below++ == 0) firstBelow = i;
                    lastBelow = i + 1;
                }
            }
            r.gr01Ms = below * 1000.0 / kSr;
            reducedFrom = firstBelow; reducedTo = lastBelow;
        }
        size_t onset = 0;
        while (onset < outA.size() && std::abs (outA.l[onset]) + std::abs (outA.r[onset]) < 1.0e-6f) ++onset;
        if (gi == gSingle)
        {
            const size_t n = (size_t) (0.4 * kSr);
            L.singleRmsDb = (float) (10.0 * std::log10 (energy (outA, onset, onset + n) / (2.0 * (double) n) + 1e-30));
        }
        if (r.grDb > deepest)
        {
            deepest = r.grDb;
            L.distortion = compareRenders (outA, outB, onset, reducedFrom, reducedTo);
            L.distortion.gesture = gi;
            L.distortion.grDb = r.grDb;
        }
        auto& w = L.g[gi];   // worst of the repetitions
        w.inPeak = std::max (w.inPeak, r.inPeak); w.inTp = std::max (w.inTp, r.inTp);
        w.outPeak = std::max (w.outPeak, r.outPeak); w.outTp = std::max (w.outTp, r.outTp);
        w.grDb = std::max (w.grDb, r.grDb); w.grMs = std::max (w.grMs, r.grMs); w.gr01Ms = std::max (w.gr01Ms, r.gr01Ms);
    }

    // Dry, entering the limiter (b): the gestures outside the estimate, then the estimated ones at several host rates
    // (the estimator always renders at 48 kHz with linear interpolation).
    const float revOn = param (b, params::id::revOn), dlyOn = param (b, params::id::dlyOn);
    setParam (b, params::id::revOn, 0.0f);
    setParam (b, params::id::dlyOn, 0.0f);
    renderProc (b, {}, kSr / 2);
    auto rawPeak = [&] (const Events& ev, double rate)
    {
        auto events = ev;
        const int w = (int) (3 * rate);
        events.push_back ({ w, juce::MidiMessage::allSoundOff (1) });
        const auto out = renderProc (b, events, w + (int) rate);
        return allFinite (out) ? peakOf (out, 0, (size_t) w + (size_t) b.getLatencySamples()) : 1.0e9f;
    };
    L.glissandoDry = rawPeak (glissando(), kSr);
    L.cluster12Dry = rawPeak (twelveKeyCluster(), kSr);
    for (double rate : { 48000.0, 44100.0, 96000.0 })
    {
        b.releaseResources();
        b.setPlayConfigDetails (0, 2, rate, 512);
        b.prepareToPlay (rate, 512);
        renderProc (b, {}, 512);
        L.rates.push_back ({ rate, rawPeak (atRate (twoHandChord(), rate), rate), rawPeak (atRate (middleCluster(), rate), rate) });
    }
    b.releaseResources();
    b.setPlayConfigDetails (0, 2, kSr, 512);
    b.prepareToPlay (kSr, 512);
    setParam (b, params::id::revOn, revOn);
    setParam (b, params::id::dlyOn, dlyOn);

    // Extreme case: 20 notes fortissimo, master volume at its maximum (+6 dB), effects on.
    setParam (a, params::id::masterVolume, 6.0f);
    setParam (b, params::id::masterVolume, 6.0f);
    renderProc (a, {}, kSr / 2);   // master volume ramp
    renderProc (b, {}, kSr / 2);
    a.takeLimiterMaxReductionDb();
    const auto limited = renderProc (a, twentyNotes(), 7 * kSr), open = renderProc (b, twentyNotes(), 7 * kSr);
    L.extremeGrDb = a.takeLimiterMaxReductionDb();
    L.extremeLimited = allFinite (limited) ? peakOf (limited) : 1.0e9f;
    L.extremeLimitedTp = allFinite (limited) ? tp.peak (limited) : 1.0e9f;
    L.extremeOpen = allFinite (open) ? peakOf (open) : 1.0e9f;
    return L;
}

// With the default automatic streaming no instrument of a normal library streams, so the estimator's path that reads
// streamed samples from their files only runs with streaming forced on: every instrument loaded streamed (short
// preload), without and with cached analyses, must give exactly the RAM estimate and level.
void testRealLibraryStreamedEstimate (const juce::StringArray& ids)
{
    SwellKeysProcessor p;
    waitUntil ([&] { return p.getLibrary().hasScanned(); }, 60000);
    auto model = p.getLibrary().model();
    int compared = 0, identical = 0, streamedInstruments = 0;
    juce::String mismatches;
    for (auto& id : ids)
    {
        const InstrumentEntry* entry = nullptr;
        for (auto& e : model->instruments) if (e.id == id) entry = &e;
        if (entry == nullptr) continue;
        LoadOptions ram; ram.streaming = StreamingMode::off;
        LoadOptions st; st.streaming = StreamingMode::always; st.preloadFrames = 4096;
        auto a = loadInstrument (*entry, entry->libraryRoot, ram, {}, nullptr);
        auto b = loadInstrument (*entry, entry->libraryRoot, st, {}, nullptr);
        auto cachedEntry = *entry;
        for (auto& smp : cachedEntry.samples)
            for (auto& [path, an] : a.analyses) if (path == smp.relativePath) smp.analysis = an;
        auto c = loadInstrument (cachedEntry, entry->libraryRoot, st, {}, nullptr);
        ++compared;
        if (a.instrument == nullptr || b.instrument == nullptr || c.instrument == nullptr) { mismatches << " " << id << " (load)"; continue; }
        streamedInstruments += b.instrument->streamedSampleCount() > 0 && c.instrument->streamedSampleCount() > 0;
        const float ea = estimateLoudPlayingPeakDb (*a.instrument);
        const bool ok = b.instrument->streamedSampleCount() > 0 && same (ea, estimateLoudPlayingPeakDb (*b.instrument)) && same (ea, estimateLoudPlayingPeakDb (*c.instrument))
                        && same (a.instrument->levelGainDb, b.instrument->levelGainDb) && same (a.instrument->levelGainDb, c.instrument->levelGainDb);
        identical += ok;
        if (! ok) mismatches << " " << id;
    }
    check (compared > 0 && identical == compared,
           "real library, streaming forced on (preload 4096 frames, without and with cached analyses): same loud-playing estimate and level as in RAM",
           juce::String (identical) + " of " + juce::String (compared) + " identical, " + juce::String (streamedInstruments) + " streamed" + mismatches);
}

void testRealLibrary (const juce::File& libraryRoot, bool quick)
{
    section ("Output level with the real library, current defaults (effects on): loudness, loud gestures, look-ahead limiter");
    paths::setLibraryRootOverride (libraryRoot);
    juce::StringArray ids;
    LoadOptions opt;   // the options the library loads with (the defaults)
    {
        SwellKeysProcessor p;
        waitUntil ([&] { return p.getLibrary().hasScanned(); }, 60000);
        opt = p.getLibrary().loadOptions();
        auto m = p.getLibrary().model();
        const int step = quick ? 6 : 1;   // quick: one instrument in six
        for (size_t i = 0; i < m->instruments.size(); i += (size_t) step) ids.add (m->instruments[i].id);
    }
    check (! ids.isEmpty(), "real library: instruments found", juce::String (ids.size()));

    const float ceiling = juce::Decibels::decibelsToGain (fx::OutputLimiter::kCeilingDb);
    const float sampleLimit = juce::Decibels::decibelsToGain (-1.0f), tpLimit = juce::Decibels::decibelsToGain (-0.5f);
    std::vector<InstrumentLevels> all;
    juce::String levels, gestures;
    levels << "    " << juce::String ("instrument").paddedRight (' ', 30) << "  gain   cut  loud   est  C4fx\n";
    gestures << "    " << juce::String ("instrument").paddedRight (' ', 30)
             << "  per gesture: in -> out sample peak / out true peak (dB), limiter GR dB / ms above 0.1 dB / ms until unity;  (a) chord 127 | (b) cluster 127 | (c) arpeggio 127 | (d) chord 100 | (e) glissando 127 | (f) chord 127 held 3 s | (g) arpeggio 127 pedal held 3 s | (h) chord 100 held 3 s\n";
    for (auto& id : ids)
    {
        auto L = measureInstrument (id);
        levels << "    " << id.paddedRight (' ', 30) << dbs (L.levelGainDb) << dbs (L.headroomCutDb) << dbs (L.loudnessDb) << dbs (L.estimatedPeakDb) << dbs (L.singleRmsDb)
               << (L.error.isNotEmpty() ? "   ERROR " + L.error : juce::String()) << "\n";
        gestures << "    " << id.paddedRight (' ', 30);
        for (int gi = 0; gi < gSingle; ++gi)
        {
            const auto& r = L.g[gi];
            gestures << " |" << dbs (db (r.inPeak), 5) << " ->" << dbs (db (r.outPeak), 5) << " /" << dbs (db (r.outTp), 5) << dbs (r.grDb, 5) << " /"
                     << juce::String ((int) std::lround (r.gr01Ms)).paddedLeft (' ', 4) << " /" << juce::String ((int) std::lround (r.grMs)).paddedLeft (' ', 4);
        }
        if (L.distortion.gesture >= 0)
            gestures << " | bands " << juce::String (L.distortion.bandRiseDb, 2) << " / " << juce::String (L.distortion.bandDropDb, 2) << " [" << L.distortion.bands.trim() << "]";
        gestures << "\n";
        all.push_back (L);
    }
    std::cout << levels << gestures;
    double slowest = 0, totalMs = 0;
    for (auto& L : all) { slowest = std::max (slowest, L.estimateMs); totalMs += L.estimateMs; }
    check (slowest < 250.0, "loud-playing estimate: cheap and reproducible at load time",
           "slowest " + juce::String (slowest, 1) + " ms, mean " + juce::String (totalMs / (double) juce::jmax (1, (int) all.size()), 1) + " ms per instrument");

    // What leaves the plug-in: every gesture, every instrument.
    float worstOut = 0, worstOutTp = 0;
    juce::String worstOutId, worstTpId;
    for (auto& L : all)
    {
        float pk = 0, t = 0;
        for (int gi = 0; gi < kGestures; ++gi) { pk = std::max (pk, L.g[gi].outPeak); t = std::max (t, L.g[gi].outTp); }
        if (pk > worstOut) { worstOut = pk; worstOutId = L.id; }
        if (t > worstOutTp) { worstOutTp = t; worstTpId = L.id; }
        check (L.error.isEmpty() && pk <= sampleLimit && t <= tpLimit,
               "output: " + L.id + " - gestures (a)..(h) and a single note, effects on: sample peak <= -1 dBFS, true peak <= -0.5 dBTP",
               L.error.isNotEmpty() ? L.error : "sample " + juce::String (db (pk), 2) + " dBFS, true " + juce::String (db (t), 2) + " dBTP");
    }
    std::cout << "    loudest output: sample " << juce::String (db (worstOut), 2) << " dBFS (" << worstOutId << "), true peak "
              << juce::String (db (worstOutTp), 2) << " dBTP (" << worstTpId << ")\n";

    // The limiter's work per gesture: deepest reduction, how many instruments it touches, time in reduction.
    float grMax[kGestures] {};
    double msMax[kGestures] {}, ms01Max[kGestures] {};
    int touched[kGestures] {};
    juce::String grMaxId[kGestures];
    for (auto& L : all)
        for (int gi = 0; gi < kGestures; ++gi)
        {
            if (L.g[gi].grDb > grMax[gi]) { grMax[gi] = L.g[gi].grDb; grMaxId[gi] = L.id; }
            msMax[gi] = std::max (msMax[gi], L.g[gi].grMs);
            ms01Max[gi] = std::max (ms01Max[gi], L.g[gi].gr01Ms);
            touched[gi] += L.g[gi].grDb > 0.0f;
        }
    auto grSummary = [&] (int gi)
    {
        return juce::String (gestureNames[gi]) + ": max " + juce::String (grMax[gi], 2) + " dB" + (grMaxId[gi].isNotEmpty() ? " (" + grMaxId[gi] + ")" : juce::String())
               + ", " + juce::String (touched[gi]) + " of " + juce::String ((int) all.size()) + " instruments reduced; longest " + juce::String (ms01Max[gi], 0)
               + " ms above 0.1 dB, " + juce::String (msMax[gi], 0) + " ms until back to unity";
    };
    for (int gi = 0; gi < kGestures; ++gi) std::cout << "    limiter, " << grSummary (gi) << "\n";
    check (touched[gSingle] == 0, "limiter: never acts on a single note at velocity 127", grSummary (gSingle));
    check (grMax[gChord100] <= 0.5f, "limiter: ten-note chord at velocity 100 (normal loud playing): 0.5 dB of reduction at most", grSummary (gChord100));
    const float estimatedBound = opt.maxLoudPlayingPeakDb - fx::OutputLimiter::kCeilingDb + 1.0f;   // estimate cap + effects + inter-sample peaks
    // Held 3 s, a velocity-100 chord can be limited a little on some instruments (reported, 1 dB at most).
    check (grMax[gChord100Held] <= 1.0f, "limiter: ten-note chord at velocity 100 held 3 s: 1 dB of reduction at most", grSummary (gChord100Held));
    for (int gi : { gChord, gCluster, gArpeggio, gChordHeld, gArpeggioHeld })
        check (grMax[gi] <= estimatedBound, "limiter: " + juce::String (gestureNames[gi]) + ": " + juce::String (estimatedBound, 1) + " dB of reduction at most", grSummary (gi));
    check (grMax[gGlissando] <= estimatedBound + 2.0f, "limiter: " + juce::String (gestureNames[gGlissando]) + " (outside the estimate): "
           + juce::String (estimatedBound + 2.0f, 1) + " dB of reduction at most", grSummary (gGlissando));
    {
        float worstLimited = 0, worstLimitedTp = 0, quietestOpen = 1.0e9f, loudestOpen = 0, deepest = 0;
        for (auto& L : all)
        {
            worstLimited = std::max (worstLimited, L.extremeLimited);
            worstLimitedTp = std::max (worstLimitedTp, L.extremeLimitedTp);
            quietestOpen = std::min (quietestOpen, L.extremeOpen);
            loudestOpen = std::max (loudestOpen, L.extremeOpen);
            deepest = std::max (deepest, L.extremeGrDb);
        }
        check (worstLimited <= ceiling && worstLimitedTp <= tpLimit, "extreme case (20 notes ff, master +6 dB, effects on): sample peak <= -1 dBFS, true peak <= -0.5 dBTP",
               "with the limiter " + juce::String (db (worstLimited), 2) + " dBFS, " + juce::String (db (worstLimitedTp), 2) + " dBTP, reduction up to "
                   + juce::String (deepest, 1) + " dB; without it " + juce::String (db (quietestOpen), 1) + " .. " + juce::String (db (loudestOpen), 1) + " dBFS");
    }
    // Distortion: limited vs unlimited render of each instrument's most reduced gesture, octave bands over 2 s. A gain
    // at or below unity only removes energy; whatever a band gains was created by the gain modulation (sidebands of a
    // gain change that takes 1.4 ms, unavoidable on low notes with a look-ahead this short: they land in the lowest
    // octaves). Criteria: A-weighted (how loud it is to the ear), the created energy stays 40 dB below the loudest
    // band; unweighted, 30 dB below.
    {
        const InstrumentLevels* worst = nullptr;
        const InstrumentLevels* mostAdded = nullptr;
        double mostUnweighted = -200;
        for (auto& L : all)
        {
            if (L.distortion.gesture < 0) continue;
            if (worst == nullptr || L.distortion.grDb > worst->distortion.grDb) worst = &L;
            if (mostAdded == nullptr || L.distortion.addedADb > mostAdded->distortion.addedADb) mostAdded = &L;
            mostUnweighted = std::max (mostUnweighted, L.distortion.addedDb);
        }
        if (worst != nullptr)
        {
            for (auto* L : { worst, mostAdded })
            {
                const auto& d = L->distortion;
                std::cout << "    distortion check, " << (L == worst ? "deepest reduction: " : "most energy created: ") << L->id << ", " << gestureNames[d.gesture]
                          << " (" << juce::String (d.grDb, 2) << " dB)\n"
                          << "      residual of the limited render vs the scaled unlimited one: " << juce::String (d.residualDb, 1) << " dB over 3 s, "
                          << juce::String (d.residualLimitedDb, 1) << " dB where the gain is reduced by more than 0.1 dB\n"
                          << "      octave bands, limited vs unlimited, dB (band level re the loudest band): " << d.bands << "\n"
                          << "      largest energy created in a band: " << juce::String (d.addedDb, 1) << " dB re the loudest band, A-weighted "
                          << juce::String (d.addedADb, 1) << " dB\n";
            }
            check (mostAdded->distortion.addedADb <= -40.0 && mostUnweighted <= -30.0,
                   "distortion: limited vs unlimited renders, energy created in any octave band at least 40 dB (A-weighted; 30 dB unweighted) below the loudest band",
                   "most created, A-weighted: " + mostAdded->id + " " + juce::String (mostAdded->distortion.addedADb, 1) + " dB (" + gestureNames[mostAdded->distortion.gesture]
                       + "), unweighted at most " + juce::String (mostUnweighted, 1) + " dB; deepest reduction " + worst->id + ": bands " + juce::String (worst->distortion.bandDropDb, 2) + " .. "
                       + juce::String (worst->distortion.bandRiseDb, 2) + " dB, created " + juce::String (worst->distortion.addedDb, 1) + " dB");
        }
        else check (true, "distortion: the limiter never acted, nothing to compare");
    }
    // Gestures outside the estimate, dry, entering the limiter: how far above the estimate they go.
    {
        float worstIn = 0;
        juce::String worstInId;
        int above = 0;
        for (auto& L : all)
        {
            const float w = std::max (L.glissandoDry, L.cluster12Dry);
            if (w > worstIn) { worstIn = w; worstInId = L.id; }
            above += db (w) > opt.maxLoudPlayingPeakDb;
        }
        check (db (worstIn) <= opt.maxLoudPlayingPeakDb + 2.0f, "gestures outside the estimate (20-key glissando at 30 ms, 12-key cluster), dry: at most 2 dB above the estimate entering the limiter",
               "loudest " + worstInId + " " + juce::String (db (worstIn), 2) + " dBFS; " + juce::String (above) + " of " + juce::String ((int) all.size())
                   + " above " + juce::String (opt.maxLoudPlayingPeakDb, 1) + " dBFS");
    }
    // The estimator against the engine on the same two gestures at 48 kHz (its rate), dry, before the limiter.
    {
        float worstOver = -200, worstGap = 0;
        juce::String worstOverId, worstGapId;
        bool complete = ! all.empty();
        for (auto& L : all)
        {
            complete &= ! L.rates.empty() && L.estChord > -150.0f && L.estCluster > -150.0f;
            if (L.rates.empty()) continue;
            for (auto [rendered, est] : { std::pair { db (L.rates[0].chord), L.estChord }, std::pair { db (L.rates[0].cluster), L.estCluster } })
            {
                if (rendered - est > worstOver) { worstOver = rendered - est; worstOverId = L.id; }
                if (std::abs (rendered - est) > worstGap) { worstGap = std::abs (rendered - est); worstGapId = L.id; }
            }
        }
        check (complete && worstOver <= 0.1f, "estimate vs engine at 48 kHz on the same chord and cluster: the plugin never peaks more than 0.1 dB above the estimate",
               "rendered - estimated at most " + juce::String (worstOver, 2) + " dB (" + worstOverId + "); largest difference either way "
                   + juce::String (worstGap, 2) + " dB (" + worstGapId + ")");
    }
    // Host rate: the estimated chord and cluster (dry, before the limiter) at 44.1, 48 and 96 kHz.
    {
        float worstShift = 0, loudest = -200;
        juce::String worstShiftId, loudestAt;
        bool complete = true;
        for (auto& L : all)
        {
            complete &= L.rates.size() == 3;
            if (L.rates.size() != 3) continue;
            for (auto& r : L.rates)
            {
                const float shift = std::max (std::abs (db (r.chord) - db (L.rates[0].chord)), std::abs (db (r.cluster) - db (L.rates[0].cluster)));
                if (shift > worstShift) { worstShift = shift; worstShiftId = L.id + " at " + juce::String (r.rate / 1000.0, 1) + " kHz"; }
                const float pk = db (std::max (r.chord, r.cluster));
                if (pk > loudest) { loudest = pk; loudestAt = L.id + " at " + juce::String (r.rate / 1000.0, 1) + " kHz"; }
            }
        }
        check (complete && ! all.empty() && worstShift <= 0.15f && loudest <= opt.maxLoudPlayingPeakDb + 0.15f,
               "host rate: the estimated chord and cluster peak the same at 44.1, 48 and 96 kHz, never above the estimate cap (before the limiter)",
               "largest shift from 48 kHz " + juce::String (worstShift, 2) + " dB (" + worstShiftId + "), loudest " + juce::String (loudest, 2) + " dBFS (" + loudestAt + ")");
    }
    {
        int capped = 0;
        float smallest = 1.0e9f;
        juce::String smallestId, list;
        for (auto& L : all)
            if (L.error.isEmpty() && L.headroomCutDb > 0.0f)
            {
                ++capped;
                list << " " << L.id.fromLastOccurrenceOf ("/", false, false) << " " << juce::String (L.headroomCutDb, 1);
                if (L.headroomCutDb < smallest) { smallest = L.headroomCutDb; smallestId = L.id; }
            }
        std::cout << "    capped by the loud-playing estimate: " << capped << " of " << all.size() << " instrument(s):" << list << "\n";
    }
    // Loudness matching: the loader's matched loudness (median attack RMS of the middle notes after the level gain),
    // without the headroom cap (what the loudness match alone would give); the single C4 measured as heard.
    auto spreadOf = [] (std::vector<float> v)
    {
        std::sort (v.begin(), v.end());
        const auto lo = v[v.size() / 10], hi = v[v.size() - 1 - v.size() / 10];
        return std::make_tuple (v.back() - v.front(), hi - lo, v.front(), v.back(), v[v.size() / 2]);
    };
    auto describe = [] (const std::tuple<float, float, float, float, float>& t)
    {
        return juce::String (std::get<0> (t), 1) + " dB (" + juce::String (std::get<2> (t), 1) + " .. " + juce::String (std::get<3> (t), 1)
               + ", median " + juce::String (std::get<4> (t), 1) + ", middle 80 % " + juce::String (std::get<1> (t), 1) + " dB)";
    };
    std::vector<float> matched, uncapped, single;
    for (auto& L : all)
        if (L.error.isEmpty()) { matched.push_back (L.loudnessDb); uncapped.push_back (L.loudnessDb + L.headroomCutDb); single.push_back (L.singleRmsDb); }
    if (! matched.empty())
    {
        const auto m = spreadOf (matched), u = spreadOf (uncapped), sn = spreadOf (single);
        std::cout << "    matched loudness without the headroom cap: " << describe (u) << "\n"
                  << "    matched loudness with it:                  " << describe (m) << "\n"
                  << "    single C4 attack RMS, effects on (render):  " << describe (sn) << "\n";
        check (std::abs (std::get<4> (m) - opt.targetAttackRmsDb) <= 0.5f, "loudness: median matched loudness at the target ("
               + juce::String (opt.targetAttackRmsDb, 1) + " dB RMS)", describe (m));
        check (std::get<0> (m) <= kMaxLoudnessSpreadDb, "loudness matching: matched loudness of every instrument within "
               + juce::String (kMaxLoudnessSpreadDb, 1) + " dB", describe (m));
        int atTargetOrCap = 0;
        for (auto& L : all)
            atTargetOrCap += L.error.isEmpty() && (L.headroomCutDb <= 0.0f || std::abs (L.estimatedPeakDb - opt.maxLoudPlayingPeakDb) < 0.05f);
        check (atTargetOrCap == (int) matched.size(), "every capped instrument is exactly at the headroom cap (as loud as it can be under it)",
               juce::String (atTargetOrCap) + " of " + juce::String ((int) matched.size()));
    }
    testRealLibraryStreamedEstimate (ids);
    paths::setLibraryRootOverride ({});
}
}


void runLevelTests (const juce::File& libraryRoot, bool quick)
{
    testEstimatorSynthetic();
    testEstimatorStreamed();
    testOutputLimiter();
    if (libraryRoot.isDirectory()) testRealLibrary (libraryRoot, quick);
}
