// Swell Keys - phase 5 tests, package C: Reverse Reverb (C1-C11). Documentation/PHASE5_DESIGN.md §8.
// Owned by package C. Test helpers are copied into the anonymous namespace of this file (no shared test code).
// Synthetic material only, except the last section (the real library, read only, when it is given).
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "Engine/Effects/EffectsChain.h"
#include "Engine/Effects/ReverseReverbEngine.h"
#include "Engine/ReverseEngine/ReverseTypes.h"
#include "Utilities/AppPaths.h"
#include "TestCommon.h"
#include <algorithm>
#include <complex>
#include <cstring>
#include <numeric>
#include <thread>

using namespace swellkeys;
using namespace swellkeys::fx;

namespace
{
struct Stereo
{
    std::vector<float> l, r;
    explicit Stereo (size_t n = 0) : l (n, 0.0f), r (n, 0.0f) {}
    size_t size() const { return l.size(); }
};

Stereo impulse (double sr, double seconds, float amp = 1.0f)
{
    Stereo s ((size_t) (sr * seconds));
    s.l[0] = s.r[0] = amp;
    return s;
}

Stereo noise (double sr, double seconds, float amp, int seed = 1)
{
    juce::Random rnd (seed);
    Stereo s ((size_t) (sr * seconds));
    for (size_t i = 0; i < s.size(); ++i) { s.l[i] = amp * (rnd.nextFloat() * 2.0f - 1.0f); s.r[i] = amp * (rnd.nextFloat() * 2.0f - 1.0f); }
    return s;
}

Stereo sine (double sr, double seconds, double hz, float amp)
{
    Stereo s ((size_t) (sr * seconds));
    for (size_t i = 0; i < s.size(); ++i) s.l[i] = s.r[i] = amp * (float) std::sin (juce::MathConstants<double>::twoPi * hz * (double) i / sr);
    return s;
}

bool allFinite (const Stereo& s)
{
    for (size_t i = 0; i < s.size(); ++i) if (! std::isfinite (s.l[i]) || ! std::isfinite (s.r[i])) return false;
    return true;
}

float peak (const std::vector<float>& v, size_t from = 0, size_t to = SIZE_MAX)
{
    float p = 0.0f;
    to = std::min (to, v.size());
    for (size_t i = from; i < to; ++i) p = std::max (p, std::abs (v[i]));
    return p;
}

float peak (const Stereo& s, size_t from = 0, size_t to = SIZE_MAX) { return std::max (peak (s.l, from, to), peak (s.r, from, to)); }

double rms (const std::vector<float>& v, size_t from, size_t to)
{
    double e = 0.0;
    to = std::min (to, v.size());
    for (size_t i = from; i < to; ++i) e += (double) v[i] * (double) v[i];
    return to > from ? std::sqrt (e / (double) (to - from)) : 0.0;
}

double db (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-30)); }

float maxStep (const std::vector<float>& v, size_t from = 1, size_t to = SIZE_MAX)
{
    float m = 0.0f;
    to = std::min (to, v.size());
    for (size_t i = std::max<size_t> (1, from); i < to; ++i) m = std::max (m, std::abs (v[i] - v[i - 1]));
    return m;
}

size_t lastAbove (const Stereo& s, float threshold)
{
    for (size_t i = s.size(); i-- > 0;) if (std::abs (s.l[i]) > threshold || std::abs (s.r[i]) > threshold) return i;
    return 0;
}

size_t firstAbove (const std::vector<float>& v, float threshold)
{
    for (size_t i = 0; i < v.size(); ++i) if (std::abs (v[i]) > threshold) return i;
    return v.size();
}

// The engine as EffectsChain::runStage drives it: settings once per host block, then 32-sample sub-blocks.
Stereo wetOf (ReverseReverbEngine& e, const Stereo& in, const ReverseReverbSettings& s, int hostBlock = 512)
{
    Stereo out (in.size());
    for (size_t pos = 0; pos < in.size(); pos += (size_t) hostBlock)
    {
        e.setSettings (s);
        const size_t end = std::min (in.size(), pos + (size_t) hostBlock);
        for (size_t p = pos; p < end; p += (size_t) EffectsChain::kSubBlock)
        {
            const int n = (int) std::min<size_t> ((size_t) EffectsChain::kSubBlock, end - p);
            e.process (in.l.data() + p, in.r.data() + p, out.l.data() + p, out.r.data() + p, n);
        }
    }
    return out;
}

void prepareWith (ReverseReverbEngine& e, double sr, const ReverseReverbSettings& s)
{
    e.setSettings (s);   // before prepare: only recorded; prepare builds this IR synchronously
    e.prepare (sr, EffectsChain::kSubBlock);
}

// Runs silence through the chain until the requested reverse reverb IR runs alone (the chain is prepared with the
// engine's previous settings: a swap follows the first setSettings).
bool settle (EffectsChain& chain, const FxSettings& fx)
{
    Stereo quiet (512);
    const double start = juce::Time::getMillisecondCounterHiRes();
    while (juce::Time::getMillisecondCounterHiRes() - start < 2000.0)
    {
        std::fill (quiet.l.begin(), quiet.l.end(), 0.0f);
        std::fill (quiet.r.begin(), quiet.r.end(), 0.0f);
        chain.process (quiet.l.data(), quiet.r.data(), 512, fx);
        if (chain.reverseReverbEngine().isImpulseReady()) return true;
        std::this_thread::sleep_for (std::chrono::milliseconds (2));
    }
    return false;
}

// Spectrum (power, averaged over Hann frames of 4096) and its centroid: a small radix-2 FFT of our own.
void fftInPlace (std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double ang = -juce::MathConstants<double>::twoPi / (double) len;
        const std::complex<double> wl (std::cos (ang), std::sin (ang));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w (1.0, 0.0);
            for (size_t k = 0; k < len / 2; ++k)
            {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

double centroidHz (const std::vector<float>& x, size_t from, size_t to, double sr)
{
    constexpr size_t N = 4096;
    std::vector<double> power (N / 2 + 1, 0.0);
    to = std::min (to, x.size());
    for (size_t start = from; start + N <= to; start += N / 2)
    {
        std::vector<std::complex<double>> a (N);
        for (size_t i = 0; i < N; ++i)
            a[i] = x[start + i] * (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * (double) i / (double) N));
        fftInPlace (a);
        for (size_t k = 0; k <= N / 2; ++k) power[k] += std::norm (a[k]);
    }
    double num = 0.0, den = 0.0;
    for (size_t k = 1; k <= N / 2; ++k) { num += power[k] * (double) k * sr / (double) N; den += power[k]; }
    return den > 0.0 ? num / den : 0.0;
}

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

// Processor helpers (copied: no shared test code between packages).
class FixedPlayHead : public juce::AudioPlayHead
{
public:
    juce::Optional<double> bpm;
    bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        if (bpm.hasValue()) info.setBpm (*bpm);
        info.setIsPlaying (playing);
        return info;
    }
};

void setParam (SwellKeysProcessor& p, const char* id, float realValue)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (realValue));
}

Stereo renderProc (SwellKeysProcessor& p, std::vector<std::pair<int, juce::MidiMessage>> events, int total, int block)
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

// A 1 ms Hann-windowed 2 kHz burst followed by silence: the swell's timing is unambiguous.
bool writeClick (const juce::File& f, double seconds)
{
    f.getParentDirectory().createDirectory();
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
    if (out == nullptr) return false;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (24));
    if (writer == nullptr) return false;
    const int n = (int) (seconds * 48000.0), burst = 48;
    juce::AudioBuffer<float> b (2, n);
    b.clear();
    for (int i = 0; i < burst; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * (i + 0.5) / burst);
        const auto v = 0.8f * (float) (w * std::sin (juce::MathConstants<double>::twoPi * 2000.0 * i / 48000.0));
        b.setSample (0, i, v); b.setSample (1, i, v);
    }
    return writer->writeFromAudioSampleBuffer (b, 0, n);
}

struct CpuStats { double medianUs = 0, meanUs = 0, maxUs = 0, worstSubBlockUs = 0; };

// Engine cost per 512 samples (16 sub-blocks of 32, as the chain runs it), on noise.
CpuStats measureCpu (double sr, float lengthSeconds, int blocks)
{
    ReverseReverbEngine e;
    ReverseReverbSettings s;
    s.lengthSeconds = lengthSeconds;
    prepareWith (e, sr, s);
    const auto in = noise (sr, 0.5, 0.3f, 11);
    Stereo out (512);
    std::vector<double> times;
    double worstSub = 0.0;
    size_t src = 0;
    for (int b = 0; b < blocks + 20; ++b)
    {
        e.setSettings (s);
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        for (int p = 0; p < 512; p += 32)
        {
            if (src + 32 > in.size()) src = 0;
            const double s0 = juce::Time::getMillisecondCounterHiRes();
            e.process (in.l.data() + src, in.r.data() + src, out.l.data() + p, out.r.data() + p, 32);
            if (b >= 20) worstSub = std::max (worstSub, juce::Time::getMillisecondCounterHiRes() - s0);
            src += 32;
        }
        if (b >= 20) times.push_back ((juce::Time::getMillisecondCounterHiRes() - t0) * 1000.0);
    }
    CpuStats c;
    auto sorted = times;
    std::sort (sorted.begin(), sorted.end());
    c.medianUs = sorted[sorted.size() / 2];
    c.meanUs = std::accumulate (times.begin(), times.end(), 0.0) / (double) times.size();
    c.maxUs = sorted.back();
    c.worstSubBlockUs = worstSub * 1000.0;
    return c;
}

juce::String cpuText (const CpuStats& c, double sr)
{
    const double blockUs = 512.0 / sr * 1.0e6;
    return "median " + juce::String (c.medianUs, 1) + " us, mean " + juce::String (c.meanUs, 1) + " us ("
         + juce::String (100.0 * c.meanUs / blockUs, 2) + " % of the block), max " + juce::String (c.maxUs, 1)
         + " us per 512 samples; worst 32-sample sub-block " + juce::String (c.worstSubBlockUs, 1) + " us";
}

//==============================================================================
// C1: the envelope the UI draws is the one the IR uses.
void testEnvelope()
{
    section ("Reverse Reverb C1: envelope");
    bool ok = true;
    juce::String detail;
    for (float fade : { 0.0f, 0.2f, 0.5f, 1.0f })
        for (float length : { 0.2f, 2.0f, 8.0f })
        {
            ReverseReverbSettings s;
            s.lengthSeconds = length;
            s.predelayMs = 120.0f;
            s.fade = fade;
            const double pre = 0.12, T = length;
            const double fadeLen = 0.002 + fade * (0.3 * T - 0.002);
            const double fadeStart = pre + T - fadeLen;
            const double step = 1.0e-4;
            bool zeroBefore = true, monotonic = true, zeroAfter = true;
            float prev = 0.0f, best = 0.0f;
            double bestAt = 0.0;
            for (double t = 0.0; t < pre + T + 0.2; t += step)
            {
                const float g = ReverseReverbEngine::envelopeAt (s, (float) t);
                if (t < pre - step && g != 0.0f) zeroBefore = false;
                if (t > pre + step && t < fadeStart - step && g < prev) monotonic = false;
                if (t >= pre + T + step && g != 0.0f) zeroAfter = false;
                if (g > best) { best = g; bestAt = t; }
                prev = g;
            }
            const float atOnset = ReverseReverbEngine::envelopeAt (s, (float) (pre + 1.0e-6));
            const bool startsAt60 = std::abs (db (atOnset) + 60.0) < 0.1;
            const bool peaksAtFade = std::abs (bestAt - fadeStart) <= 2.0 * step && std::abs (best - 1.0f) < 1.0e-3f;
            if (! (zeroBefore && monotonic && zeroAfter && startsAt60 && peaksAtFade))
            {
                ok = false;
                detail << "fade " << fade << " length " << length << ": before " << (int) zeroBefore << " mono " << (int) monotonic
                       << " after " << (int) zeroAfter << " -60 " << (int) startsAt60 << " peak at " << bestAt << " (fade start " << fadeStart << ") ";
            }
        }
    check (ok, "envelopeAt: 0 before the pre-delay, -60 dB at it, rising monotonically to 0 dB at the fade start (T - fade), 0 after pre-delay + T",
           ok ? juce::String ("4 fades x 3 lengths, 0.1 ms grid") : detail);
    ReverseReverbSettings s;
    check (std::abs (ReverseReverbEngine::tailSeconds (s) - 2.1) < 1e-6
               && std::abs (ReverseReverbEngine::tailSeconds ({ 20.0f, 900.0f, 0.5f, 0.5f }) - (8.0 + 0.5 + 0.1)) < 1e-6,
           "tailSeconds = pre-delay + T + 0.1 s (clamped to 8 s and 500 ms)");
}

//==============================================================================
// C2, C3, C4: the impulse response through the real convolution.
void testImpulse (bool quick)
{
    juce::ignoreUnused (quick);
    const double sr = 48000.0;
    section ("Reverse Reverb C2: the swell (impulse in, Mix 100 %)");
    {
        ReverseReverbEngine e;
        ReverseReverbSettings s;   // 2 s, no pre-delay, tone 60 %, fade 20 %
        prepareWith (e, sr, s);
        const auto wet = wetOf (e, impulse (sr, 2.6), s);
        const size_t T = (size_t) (2.0 * sr), w = T / 10;
        std::vector<double> win;
        for (size_t k = 0; k < 10; ++k) win.push_back (db (std::sqrt (0.5 * (rms (wet.l, k * w, (k + 1) * w) * rms (wet.l, k * w, (k + 1) * w)
                                                                          + rms (wet.r, k * w, (k + 1) * w) * rms (wet.r, k * w, (k + 1) * w)))));
        double worstDrop = 0.0;
        juce::String curve;
        for (size_t k = 0; k < 10; ++k)
        {
            if (k > 0) worstDrop = std::max (worstDrop, win[k - 1] - win[k]);
            curve << juce::String (win[k], 1) << (k < 9 ? " " : "");
        }
        check (worstDrop <= 1.0, "RMS over 10 windows across T never drops by more than 1 dB", "dB: " + curve + ", worst drop " + juce::String (worstDrop, 2) + " dB");
        const double rise = db (rms (wet.l, (size_t) (0.8 * (double) T), T)) - db (rms (wet.l, 0, T / 10));
        check (rise >= 30.0, "last 20 % at least 30 dB above the first 10 %", juce::String (rise, 1) + " dB");
    }
    {
        ReverseReverbEngine e;
        ReverseReverbSettings s;
        s.fade = 0.0f;
        prepareWith (e, sr, s);
        const auto wet = wetOf (e, impulse (sr, 3.0), s);
        const auto after = peak (wet, (size_t) ((2.0 + 0.02) * sr));
        check (db (after) < -90.0, "Fade 0 %: below -90 dBFS from pre-delay + T + 20 ms on", juce::String (db (after), 1) + " dBFS");
    }
    {
        ReverseReverbEngine e;
        ReverseReverbSettings s;
        s.fade = 1.0f;
        prepareWith (e, sr, s);
        const auto wet = wetOf (e, impulse (sr, 2.6), s);
        const size_t w = (size_t) (0.005 * sr);
        std::vector<double> win;
        for (size_t k = 0; (k + 1) * w <= wet.size(); ++k) win.push_back (rms (wet.l, k * w, (k + 1) * w));
        const auto top = (size_t) std::distance (win.begin(), std::max_element (win.begin(), win.end()));
        size_t end = top;
        while (end < win.size() && db (win[end]) > db (win[top]) - 40.0) ++end;
        const double decay = (double) (end - top) * 0.005;
        check (decay >= 0.25 * 2.0, "Fade 100 %: the decay (peak to -40 dB) lasts at least 25 % of T",
               juce::String (decay * 1000.0, 0) + " ms for T = 2000 ms (fade 30 % = 600 ms)");
    }

    section ("Reverse Reverb C3: zero latency, onset at the pre-delay");
    {
        ReverseReverbEngine e;
        ReverseReverbSettings s;
        s.lengthSeconds = 1.0f;
        s.predelayMs = 100.0f;
        prepareWith (e, sr, s);
        check (e.latencySamples() == 0, "juce::dsp::Convolution latency == 0 (NonUniform head 1024, 32-sample sub-blocks)",
               juce::String (e.latencySamples()) + " samples");
        const auto wet = wetOf (e, impulse (sr, 1.3), s);
        const auto ir = ReverseReverbEngine::buildImpulse (s, sr);
        const int pre = (int) std::lround (0.1 * sr);
        const float irPeak = juce::jmax (ir.getMagnitude (0, 0, ir.getNumSamples()), ir.getMagnitude (1, 0, ir.getNumSamples()));
        const float before = peak (wet, 0, (size_t) pre);
        const auto onsetL = firstAbove (wet.l, 0.5f * std::abs (ir.getSample (0, pre)));
        const auto onsetR = firstAbove (wet.r, 0.5f * std::abs (ir.getSample (1, pre)));
        check (before <= 1.0e-6f * irPeak && std::abs ((int) onsetL - pre) <= 1 && std::abs ((int) onsetR - pre) <= 1,
               "no wet energy before the pre-delay; onset at the pre-delay +-1 sample",
               "before: " + juce::String (db (before / irPeak), 1) + " dB re IR peak; onset L " + juce::String ((int) onsetL) + ", R "
                   + juce::String ((int) onsetR) + " (pre-delay " + juce::String (pre) + ")");
        double worst = 0.0;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < ir.getNumSamples(); ++i)
                worst = std::max (worst, (double) std::abs ((c == 0 ? wet.l : wet.r)[(size_t) i] - ir.getSample (c, i)));
        check (worst <= 1.0e-4 * irPeak, "the convolution plays exactly the generated IR (impulse in = IR out)",
               "max error " + juce::String (db (worst / irPeak), 1) + " dB re IR peak");
    }

    section ("Reverse Reverb C4: stereo decorrelation");
    {
        ReverseReverbEngine e;
        ReverseReverbSettings s;
        prepareWith (e, sr, s);
        const auto wet = wetOf (e, impulse (sr, 2.2), s);   // mono impulse (L = R)
        double lr = 0.0, ll = 0.0, rr = 0.0;
        for (size_t i = 0; i < wet.size(); ++i) { lr += (double) wet.l[i] * wet.r[i]; ll += (double) wet.l[i] * wet.l[i]; rr += (double) wet.r[i] * wet.r[i]; }
        const double rho = lr / std::sqrt (ll * rr);
        check (std::abs (rho) < 0.3, "mono impulse: L/R wet correlation |rho| < 0.3", "rho = " + juce::String (rho, 4));
    }
}

//==============================================================================
// C5: Tone, and the swell brightening as it rises.
void testTone()
{
    section ("Reverse Reverb C5: tone");
    const double sr = 48000.0;
    auto centroidOf = [&] (float tone, double fromFrac, double toFrac)
    {
        ReverseReverbEngine e;
        ReverseReverbSettings s;
        s.tone = tone;
        s.fade = 0.0f;
        prepareWith (e, sr, s);
        const auto wet = wetOf (e, impulse (sr, 2.1), s);
        return centroidHz (wet.l, (size_t) (fromFrac * 2.0 * sr), (size_t) (toFrac * 2.0 * sr), sr);
    };
    const double dark = centroidOf (0.0f, 0.0, 1.0), bright = centroidOf (1.0f, 0.0, 1.0);
    check (bright / dark > 2.0, "Tone 0 % vs 100 %: spectral centroids more than one octave apart",
           juce::String (dark, 0) + " Hz vs " + juce::String (bright, 0) + " Hz (x" + juce::String (bright / dark, 2) + ")");
    const double first = centroidOf (0.6f, 0.0, 0.2), last = centroidOf (0.6f, 0.8, 1.0);
    check (last > first, "the swell brightens: centroid of the last 20 % above the first 20 %",
           juce::String (first, 0) + " Hz -> " + juce::String (last, 0) + " Hz");
}

//==============================================================================
// C6: level for white noise at Mix 100 %.
void testNoiseLevel()
{
    section ("Reverse Reverb C6: level (white noise, Mix 100 %)");
    const double sr = 48000.0;
    const auto in = noise (sr, 6.0, 0.5f, 5);
    {
        ReverseReverbEngine e;
        ReverseReverbSettings s;
        prepareWith (e, sr, s);
        const auto wet = wetOf (e, in, s);
        const size_t from = (size_t) (2.2 * sr);
        const double l = db (rms (wet.l, from, wet.size()) / rms (in.l, from, in.size()));
        const double r = db (rms (wet.r, from, wet.size()) / rms (in.r, from, in.size()));
        check (l > -9.0 && l < -3.0 && r > -9.0 && r < -3.0, "engine: wet RMS within -9..-3 dB of the input",
               "L " + juce::String (l, 2) + " dB, R " + juce::String (r, 2) + " dB");
    }
    {
        EffectsChain chain;
        chain.prepare (sr);
        FxSettings fx;   // Delay and Reverb off in the bare settings: only the Reverse Reverb
        fx.reverseReverbOn = true;
        fx.reverseReverbMix = 1.0f;
        Stereo out = in;
        for (size_t pos = 0; pos < out.size(); pos += 512)
            chain.process (out.l.data() + pos, out.r.data() + pos, (int) std::min<size_t> (512, out.size() - pos), fx);
        const size_t from = (size_t) (2.2 * sr);
        const double l = db (rms (out.l, from, out.size()) / rms (in.l, from, in.size()));
        check (l > -9.0 && l < -3.0, "through the chain at Mix 100 % (dry 0): wet RMS within -9..-3 dB of the dry", juce::String (l, 2) + " dB");
    }
}

//==============================================================================
// C7: IR swaps while sound plays: no NaN, no click, done within 500 ms of wall time; worst sub-block time.
void testSwap (bool quick)
{
    section ("Reverse Reverb C7: Length changed while sound plays");
    const double sr = 48000.0;
    ReverseReverbEngine e;
    ReverseReverbSettings s;   // 2 s
    prepareWith (e, sr, s);
    const auto tone = sine (sr, 1.0, 440.0, 0.5f);   // looped: an exact number of cycles in 1 s
    std::vector<float> outL;
    outL.reserve ((size_t) (sr * 40));
    bool finite = true;
    size_t src = 0;
    double worstSubMs = 0.0;
    auto block = [&] (const ReverseReverbSettings& st)
    {
        float l[512], r[512];
        e.setSettings (st);
        for (int p = 0; p < 512; p += 32)
        {
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            e.process (tone.l.data() + src, tone.r.data() + src, l + p, r + p, 32);
            worstSubMs = std::max (worstSubMs, juce::Time::getMillisecondCounterHiRes() - t0);
            src = (src + 32) % tone.size();
        }
        for (int i = 0; i < 512; ++i) { finite = finite && std::isfinite (l[i]) && std::isfinite (r[i]); outL.push_back (l[i]); }
    };
    for (int b = 0; b < (int) (2.6 * sr / 512); ++b) block (s);
    const auto steadyStep = maxStep (outL, outL.size() - (size_t) (0.5 * sr));
    worstSubMs = 0.0;

    // One change: 2 s -> 3 s.
    auto changed = s;
    changed.lengthSeconds = 3.0f;
    const auto expected = (int) std::lround (3.0 * sr);
    const size_t changeAt = outL.size();
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    double swapMs = -1.0;
    size_t readyAt = 0;
    while (juce::Time::getMillisecondCounterHiRes() - t0 < 3000.0)
    {
        block (changed);
        if (e.isImpulseReady() && std::abs (e.currentImpulseSamples() - expected) <= 1) { swapMs = juce::Time::getMillisecondCounterHiRes() - t0; readyAt = outL.size(); break; }
        std::this_thread::sleep_for (std::chrono::milliseconds (1));   // ~real-time pacing of a 512 block at 48 kHz is 10.7 ms
    }
    for (int b = 0; b < (int) (0.2 * sr / 512); ++b) block (changed);   // JUCE's 50 ms crossfade, then some
    const auto swapStep = maxStep (outL, changeAt, readyAt + (size_t) (0.2 * sr));
    check (swapMs >= 0.0 && swapMs < 500.0, "the swap to the new IR completes within 500 ms of wall time",
           juce::String (swapMs, 1) + " ms (worker poll 25 ms + build + JUCE engine build + install)");
    check (finite && swapStep <= 1.25f * steadyStep && swapStep < 0.05f, "no NaN, no click across the swap (440 Hz sine at 0.5)",
           "largest step " + juce::String (swapStep, 4) + " vs " + juce::String (steadyStep, 4) + " steady");

    // Automation: a Length sweep with a change every block for 1.5 s of wall time (rebuilds every 120 ms).
    const size_t sweepAt = outL.size();
    const int before = e.impulseBuildCount();
    const double s0 = juce::Time::getMillisecondCounterHiRes();
    int k = 0;
    while (juce::Time::getMillisecondCounterHiRes() - s0 < (quick ? 800.0 : 1500.0))
    {
        auto st = s;
        st.lengthSeconds = 1.0f + 2.0f * (float) (0.5 + 0.5 * std::sin (0.05 * k++));
        st.tone = 0.3f + 0.4f * (float) (k % 7) / 7.0f;
        block (st);
        std::this_thread::sleep_for (std::chrono::milliseconds (3));
    }
    const int builds = e.impulseBuildCount() - before;
    const auto sweepStep = maxStep (outL, sweepAt);
    // Each IR has its own gain at 440 Hz (and a dark Tone lifts the low end), so the sine's level legitimately moves
    // from IR to IR. A click is a discontinuity: for a 440 Hz signal of peak A, |second difference| <= w^2 A, while
    // a step of size d gives about d. Bound: 1.5 w^2 A (detects steps from about 0.004).
    float secondDiff = 0.0f;
    for (size_t i = sweepAt + 2; i < outL.size(); ++i) secondDiff = std::max (secondDiff, std::abs (outL[i] - 2.0f * outL[i - 1] + outL[i - 2]));
    const float w = (float) (juce::MathConstants<double>::twoPi * 440.0 / sr), sweepPeak = peak (outL, sweepAt);
    check (finite && secondDiff <= 1.5f * w * w * sweepPeak, "Length / Tone automation (a change every block): no NaN, no click",
           juce::String (builds) + " IR rebuilds (debounced to >= 120 ms apart); max |2nd difference| " + juce::String (secondDiff, 5)
               + " vs w^2 x peak " + juce::String (w * w * sweepPeak, 5) + " (peak " + juce::String (sweepPeak, 3) + ", largest step " + juce::String (sweepStep, 4) + ")");
    check (worstSubMs < 1.0, "worst process() time of a 32-sample sub-block during swaps below 1 ms",
           juce::String (worstSubMs * 1000.0, 1) + " us (JUCE head + spread tail, partition boundaries included)");

    // A new IR applies to the whole history (the tail keeps its input spectra): the swell of sound already ringing
    // does not restart. White noise in, Length 2 s -> 3 s: the wet level stays put (both IRs give -6 dB on noise).
    {
        ReverseReverbEngine f;
        ReverseReverbSettings st;
        prepareWith (f, sr, st);
        const auto nz = noise (sr, 3.0, 0.5f, 31);
        std::vector<float> wl;
        size_t at = 0;
        auto run = [&] (const ReverseReverbSettings& x)
        {
            float l[512], r[512];
            f.setSettings (x);
            for (int p = 0; p < 512; p += 32) { f.process (nz.l.data() + at, nz.r.data() + at, l + p, r + p, 32); at = (at + 32) % (nz.size() - 32); }
            wl.insert (wl.end(), l, l + 512);
        };
        for (int b = 0; b < (int) (3.0 * sr / 512); ++b) run (st);
        const double levelBefore = rms (wl, wl.size() - (size_t) (0.8 * sr), wl.size());
        const size_t changeSample = wl.size();
        auto longer = st;
        longer.lengthSeconds = 3.0f;
        const double startMs = juce::Time::getMillisecondCounterHiRes();
        while (! (f.isImpulseReady() && f.currentImpulseSamples() == (int) (3.0 * sr)) && juce::Time::getMillisecondCounterHiRes() - startMs < 2000.0)
        {
            run (longer);
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        }
        for (int b = 0; b < (int) (1.0 * sr / 512); ++b) run (longer);
        double lowest = 1.0e9, highest = -1.0e9;
        const size_t win = (size_t) (0.1 * sr);
        for (size_t k0 = changeSample; k0 + win <= wl.size(); k0 += win)
        {
            const double d = db (rms (wl, k0, k0 + win)) - db (levelBefore);
            lowest = std::min (lowest, d);
            highest = std::max (highest, d);
        }
        check (lowest > -1.5 && highest < 1.5, "Length changed while noise rings: no dip, the swell carries on (100 ms windows within +-1.5 dB)",
               "from " + juce::String (lowest, 2) + " to " + juce::String (highest, 2) + " dB around the level before");
    }

    section ("Reverse Reverb C7b: tolerances, and IRs picked up while idle");
    {
        ReverseReverbEngine f;
        ReverseReverbSettings base;
        prepareWith (f, sr, base);
        const auto silent = Stereo (512);
        auto feed = [&] (const ReverseReverbSettings& st, int ms)
        {
            const double start = juce::Time::getMillisecondCounterHiRes();
            while (juce::Time::getMillisecondCounterHiRes() - start < ms) { wetOf (f, silent, st); std::this_thread::sleep_for (std::chrono::milliseconds (5)); }
        };
        const int b0 = f.impulseBuildCount();
        auto tiny = base;
        tiny.lengthSeconds *= 1.005f;   // 0.5 %: under the 1 % tolerance
        tiny.tone += 0.003f;            // under 0.5 %
        feed (tiny, 300);
        const int b1 = f.impulseBuildCount();
        auto real = base;
        real.lengthSeconds *= 1.03f;
        feed (real, 400);
        // Wall-clock based: on a loaded machine the worker and JUCE's loader thread can need longer. Keep feeding
        // (still the same settings: no further build may happen) until the IR runs alone, up to 3 s more.
        for (int extra = 0; extra < 30 && ! f.isImpulseReady(); ++extra) feed (real, 100);
        const int b2 = f.impulseBuildCount();
        check (b1 == b0 && b2 == b0 + 1 && f.isImpulseReady() && f.currentImpulseSamples() == (int) std::lround (real.lengthSeconds * sr),
               "changes under the tolerances (length 1 %, tone 0.5 %) build nothing; a 3 % change builds once",
               juce::String (b1 - b0) + " then " + juce::String (b2 - b1) + " build(s)");
        // Only silence was processed: the stage would be idle; the new IR is installed anyway (before the next note).
        auto toneOnly = real;
        toneOnly.tone = 0.1f;
        feed (toneOnly, 400);
        check (f.isImpulseReady() && f.impulseBuildCount() == b2 + 1, "a Tone-only change is detected as installed (each new IR differs in length by a zero sample)");
        // Idle: setSettings only (no process at all, as runStage skips an idle stage): the swap still completes.
        auto idle = toneOnly;
        idle.lengthSeconds = 1.0f;
        const double start = juce::Time::getMillisecondCounterHiRes();
        while (juce::Time::getMillisecondCounterHiRes() - start < 600.0 && ! (f.isImpulseReady() && f.currentImpulseSamples() == (int) sr))
        {
            f.setSettings (idle);
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        check (f.isImpulseReady() && f.currentImpulseSamples() == (int) sr, "idle stage (no process calls): a new IR is installed through setSettings alone",
               juce::String (juce::Time::getMillisecondCounterHiRes() - start, 0) + " ms");
        // ... and the next note then plays entirely through it.
        const auto wet = wetOf (f, impulse (sr, 1.2), idle);
        const auto ir = ReverseReverbEngine::buildImpulse (idle, sr);
        double worst = 0.0;
        for (int i = 0; i < ir.getNumSamples() && i < (int) wet.size(); ++i) worst = std::max (worst, (double) std::abs (wet.l[(size_t) i] - ir.getSample (0, i)));
        check (worst < 1.0e-4 * ir.getMagnitude (0, 0, ir.getNumSamples()), "the next note after an idle swap plays through the new IR only",
               "max error " + juce::String (db (worst / ir.getMagnitude (0, 0, ir.getNumSamples())), 1) + " dB re IR peak");
    }
}

//==============================================================================
// C8: through the chain: asleep and bit-exact after off + hold; on/off without click; wake after sleep.
void testChain()
{
    section ("Reverse Reverb C8: in the chain (sleep, bit-exact, on/off)");
    const double sr = 48000.0;
    EffectsChain chain;
    chain.prepare (sr);
    FxSettings fx;
    fx.reverseReverbOn = true;
    fx.reverseReverbMix = 0.5f;
    fx.reverseReverb.lengthSeconds = 1.0f;
    fx.reverseReverb.predelayMs = 50.0f;
    check (settle (chain, fx), "the requested IR is in place");
    auto in = noise (sr, 1.0, 0.3f, 9);
    for (size_t pos = 0; pos < in.size(); pos += 512) chain.process (in.l.data() + pos, in.r.data() + pos, (int) std::min<size_t> (512, in.size() - pos), fx);
    check (chain.isReverseReverbRunning(), "on: the stage runs");
    fx.reverseReverbOn = false;
    Stereo quiet (512);
    int samples = 0;
    while (chain.isReverseReverbRunning() && samples < (int) (10 * sr))
    {
        std::fill (quiet.l.begin(), quiet.l.end(), 0.0f); std::fill (quiet.r.begin(), quiet.r.end(), 0.0f);
        chain.process (quiet.l.data(), quiet.r.data(), 512, fx);
        samples += 512;
    }
    // Tail: pre-delay + T of swell after the input stops, then the hold (pre-delay + T + 0.25 s) of silence.
    const double limit = 2.0 * (0.05 + 1.0) + 0.25 + 0.1;
    check (! chain.isReverseReverbRunning() && samples / sr <= limit, "off: asleep after the swell rang out plus the hold",
           juce::String (samples / sr, 3) + " s (limit " + juce::String (limit, 2) + " s)");
    auto rnd = noise (sr, 2.0, 0.7f, 21);
    auto copy = rnd;
    for (size_t pos = 0; pos < rnd.size(); pos += 77) chain.process (rnd.l.data() + pos, rnd.r.data() + pos, (int) std::min<size_t> (77, rnd.size() - pos), fx);
    check (std::memcmp (rnd.l.data(), copy.l.data(), rnd.size() * sizeof (float)) == 0 && std::memcmp (rnd.r.data(), copy.r.data(), rnd.size() * sizeof (float)) == 0,
           "asleep: the buffer is bit-exact (memcmp, 2 s of noise, blocks of 77)");

    // Wake after sleep (the costly clear skipped: the history is provably silent): the next sound plays through the
    // IR alone, nothing stale. Mix 50 %: dry 1, wet 1, so out - in = wet = IR * input.
    fx.reverseReverbOn = true;
    {
        Stereo prime ((size_t) (0.04 * sr));   // the stage fades its input in over 20 ms when it wakes
        for (size_t pos = 0; pos < prime.size(); pos += 64) chain.process (prime.l.data() + pos, prime.r.data() + pos, 64, fx);
        const auto in1 = impulse (sr, 1.3, 0.5f);
        auto a = in1;
        for (size_t pos = 0; pos < a.size(); pos += 512) chain.process (a.l.data() + pos, a.r.data() + pos, (int) std::min<size_t> (512, a.size() - pos), fx);
        const auto ir = ReverseReverbEngine::buildImpulse (fx.reverseReverb, sr);
        double worst = 0.0;
        for (int i = 0; i < ir.getNumSamples(); ++i)
            worst = std::max (worst, (double) std::abs ((a.l[(size_t) i] - in1.l[(size_t) i]) - 0.5f * ir.getSample (0, i)));
        const double irPeak = 0.5 * ir.getMagnitude (0, 0, ir.getNumSamples());
        check (worst < 1.0e-4 * irPeak, "woken after a sleep: the next sound plays through the IR alone (nothing stale)",
               "max error " + juce::String (db (worst / irPeak), 1) + " dB re wet peak");
    }

    // On / off toggles on a sine: no click.
    {
        EffectsChain c;
        c.prepare (sr);
        FxSettings t;
        t.reverseReverbMix = 0.5f;
        t.reverseReverb.lengthSeconds = 0.5f;
        t.reverseReverbOn = true;
        settle (c, t);
        for (int i = 0; i < 400 && c.isReverseReverbRunning(); ++i) { t.reverseReverbOn = false; Stereo q (512); c.process (q.l.data(), q.r.data(), 512, t); }
        auto s = sine (sr, 6.0, 440.0, 0.5f);
        for (size_t pos = 0; pos < s.size(); pos += 512)
        {
            const double sec = (double) pos / sr;
            t.reverseReverbOn = (sec >= 0.5 && sec < 2.0) || (sec >= 2.03 && sec < 4.0);   // incl. a 30 ms off/on flick
            c.process (s.l.data() + pos, s.r.data() + pos, (int) std::min<size_t> (512, s.size() - pos), t);
        }
        const auto onSteady = maxStep (s.l, (size_t) (1.2 * sr), (size_t) (1.9 * sr));
        const auto offSteady = maxStep (s.l, 1, (size_t) (0.45 * sr));
        const auto all = maxStep (s.l);
        check (allFinite (s) && all <= 1.1f * std::max (onSteady, offSteady), "on / off toggles (and a 30 ms flick) on a 440 Hz sine: no click",
               "largest step " + juce::String (all, 4) + " vs steady on " + juce::String (onSteady, 4) + " / off " + juce::String (offSteady, 4));
    }
    // A non-finite input never poisons the history.
    {
        EffectsChain c;
        c.prepare (sr);
        FxSettings t;
        t.reverseReverbOn = true;
        auto s = noise (sr, 0.5, 0.3f, 4);
        s.l[1000] = std::numeric_limits<float>::quiet_NaN();
        s.r[2000] = std::numeric_limits<float>::infinity();
        Stereo engineIn = s, engineOut (s.size());
        ReverseReverbEngine e;
        prepareWith (e, sr, t.reverseReverb);
        engineOut = wetOf (e, engineIn, t.reverseReverb);
        check (allFinite (engineOut) && peak (engineOut) > 0.0f, "NaN / Inf input: the engine replaces it by 0 (finite output)");
    }
}

//==============================================================================
// C9: Sync resolved by the processor (1/2 at 120 BPM = 1 s), measured in the audio.
void testProcessorSync()
{
    section ("Reverse Reverb C9: Sync through the processor");
    auto base = testTempFolder().getChildFile ("swellkeys-rrv-tests");
    base.deleteRecursively();
    auto lib = base.getChildFile ("Library");
    const bool written = writeClick (lib.getChildFile ("Keys/Click/Click C4.wav"), 0.6) && writeClick (lib.getChildFile ("Keys/Click/Click C5.wav"), 0.6);
    check (written, "synthetic click library written (temporary folder)");
    const auto savedSupport = paths::supportFolder();
    paths::setSupportFolderOverride (base.getChildFile ("Support"));
    paths::setLibraryRootOverride (lib);
    {
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 512);
        p.prepareToPlay (48000, 512);
        waitUntil ([&] { return p.getLibrary().hasScanned() && p.getCurrentPresetKey().isNotEmpty(); }, 30000);
        const juce::String id = "Keys/Click";
        p.selectInstrument (id);
        waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == id; }, 30000);
        renderProc (p, {}, 512, 512);
        check (p.isReverseReverbReady(), "reverse reverb IR ready after prepareToPlay (no message loop needed)");

        FixedPlayHead head;
        head.bpm = 120.0;
        p.setPlayHead (&head);
        setParam (p, params::id::revOn, 0.0f);
        setParam (p, params::id::dlyOn, 0.0f);
        setParam (p, params::id::release, 0.02f);
        setParam (p, params::id::rrvOn, 1.0f);
        setParam (p, params::id::rrvMix, 100.0f);   // dry 0: the output is the wet only
        setParam (p, params::id::rrvSync, 1.0f);
        int half = -1;
        for (size_t i = 0; i < reverse::kReverbDivisions.size(); ++i) if (juce::String (reverse::kReverbDivisions[i].name) == "1/2") half = (int) i;
        setParam (p, params::id::rrvDivision, (float) half);
        setParam (p, params::id::rrvPredelay, 100.0f);
        setParam (p, params::id::rrvFade, 0.0f);
        renderProc (p, {}, 512, 512);
        const auto fx = p.currentFxSettings (p.getHostBpm());
        check (half >= 0 && std::abs (fx.reverseReverb.lengthSeconds - 1.0f) < 1.0e-5f, "1/2 at 120 BPM resolves to 1.000 s",
               juce::String (fx.reverseReverb.lengthSeconds, 4) + " s");
        const bool ready = waitUntil ([&] { renderProc (p, {}, 512, 512); return p.isReverseReverbReady(); }, 3000);
        check (ready, "the synced IR is installed before the note (idle stage)");

        const int noteAt = 4800;
        const auto out = renderProc (p, { { noteAt, juce::MidiMessage::noteOn (1, 48, (juce::uint8) 110) },
                                          { noteAt + 2400, juce::MidiMessage::noteOff (1, 48) } }, 48000 * 2, 512);
        const float pk = peak (out);
        const auto end = lastAbove (out, pk * 1.0e-3f);
        const double endSec = (double) ((int) end - noteAt) / 48000.0;
        check (allFinite (out) && pk > 0.0f && std::abs (endSec - 1.1) <= 0.005, "the swell ends at pre-delay + 1.000 s (+-5 ms)",
               "ends " + juce::String (endSec * 1000.0, 1) + " ms after the note (expected 1100 ms; click 1 ms)");
        const double tail = p.getTailLengthSeconds();
        check (tail >= 0.1 + 1.0 + 0.1 - 1e-9, "the processor's tail includes pre-delay + T + 0.1 s", juce::String (tail, 3) + " s");
        p.setPlayHead (nullptr);
    }
    // Regressions: the first IR (built synchronously by prepareToPlay) is the project's, not the engine defaults'; and an
    // offline block does not start on an older IR when the parameters changed after prepareToPlay.
    {
        SwellKeysProcessor q;
        q.setPlayConfigDetails (0, 2, 48000, 512);
        setParam (q, params::id::rrvOn, 1.0f);
        setParam (q, params::id::rrvLength, 6.0f);
        setParam (q, params::id::rrvPredelay, 120.0f);
        q.prepareToPlay (48000, 512);
        const bool readyAtPrepare = q.isReverseReverbReady();
        renderProc (q, {}, 512, 512);
        const bool readyAfterFirstBlock = q.isReverseReverbReady();   // the first block asks for nothing new
        check (readyAtPrepare && readyAfterFirstBlock, "Reverse Reverb on (6 s, 120 ms) before prepareToPlay: its first IR is that one (no rebuild at the first block)",
               juce::String ("ready after prepare: ") + (readyAtPrepare ? "yes" : "no") + ", after the first block: " + (readyAfterFirstBlock ? "yes" : "no"));

        setParam (q, params::id::rrvLength, 3.5f);   // e.g. the state restored after prepareToPlay
        setParam (q, params::id::rrvPredelay, 40.0f);
        q.setNonRealtime (true);
        renderProc (q, {}, 512, 512);
        const bool builtBeforeRender = q.isReverseReverbImpulseBuilt();
        q.setNonRealtime (false);
        check (builtBeforeRender, "offline: the block waits until the IR for its parameters is built (installed in that block)");
    }
    paths::setSupportFolderOverride (savedSupport);
    paths::setLibraryRootOverride ({});
    base.deleteRecursively();
}

//==============================================================================
// C10: sample rates; CPU.
void testRatesAndCpu (bool quick)
{
    section ("Reverse Reverb C10: sample rates");
    bool ok = true;
    juce::String detail;
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        ReverseReverbEngine e;
        ReverseReverbSettings s;
        s.lengthSeconds = 1.5f;
        s.predelayMs = 50.0f;
        s.fade = 0.0f;
        prepareWith (e, sr, s);
        const auto wet = wetOf (e, impulse (sr, 1.8), s);
        const auto end = (double) lastAbove (wet, peak (wet) * 1.0e-3f) / sr;
        const auto onset = firstAbove (wet.l, 1.0e-9f);
        const bool good = std::abs (end - 1.55) <= 0.003 && std::abs ((double) onset - std::round (0.05 * sr)) <= 1.0 && allFinite (wet) && e.latencySamples() == 0;
        ok = ok && good;
        detail << juce::String (sr / 1000.0, 1) << " kHz: end " << juce::String (end * 1000.0, 1) << " ms, onset " << (int) onset << "; ";
    }
    check (ok, "44.1 / 48 / 96 / 192 kHz: onset at the pre-delay, swell end at pre-delay + T (+-3 ms), latency 0", detail);

    section ("Reverse Reverb C10: CPU (engine, per 512 samples, Release build)");
    const int blocks = quick ? 120 : 400;
    const auto a = measureCpu (48000.0, 2.0f, blocks);
    check (true, "2 s at 48 kHz", cpuText (a, 48000.0));
    const auto b = measureCpu (48000.0, 8.0f, blocks);
    check (true, "8 s at 48 kHz", cpuText (b, 48000.0));
    const auto c = measureCpu (192000.0, 8.0f, blocks);
   #if JUCE_DEBUG
    check (true, "8 s at 192 kHz (worst case; Debug build: reported, not judged)", cpuText (c, 192000.0));
   #else
    check (c.meanUs < 512.0 / 192000.0 * 1.0e6, "8 s at 192 kHz (worst case) runs faster than real time", cpuText (c, 192000.0));
   #endif
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    const auto ir = ReverseReverbEngine::buildImpulse ({ 8.0f, 500.0f, 0.6f, 0.2f }, 192000.0);
    const double buildMs = juce::Time::getMillisecondCounterHiRes() - t0;
    const double t1 = juce::Time::getMillisecondCounterHiRes();
    const auto ir2 = ReverseReverbEngine::buildImpulse ({}, 48000.0);
    const double buildMs2 = juce::Time::getMillisecondCounterHiRes() - t1;
    check (ir.getNumSamples() == (int) (8.5 * 192000.0) && ir2.getNumSamples() == 96000, "IR build time (worker thread)",
           "2 s at 48 kHz: " + juce::String (buildMs2, 1) + " ms; 8.5 s at 192 kHz: " + juce::String (buildMs, 1) + " ms ("
               + juce::File::descriptionOfSizeInBytes ((juce::int64) ir.getNumSamples() * 2 * 4) + " of IR)");
}

//==============================================================================
// C11: ready right after prepare without a message loop; lifetime.
void testLifecycle()
{
    section ("Reverse Reverb C11: ready at once, destruction while building");
    {
        ReverseReverbEngine e;
        Stereo zeros (64), out (64);
        e.process (zeros.l.data(), zeros.r.data(), out.l.data(), out.r.data(), 32);   // unprepared: silence, no crash
        e.prepare (48000.0, EffectsChain::kSubBlock);
        check (e.isImpulseReady() && e.currentImpulseSamples() == 96000 && e.latencySamples() == 0,
               "IR ready right after prepare (no message loop, no worker round trip)");
        ReverseReverbSettings s;
        const auto wet = wetOf (e, impulse (48000.0, 2.1), s);
        check (peak (wet) > 0.0f, "the first block after prepare already plays through the IR");
    }
    {
        // Destroyed while the worker builds a long 192 kHz IR (and with unconsumed IRs left in the slot).
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        for (int k = 0; k < 6; ++k)
        {
            auto e = std::make_unique<ReverseReverbEngine>();
            e->prepare (192000.0, EffectsChain::kSubBlock);
            ReverseReverbSettings s;
            s.lengthSeconds = 8.0f;
            s.predelayMs = 500.0f;
            e->setSettings (s);
            std::this_thread::sleep_for (std::chrono::milliseconds (10 + 15 * k));
            e.reset();
        }
        check (true, "6 engines destroyed while their worker built an 8.5 s / 192 kHz IR: no crash, no hang",
               juce::String (juce::Time::getMillisecondCounterHiRes() - t0, 0) + " ms in all");
    }
    {
        // prepare() again (sample-rate change) while a swap is in flight.
        ReverseReverbEngine e;
        ReverseReverbSettings s;
        prepareWith (e, 48000.0, s);
        s.lengthSeconds = 4.0f;
        wetOf (e, Stereo (4096), s);
        std::this_thread::sleep_for (std::chrono::milliseconds (40));
        e.prepare (96000.0, EffectsChain::kSubBlock);
        check (e.isImpulseReady() && e.currentImpulseSamples() == (int) (4.0 * 96000.0), "re-prepared at 96 kHz during a swap: the requested IR, ready at once");
    }
}

//==============================================================================
// The real library (read only): a real instrument through the reverse reverb.
void testRealLibrary (const juce::File& libraryRoot)
{
    section ("Reverse Reverb on a real instrument");
    paths::setLibraryRootOverride (libraryRoot);
    {
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 512);
        p.prepareToPlay (48000, 512);
        waitUntil ([&] { return p.getLibrary().hasScanned() && p.getSelectedInstrumentId().isNotEmpty(); }, 60000);
        waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == p.getSelectedInstrumentId(); }, 60000);
        renderProc (p, {}, 512, 512);
        setParam (p, params::id::revOn, 0.0f);
        setParam (p, params::id::dlyOn, 0.0f);
        setParam (p, params::id::rrvOn, 1.0f);
        setParam (p, params::id::rrvMix, 100.0f);
        waitUntil ([&] { renderProc (p, {}, 512, 512); return p.isReverseReverbReady(); }, 3000);
        renderProc (p, {}, 48000, 512);
        std::vector<std::pair<int, juce::MidiMessage>> ev;
        for (int k : { 48, 55, 60, 64 }) ev.push_back ({ 0, juce::MidiMessage::noteOn (1, k, (juce::uint8) 120) });
        for (int k : { 48, 55, 60, 64 }) ev.push_back ({ 4800, juce::MidiMessage::noteOff (1, k) });
        const auto out = renderProc (p, ev, 48000 * 4, 512);
        const double first = rms (out.l, 0, 9600), last = rms (out.l, (size_t) (1.6 * 48000), 96000);
        check (allFinite (out) && peak (out) < 1.0f && db (last) - db (first) > 20.0,
               "real instrument (" + p.getLoadedInstrumentId() + "), short chord, Mix 100 %: the swell rises after the notes",
               "first 200 ms " + juce::String (db (first), 1) + " dBFS, 1.6-2.0 s " + juce::String (db (last), 1) + " dBFS, peak "
                   + juce::String (db (peak (out)), 1) + " dBFS");
        int waited = 0;
        while (p.isReverseReverbRunning() && waited < 48000 * 12) { renderProc (p, {}, 4800, 512); waited += 4800; }
        setParam (p, params::id::rrvOn, 0.0f);
        waited = 0;
        while (p.isReverseReverbRunning() && waited < 48000 * 12) { renderProc (p, {}, 4800, 512); waited += 4800; }
        check (! p.isReverseReverbRunning(), "switched off: the stage goes to sleep", juce::String (waited / 48000.0, 2) + " s");
    }
    paths::setLibraryRootOverride ({});
}
}

void runReverseReverbTests (const juce::File& libraryRoot, bool quick)
{
    testEnvelope();
    testImpulse (quick);
    testTone();
    testNoiseLevel();
    testSwap (quick);
    testChain();
    testProcessorSync();
    testRatesAndCpu (quick);
    testLifecycle();
    if (libraryRoot.isDirectory()) testRealLibrary (libraryRoot);
}
