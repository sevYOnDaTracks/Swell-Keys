// Swell Keys - tests of the effects (reverb, delay): the engines, the chain and the processor end to end.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Engine/Effects/EffectsChain.h"
#include "Utilities/AppPaths.h"
#include "TestCommon.h"
#include <numeric>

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

// Processes 'in' through the chain in blocks; 'blockFor' gives the size of each block (any size, 1 .. n).
Stereo run (EffectsChain& chain, const Stereo& in, std::function<FxSettings (size_t pos)> settingsAt, std::function<int (size_t)> blockFor = {})
{
    Stereo out = in;
    size_t pos = 0;
    while (pos < in.size())
    {
        const int want = blockFor ? blockFor (pos) : 256;
        const int n = (int) std::min<size_t> ((size_t) juce::jmax (1, want), in.size() - pos);
        chain.process (out.l.data() + pos, out.r.data() + pos, n, settingsAt (pos));
        pos += (size_t) n;
    }
    return out;
}

Stereo run (EffectsChain& chain, const Stereo& in, const FxSettings& s, int block = 256)
{
    return run (chain, in, [&] (size_t) { return s; }, [block] (size_t) { return block; });
}

// An effect that wakes up fades its input in over 20 ms: measurements start once it is fully on.
void prime (EffectsChain& chain, const FxSettings& s, double sr)
{
    Stereo silence ((size_t) (0.04 * sr));
    run (chain, silence, s, 64);
}

Stereo impulse (double sr, double seconds, float amp = 1.0f)
{
    Stereo s ((size_t) (sr * seconds));
    s.l[0] = s.r[0] = amp;
    return s;
}

Stereo sine (double sr, double seconds, double hz, float amp)
{
    Stereo s ((size_t) (sr * seconds));
    for (size_t i = 0; i < s.size(); ++i) s.l[i] = s.r[i] = amp * (float) std::sin (juce::MathConstants<double>::twoPi * hz * (double) i / sr);
    return s;
}

Stereo noise (double sr, double seconds, float amp, int seed = 1)
{
    juce::Random rnd (seed);
    Stereo s ((size_t) (sr * seconds));
    for (size_t i = 0; i < s.size(); ++i) { s.l[i] = amp * (rnd.nextFloat() * 2.0f - 1.0f); s.r[i] = amp * (rnd.nextFloat() * 2.0f - 1.0f); }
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
    for (size_t i = from; i < std::min (to, v.size()); ++i) p = std::max (p, std::abs (v[i]));
    return p;
}

float peak (const Stereo& s, size_t from = 0, size_t to = SIZE_MAX) { return std::max (peak (s.l, from, to), peak (s.r, from, to)); }

double energy (const std::vector<float>& v, size_t from, size_t to)
{
    double e = 0.0;
    for (size_t i = from; i < std::min (to, v.size()); ++i) e += (double) v[i] * v[i];
    return e;
}

double energy (const Stereo& s, size_t from, size_t to) { return energy (s.l, from, to) + energy (s.r, from, to); }

float maxStep (const std::vector<float>& v, size_t from = 1, size_t to = SIZE_MAX)
{
    float m = 0.0f;
    for (size_t i = std::max<size_t> (1, from); i < std::min (to, v.size()); ++i) m = std::max (m, std::abs (v[i] - v[i - 1]));
    return m;
}

// RBJ band-pass (constant 0 dB peak gain), used to measure the reverb in one band.
std::vector<float> bandPass (const std::vector<float>& x, double sr, double hz, double q)
{
    const double w = juce::MathConstants<double>::twoPi * hz / sr, alpha = std::sin (w) / (2.0 * q), a0 = 1.0 + alpha;
    const double b0 = alpha / a0, b2 = -alpha / a0, a1 = -2.0 * std::cos (w) / a0, a2 = (1.0 - alpha) / a0;
    std::vector<float> y (x.size());
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double v = b0 * x[i] + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = x[i]; y2 = y1; y1 = v;
        y[i] = (float) v;
    }
    return y;
}

// RT60 from the Schroeder decay curve of the 1 kHz octave band (T20: -5 .. -25 dB, extrapolated to 60 dB).
double rt60 (const Stereo& ir, double sr)
{
    const auto l = bandPass (ir.l, sr, 1000.0, 1.41), r = bandPass (ir.r, sr, 1000.0, 1.41);
    std::vector<double> edc (l.size() + 1, 0.0);
    for (size_t i = l.size(); i-- > 0;) edc[i] = edc[i + 1] + (double) l[i] * l[i] + (double) r[i] * r[i];
    if (edc[0] <= 0.0) return 0.0;
    size_t i5 = 0, i25 = 0;
    for (size_t i = 0; i < l.size(); ++i)
    {
        const double db = 10.0 * std::log10 (edc[i] / edc[0] + 1e-300);
        if (i5 == 0 && db <= -5.0) i5 = i;
        if (db <= -25.0) { i25 = i; break; }
    }
    if (i25 <= i5) return 0.0;
    return 3.0 * (double) (i25 - i5) / sr;
}

// Sample index where the signal first exceeds 'fraction' of its peak.
size_t onset (const Stereo& s, float fraction = 1.0e-3f)
{
    const float th = peak (s) * fraction;
    for (size_t i = 0; i < s.size(); ++i) if (std::abs (s.l[i]) > th || std::abs (s.r[i]) > th) return i;
    return s.size();
}

double correlation (const std::vector<float>& a, const std::vector<float>& b, size_t from, size_t to)
{
    double ab = 0, aa = 0, bb = 0;
    for (size_t i = from; i < std::min (to, a.size()); ++i) { ab += (double) a[i] * b[i]; aa += (double) a[i] * a[i]; bb += (double) b[i] * b[i]; }
    return ab / std::sqrt (aa * bb + 1e-300);
}

// Share of the energy above ~4 kHz (first-order high-pass) in [from, to).
double highShare (const Stereo& s, double sr, size_t from, size_t to)
{
    const double a = std::exp (-juce::MathConstants<double>::twoPi * 4000.0 / sr);
    double hi = 0, all = 0;
    for (const auto* v : { &s.l, &s.r })
    {
        double lp = 0;
        for (size_t i = 0; i < std::min (to, v->size()); ++i)
        {
            lp = (1.0 - a) * (*v)[i] + a * lp;
            if (i < from) continue;
            const double h = (*v)[i] - lp;
            hi += h * h;
            all += (double) (*v)[i] * (*v)[i];
        }
    }
    return hi / (all + 1e-300);
}

FxSettings reverbOnly (int algorithm, float length, float mix = 1.0f)
{
    FxSettings s;
    s.reverbOn = true;
    s.reverbMix = mix;
    s.reverb.algorithm = algorithm;
    s.reverb.lengthSeconds = length;
    s.reverb.predelayMs = 0.0f;
    return s;
}

FxSettings delayOnly (float seconds, float feedback, int mode, float mix = 1.0f)
{
    FxSettings s;
    s.delayOn = true;
    s.delayMix = mix;
    s.delay.timeSeconds = seconds;
    s.delay.feedback = feedback;
    s.delay.lowCut = 20.0f;
    s.delay.highCut = 20000.0f;
    s.delay.mode = mode;
    s.delay.width = 1.0f;
    return s;
}

Stereo reverbIR (const FxSettings& s, double sr, double seconds)
{
    EffectsChain chain;
    chain.prepare (sr);
    prime (chain, s, sr);
    return run (chain, impulse (sr, seconds), s);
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

bool writeTone (const juce::File& f, int midiNote, double seconds)
{
    f.getParentDirectory().createDirectory();
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
    if (out == nullptr) return false;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (16));
    if (writer == nullptr) return false;
    const int n = (int) (seconds * 48000.0);
    juce::AudioBuffer<float> b (2, n);
    const double hz = 440.0 * std::pow (2.0, (midiNote - 69) / 12.0);
    for (int i = 0; i < n; ++i)
    {
        const auto v = 0.4f * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / 48000.0);
        b.setSample (0, i, v); b.setSample (1, i, v);
    }
    return writer->writeFromAudioSampleBuffer (b, 0, n);
}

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

float param (SwellKeysProcessor& p, const char* id) { return p.apvts.getRawParameterValue (id)->load(); }

Stereo renderProc (SwellKeysProcessor& p, std::vector<std::pair<int, juce::MidiMessage>> events, int total, int block, int channels = 2)
{
    Stereo out ((size_t) total);
    juce::AudioBuffer<float> buf (channels, block);
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = juce::jmin (block, total - pos);
        buf.setSize (channels, n, false, false, true);
        juce::MidiBuffer midi;
        for (auto& [t, m] : events) if (t >= pos && t < pos + n) midi.addEvent (m, t - pos);
        p.processBlock (buf, midi);
        std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + n, out.l.begin() + pos);
        std::copy (buf.getReadPointer (channels > 1 ? 1 : 0), buf.getReadPointer (channels > 1 ? 1 : 0) + n, out.r.begin() + pos);
    }
    return out;
}

//==============================================================================
void testBypassAndMix()
{
    section ("Effects: off is bit-exact dry, mix 0 is dry");
    const double sr = 48000.0;
    const auto in = noise (sr, 2.0, 0.5f, 7);
    juce::Random rnd (3);
    {
        EffectsChain chain;
        chain.prepare (sr);
        FxSettings off;   // both off (the defaults)
        const auto out = run (chain, in, [&] (size_t) { return off; }, [&] (size_t) { return 1 + rnd.nextInt (1500); });
        check (out.l == in.l && out.r == in.r && ! chain.isReverbRunning() && ! chain.isDelayRunning(), "both effects off: output bit-exact, random block sizes");
    }
    {
        EffectsChain chain;
        chain.prepare (sr);
        FxSettings s = reverbOnly (1, 2.2f, 0.0f);
        s.delayOn = true;
        s.delayMix = 0.0f;
        const auto out = run (chain, in, s, 333);
        check (out.l == in.l && out.r == in.r && chain.isReverbRunning() && chain.isDelayRunning(), "both effects on at mix 0: output bit-exact dry");
    }
    {
        // Mono output: the effects run in stereo and fold back; off stays bit-exact.
        EffectsChain chain;
        chain.prepare (sr);
        auto mono = in.l;
        chain.process (mono.data(), nullptr, (int) mono.size(), FxSettings {});
        check (mono == in.l, "mono output, effects off: bit-exact");
        FxSettings s = reverbOnly (0, 1.0f, 0.3f);
        chain.process (mono.data(), nullptr, (int) mono.size(), s);
        bool finite = true;
        for (auto v : mono) finite &= std::isfinite (v);
        check (finite && mono != in.l, "mono output, reverb on: processed and finite");
    }
    {
        // After the effect is switched off and its tail is gone, it sleeps: bit-exact again, no processing.
        EffectsChain chain;
        chain.prepare (sr);
        auto s = reverbOnly (1, 1.0f, 0.3f);
        s.delayOn = true;
        s.delay.timeSeconds = 0.2f;
        run (chain, noise (sr, 1.0, 0.5f, 9), s);
        FxSettings off;
        Stereo silence ((size_t) (sr * 8.0));
        run (chain, silence, off);
        const bool asleep = ! chain.isReverbRunning() && ! chain.isDelayRunning();
        const auto out = run (chain, in, off, 512);
        check (asleep && out.l == in.l && out.r == in.r, "switched off: the tails ring out, then both effects sleep and the output is bit-exact again");
    }
}

void testReverbImpulses()
{
    section ("Reverb: impulse responses of the five algorithms");
    const double sr = 48000.0;
    struct Features { double c50, onsetMs, high, rt, buildMs; };
    std::vector<Features> features;
    for (int a = 0; a < kReverbAlgorithmCount; ++a)
    {
        const juce::String name = reverbAlgorithmName (a);
        auto s = reverbOnly (a, 2.2f);
        const auto ir = reverbIR (s, sr, 4.5);
        const size_t q = (size_t) (0.25 * sr);
        const double first = energy (ir, 0, q), last = energy (ir, ir.size() - q, ir.size());
        check (allFinite (ir) && first > 0.0 && 10.0 * std::log10 (last / first) < -40.0, name + ": finite, decays (last 250 ms vs first 250 ms)",
               juce::String (10.0 * std::log10 (last / first + 1e-300), 1) + " dB");
        const double corr = correlation (ir.l, ir.r, (size_t) (0.05 * sr), (size_t) (1.5 * sr));
        check (std::abs (corr) < 0.5, name + ": left and right decorrelated (width 100 %)", "correlation " + juce::String (corr, 3));
        auto mono = s;
        mono.reverb.width = 0.0f;
        const auto irMono = reverbIR (mono, sr, 1.0);
        check (irMono.l == irMono.r && peak (irMono) > 0.0f, name + ": width 0 gives an exactly mono reverb");

        // Length -> measured RT60 (1 kHz octave band, T20).
        juce::String detail;
        bool follows = true;
        for (float len : { 1.0f, 2.2f, 4.0f })
        {
            const auto irL = reverbIR (reverbOnly (a, len), sr, len * 1.6 + 0.6);
            const double t = rt60 (irL, sr);
            follows &= t > len * 0.75 && t < len * 1.25;
            detail << "Length " << juce::String (len, 1) << " s -> RT60 " << juce::String (t, 2) << " s; ";
        }
        check (follows, name + ": measured RT60 follows Length within 25 %", detail);

        Features f;
        const size_t c50 = (size_t) (0.05 * sr);
        f.c50 = 10.0 * std::log10 (energy (ir, 0, c50) / (energy (ir, c50, ir.size()) + 1e-300));
        f.onsetMs = 1000.0 * (double) onset (ir) / sr;
        f.high = highShare (ir, sr, (size_t) (0.1 * sr), (size_t) (1.0 * sr));
        f.rt = rt60 (ir, sr);
        {
            // Build-up: where the 5 ms energy envelope peaks (diffuse spaces swell, plates and rooms hit at once).
            const size_t w = (size_t) (0.005 * sr);
            double best = 0.0;
            f.buildMs = 0.0;
            for (size_t i = 0; i + w < (size_t) (0.3 * sr); i += w / 2)
                if (const double e = energy (ir, i, i + w); e > best) { best = e; f.buildMs = 1000.0 * (double) i / sr; }
        }
        features.push_back (f);
        std::cout << "         " << name << ": C50 " << juce::String (f.c50, 1) << " dB, first arrival " << juce::String (f.onsetMs, 2)
                  << " ms, energy above 4 kHz " << juce::String (100.0 * f.high, 1) << " %, envelope peak at " << juce::String (f.buildMs, 1) << " ms, RT60 " << juce::String (f.rt, 2) << " s" << std::endl;
    }
    {
        // Level: fully wet, every algorithm sits close to the dry level and close to the others (no jump when switching).
        juce::String detail;
        float lo = 100.0f, hi = -100.0f;
        const auto in = bandPass (noise (sr, 3.0, 0.5f, 3).l, sr, 800.0, 0.3);
        Stereo src (in.size());
        src.l = in; src.r = in;
        const double dryRms = std::sqrt (energy (src, (size_t) sr, (size_t) (3.0 * sr)) / (4.0 * sr));
        for (int a = 0; a < kReverbAlgorithmCount; ++a)
        {
            EffectsChain chain;
            chain.prepare (sr);
            const auto out = run (chain, src, reverbOnly (a, 2.2f));
            const double wetRms = std::sqrt (energy (out, (size_t) sr, (size_t) (3.0 * sr)) / (4.0 * sr));
            const float db = juce::Decibels::gainToDecibels ((float) (wetRms / dryRms));
            lo = std::min (lo, db); hi = std::max (hi, db);
            detail << reverbAlgorithmName (a) << " " << juce::String (db, 1) << " dB; ";
        }
        check (lo > -9.0f && hi < 3.0f && hi - lo < 4.0f, "fully wet level vs dry (band-limited noise): within -9 .. +3 dB, algorithms within 4 dB of each other", detail);
    }
    // Five real configurations: every pair differs clearly in clarity (C50), first arrival or brightness.
    bool distinct = true;
    juce::String worst;
    for (size_t i = 0; i < features.size(); ++i)
        for (size_t j = i + 1; j < features.size(); ++j)
        {
            const auto& x = features[i];
            const auto& y = features[j];
            const bool differs = std::abs (x.c50 - y.c50) > 1.5 || std::abs (x.onsetMs - y.onsetMs) > 2.0 || std::abs (x.high - y.high) > 0.25 * std::max (x.high, y.high)
                                 || std::abs (x.buildMs - y.buildMs) > 5.0;
            if (! differs) { distinct = false; worst << reverbAlgorithmName ((int) i) << " / " << reverbAlgorithmName ((int) j) << " "; }
        }
    check (distinct, "the five algorithms are measurably different (C50 > 1.5 dB, first arrival > 2 ms, HF share > 25 % or envelope peak > 5 ms apart)", worst);
}

void testReverbControls()
{
    section ("Reverb: pre-delay, damping, tone, size, HQ");
    const double sr = 48000.0;
    for (int a : { 1, 2 })
    {
        auto s = reverbOnly (a, 1.5f);
        const auto ir0 = reverbIR (s, sr, 1.0);
        s.reverb.predelayMs = 80.0f;
        const auto ir80 = reverbIR (s, sr, 1.0);
        const double shift = 1000.0 * ((double) onset (ir80) - (double) onset (ir0)) / sr;
        check (std::abs (shift - 80.0) < 1.0, juce::String (reverbAlgorithmName (a)) + ": pre-delay 80 ms measured", juce::String (shift, 2) + " ms later");
    }
    {
        auto s = reverbOnly (1, 2.0f);
        s.reverb.damping = 0.0f;
        const auto bright = reverbIR (s, sr, 1.5);
        s.reverb.damping = 1.0f;
        const auto damped = reverbIR (s, sr, 1.5);
        const double a = highShare (bright, sr, (size_t) (0.2 * sr), (size_t) (1.2 * sr)), b = highShare (damped, sr, (size_t) (0.2 * sr), (size_t) (1.2 * sr));
        check (b < a * 0.5, "Damping 100 % removes high frequencies from the tail (vs 0 %)",
               juce::String (100.0 * a, 2) + " % -> " + juce::String (100.0 * b, 2) + " % of the energy above 4 kHz");
    }
    {
        auto s = reverbOnly (2, 2.0f);
        s.reverb.tone = 1.0f;
        const auto bright = reverbIR (s, sr, 1.5);
        s.reverb.tone = 0.0f;
        const auto dark = reverbIR (s, sr, 1.5);
        const double a = highShare (bright, sr, (size_t) (0.02 * sr), (size_t) (1.0 * sr)), b = highShare (dark, sr, (size_t) (0.02 * sr), (size_t) (1.0 * sr));
        check (b < a * 0.5, "Tone 0 % is darker than Tone 100 %", juce::String (100.0 * a, 2) + " % -> " + juce::String (100.0 * b, 2) + " % above 4 kHz");
    }
    {
        // Size: a bigger space stretches its reflections and its delay lines. Plate (no reflections): the network's
        // first arrival comes later; Room: its reflections spread over a longer time (less of the first 60 ms of energy
        // arrives in the first 15 ms).
        auto s = reverbOnly (2, 1.5f);
        s.reverb.size = 0.0f;
        const auto smallPlate = reverbIR (s, sr, 1.0);
        s.reverb.size = 1.0f;
        const auto bigPlate = reverbIR (s, sr, 1.0);
        const double shift = 1000.0 * ((double) onset (bigPlate) - (double) onset (smallPlate)) / sr;
        // Every algorithm with reflections: the reflection pattern stretches, so fewer strong reflections (above -20 dB of
        // the strongest) arrive in the first 25 ms.
        auto t95 = [sr] (const Stereo& ir)
        {
            const float th = peak (ir) * 0.1f;
            int count = 0;
            for (size_t i = 0; i < (size_t) (0.025 * sr); ++i) count += (std::abs (ir.l[i]) > th) + (std::abs (ir.r[i]) > th);
            return (double) count;
        };
        juce::String detail = "Plate first arrival +" + juce::String (shift, 1) + " ms;";
        bool stretches = shift > 4.0;
        for (int a : { 0, 1, 3, 4 })
        {
            s = reverbOnly (a, 1.5f);
            s.reverb.size = 0.0f;
            const double tSmall = t95 (reverbIR (s, sr, 0.2));
            s.reverb.size = 1.0f;
            const double tBig = t95 (reverbIR (s, sr, 0.2));
            stretches &= tBig < tSmall * 0.8;
            detail << " " << reverbAlgorithmName (a) << " " << juce::String ((int) tSmall) << " -> " << juce::String ((int) tBig) << ";";
        }
        check (stretches, "Size 0 -> 100 %: the space gets bigger (later first arrival; fewer strong samples in the first 25 ms)", detail);
    }
    {
        auto s = reverbOnly (1, 3.0f);
        const auto normal = reverbIR (s, sr, 6.0);
        s.reverb.hq = true;
        const auto hq = reverbIR (s, sr, 6.0);
        float diff = 0.0f;
        for (size_t i = 0; i < hq.size(); ++i) diff = std::max (diff, std::abs (hq.l[i] - normal.l[i]));
        const size_t q = (size_t) (0.25 * sr);
        const double decay = 10.0 * std::log10 (energy (hq, hq.size() - q, hq.size()) / energy (hq, 0, q) + 1e-300);
        const double rtHq = rt60 (reverbIR (s, sr, 5.4), sr);
        check (diff > 1.0e-3f && allFinite (hq) && decay < -40.0 && rtHq > 3.0 * 0.75 && rtHq < 3.0 * 1.25,
               "HQ changes the sound, stays stable and keeps the length",
               "max difference " + juce::String (diff, 4) + ", end vs start " + juce::String (decay, 1) + " dB, RT60 " + juce::String (rtHq, 2) + " s (Length 3 s)");
    }
    {
        // Every algorithm at the longest length, fed full-scale noise for 20 s: bounded.
        bool ok = true;
        float pk = 0.0f;
        for (int a = 0; a < kReverbAlgorithmCount; ++a)
            for (bool hq : { false, true })
            {
                EffectsChain chain;
                chain.prepare (sr);
                auto s = reverbOnly (a, 12.0f);
                s.reverb.hq = hq;
                s.reverb.damping = 0.0f;
                s.reverb.tone = 1.0f;
                s.reverb.width = 1.5f;
                const auto out = run (chain, noise (sr, 20.0, 1.0f, a + 1), s, 512);
                ok &= allFinite (out);
                pk = std::max (pk, peak (out));
            }
        check (ok && pk < 8.0f, "Length 12 s, no damping, 20 s of full-scale noise, every algorithm and HQ: finite and bounded", "peak " + juce::String (pk, 2));
    }
    {
        // Pre-delay and size swept while a tone rings: no jump.
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = sine (sr, 3.0, 220.0, 0.5f);
        auto s = reverbOnly (1, 2.0f, 0.5f);
        const auto out = run (chain, in, [&] (size_t pos)
        {
            auto x = s;
            const float t = (float) pos / (float) in.size();
            x.reverb.predelayMs = t < 0.5f ? 0.0f : ReverbEngine::kMaxPredelayMs;
            x.reverb.size = t < 0.3f ? 0.0f : 1.0f;
            return x;
        }, [] (size_t) { return 64; });
        const float dryStep = maxStep (in.l), step = std::max (maxStep (out.l, (size_t) (0.1 * sr)), maxStep (out.r, (size_t) (0.1 * sr)));
        check (step < dryStep * 3.0f, "pre-delay 0 -> 250 ms and size 0 -> 100 % jumps while playing: no click", "max step " + juce::String (step, 4) + " (dry " + juce::String (dryStep, 4) + ")");
    }
}

void testDelay()
{
    section ("Delay: timing, sync, feedback, routing, filters, glide");
    const double sr = 48000.0;
    auto firstEchoMs = [sr] (float seconds) -> double
    {
        EffectsChain chain;
        chain.prepare (sr);
        prime (chain, delayOnly (seconds, 0.0f, (int) DelayMode::stereo), sr);
        const auto out = run (chain, impulse (sr, seconds + 0.3), delayOnly (seconds, 0.0f, (int) DelayMode::stereo));
        size_t at = 0;
        float best = 0.0f;
        for (size_t i = 0; i < out.size(); ++i) if (std::abs (out.l[i]) > best) { best = std::abs (out.l[i]); at = i; }
        return 1000.0 * (double) at / sr;
    };
    {
        const double ms = firstEchoMs (0.25f);
        check (std::abs (ms - 250.0) < 0.5, "Time 250 ms: first echo at 250 ms", juce::String (ms, 2) + " ms");
    }
    struct SyncCase { double bpm; const char* div; double expectMs; };
    for (auto c : { SyncCase { 120, "1/4", 500.0 }, SyncCase { 120, "1/8D", 375.0 }, SyncCase { 120, "1/8T", 1000.0 / 6.0 },
                    SyncCase { 90, "1/4", 2000.0 / 3.0 }, SyncCase { 90, "1/8D", 500.0 }, SyncCase { 90, "1/8T", 2000.0 / 9.0 } })
    {
        int index = -1;
        for (int i = 0; i < (int) kDivisions.size(); ++i) if (juce::String (kDivisions[(size_t) i].name) == c.div) index = i;
        const float seconds = delaySecondsFor (true, index, 999.0f, c.bpm);
        const double ms = firstEchoMs (seconds);
        check (index >= 0 && std::abs (seconds * 1000.0 - c.expectMs) < 0.01 && std::abs (ms - c.expectMs) < 0.5,
               juce::String ("Sync ") + c.div + " at " + juce::String (c.bpm, 0) + " BPM: first echo at " + juce::String (c.expectMs, 1) + " ms",
               juce::String (ms, 2) + " ms");
    }
    check (std::abs (delaySecondsFor (true, 11, 0.0f, 0.0) - 0.5f) < 1e-6f && std::abs (delaySecondsFor (false, 11, 250.0f, 90.0) - 0.25f) < 1e-6f,
           "unknown tempo falls back to 120 BPM; Sync off uses the Time in ms");
    {
        // Feedback: each repeat of a 1 kHz burst is 'feedback' times the previous one.
        Stereo in ((size_t) (sr * 1.2));
        const int len = (int) (0.005 * sr);
        for (int i = 0; i < len; ++i)
        {
            const float w = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) len);
            in.l[(size_t) i] = in.r[(size_t) i] = 0.25f * w * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * i / sr);
        }
        EffectsChain chain;
        chain.prepare (sr);
        prime (chain, delayOnly (0.2f, 0.5f, (int) DelayMode::stereo), sr);
        const auto out = run (chain, in, delayOnly (0.2f, 0.5f, (int) DelayMode::stereo));
        juce::String detail;
        bool ok = true;
        double prev = 0;
        for (int k = 1; k <= 4; ++k)
        {
            const size_t from = (size_t) ((0.2 * k - 0.01) * sr), to = (size_t) ((0.2 * k + 0.03) * sr);
            const double rms = std::sqrt (energy (out.l, from, to));
            if (k > 1) { const double ratio = rms / prev; ok &= std::abs (ratio - 0.5) < 0.03; detail << juce::String (ratio, 3) << " "; }
            prev = rms;
        }
        check (ok, "Feedback 50 %: every repeat is half the previous one (within 0.03)", "ratios " + detail);
    }
    {
        EffectsChain chain;
        chain.prepare (sr);
        prime (chain, delayOnly (0.1f, 0.6f, (int) DelayMode::pingPong), sr);
        const auto out = run (chain, impulse (sr, 0.5), delayOnly (0.1f, 0.6f, (int) DelayMode::pingPong));
        bool alternates = true;
        juce::String detail;
        for (int k = 1; k <= 4; ++k)
        {
            const size_t from = (size_t) ((0.1 * k - 0.005) * sr), to = (size_t) ((0.1 * k + 0.005) * sr);
            const double el = energy (out.l, from, to), er = energy (out.r, from, to);
            const bool left = (k % 2) == 1;
            alternates &= left ? el > 100.0 * er : er > 100.0 * el;
            detail << (el > er ? "L " : "R ");
        }
        check (alternates, "Ping-Pong: the repeats alternate left / right", detail.trim());
        EffectsChain mono;
        mono.prepare (sr);
        prime (mono, delayOnly (0.1f, 0.4f, (int) DelayMode::mono), sr);
        const auto m = run (mono, noise (sr, 0.6, 0.3f, 4), delayOnly (0.1f, 0.4f, (int) DelayMode::mono));
        check (m.l == m.r, "Mono mode: both sides identical");
        auto narrow = delayOnly (0.1f, 0.6f, (int) DelayMode::pingPong);
        narrow.delay.width = 0.0f;
        EffectsChain c2;
        c2.prepare (sr);
        prime (c2, narrow, sr);
        const auto n = run (c2, impulse (sr, 0.5), narrow);
        check (n.l == n.r, "Ping-Pong with Width 0: centred echoes");
    }
    {
        auto echoLevel = [sr] (double hz, float lowCut, float highCut)
        {
            EffectsChain chain;
            chain.prepare (sr);
            auto s = delayOnly (0.2f, 0.0f, (int) DelayMode::stereo);
            s.delay.lowCut = lowCut;
            s.delay.highCut = highCut;
            const auto out = run (chain, sine (sr, 0.6, hz, 0.25f), s);
            return peak (out.l, (size_t) (0.4 * sr), (size_t) (0.6 * sr));
        };
        const float lowOpen = echoLevel (100.0, 20.0f, 20000.0f), lowCut = echoLevel (100.0, 1000.0f, 20000.0f);
        const float highOpen = echoLevel (8000.0, 20.0f, 20000.0f), highCut = echoLevel (8000.0, 20.0f, 1500.0f);
        check (lowCut < lowOpen * 0.05f, "Low Cut 1 kHz removes a 100 Hz tone from the echoes", juce::String (juce::Decibels::gainToDecibels (lowCut / lowOpen), 1) + " dB");
        check (highCut < highOpen * 0.1f, "High Cut 1.5 kHz removes an 8 kHz tone from the echoes", juce::String (juce::Decibels::gainToDecibels (highCut / highOpen), 1) + " dB");
        // Inside the loop: each repeat is filtered again (the second echo loses more than the first).
        EffectsChain chain;
        chain.prepare (sr);
        auto s = delayOnly (0.1f, 0.8f, (int) DelayMode::stereo);
        s.delay.highCut = 3000.0f;
        prime (chain, s, sr);
        Stereo burst ((size_t) (0.5 * sr));
        const auto nz = noise (sr, 0.05, 0.3f, 2);
        std::copy (nz.l.begin(), nz.l.end(), burst.l.begin());
        std::copy (nz.r.begin(), nz.r.end(), burst.r.begin());
        const auto out = run (chain, burst, s);
        const double h1 = highShare (out, sr, (size_t) (0.1 * sr), (size_t) (0.15 * sr)), h3 = highShare (out, sr, (size_t) (0.3 * sr), (size_t) (0.35 * sr));
        check (h3 < h1 * 0.7, "the filters are inside the feedback loop (every repeat gets darker)", juce::String (100 * h1, 2) + " % -> " + juce::String (100 * h3, 2) + " % above 4 kHz");
    }
    {
        // Time change while a tone plays: the read head glides (bounded speed), no step.
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = sine (sr, 4.0, 440.0, 0.5f);
        const auto out = run (chain, in, [&] (size_t pos)
        {
            const double t = (double) pos / sr;
            return delayOnly (t < 1.0 ? 0.3f : t < 2.5 ? 0.5f : 0.12f, 0.0f, (int) DelayMode::stereo);
        }, [] (size_t) { return 128; });
        // The glide speed is capped at 0.75 sample per sample: the echo's pitch stays within 0.25x .. 1.75x.
        const float dryStep = maxStep (in.l), step = std::max (maxStep (out.l, (size_t) (0.31 * sr)), maxStep (out.r, (size_t) (0.31 * sr)));
        check (step < dryStep * 1.9f, "Time 300 -> 500 -> 120 ms while playing: glides without crackle (max step < 1.9x the input's)",
               "max step " + juce::String (step, 4) + ", input " + juce::String (dryStep, 4));
    }
    {
        bool ok = true;
        float pk = 0.0f;
        for (int mode = 0; mode < 3; ++mode)
        {
            EffectsChain chain;
            chain.prepare (sr);
            const auto out = run (chain, noise (sr, 60.0, 1.0f, 11 + mode), delayOnly (0.05f + 0.1f * (float) mode, kMaxFeedback, mode), 480);
            ok &= allFinite (out);
            pk = std::max (pk, peak (out));
        }
        check (ok && pk < 4.0f, "Feedback at maximum, 60 s of full-scale noise, every mode: finite and bounded", "peak " + juce::String (pk, 2));
    }
}

void testChainDynamics()
{
    section ("Effects chain: switching, automation, sample rates, CPU");
    {
        const double sr = 48000.0;
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = sine (sr, 4.0, 220.0, 0.5f);
        auto base = reverbOnly (1, 2.0f, 0.35f);
        base.delayMix = 0.3f;
        base.delay.timeSeconds = 0.25f;
        base.delay.feedback = 0.4f;
        const auto out = run (chain, in, [&] (size_t pos)
        {
            auto s = base;
            const int phase = (int) ((double) pos / (0.3 * sr));
            s.reverbOn = phase % 2 == 0;
            s.delayOn = (phase / 2) % 2 == 0;
            return s;
        }, [] (size_t) { return 100; });
        const float dryStep = maxStep (in.l), step = std::max (maxStep (out.l), maxStep (out.r));
        check (allFinite (out) && step < dryStep * 3.0f, "reverb and delay toggled every 300 ms while a tone plays: no click (max step < 3x the dry signal's)",
               "max step " + juce::String (step, 4) + ", dry " + juce::String (dryStep, 4));
    }
    {
        // Automation of every effect setting at once, random block sizes (1 .. 2048 samples), random switching.
        const double sr = 48000.0;
        EffectsChain chain;
        chain.prepare (sr);
        juce::Random rnd (42);
        FxSettings s;
        const auto in = noise (sr, 30.0, 0.5f, 5);
        size_t nextChange = 0;
        const auto out = run (chain, in, [&] (size_t pos)
        {
            if (pos >= nextChange)
            {
                nextChange = pos + (size_t) rnd.nextInt (4000);
                s.reverbOn = rnd.nextFloat() < 0.8f;
                s.delayOn = rnd.nextFloat() < 0.8f;
                s.reverbMix = rnd.nextFloat();
                s.delayMix = rnd.nextFloat();
                s.reverb.algorithm = rnd.nextInt (kReverbAlgorithmCount);
                s.reverb.lengthSeconds = 0.3f + rnd.nextFloat() * 11.7f;
                s.reverb.tone = rnd.nextFloat();
                s.reverb.predelayMs = rnd.nextFloat() * ReverbEngine::kMaxPredelayMs;
                s.reverb.size = rnd.nextFloat();
                s.reverb.damping = rnd.nextFloat();
                s.reverb.width = rnd.nextFloat() * 1.5f;
                s.reverb.hq = rnd.nextBool();
                s.delay.timeSeconds = delaySecondsFor (rnd.nextBool(), rnd.nextInt ((int) kDivisions.size()), 1.0f + rnd.nextFloat() * 1999.0f, 40.0 + rnd.nextFloat() * 200.0);
                s.delay.feedback = rnd.nextFloat() * kMaxFeedback;
                s.delay.lowCut = 20.0f + rnd.nextFloat() * 1980.0f;
                s.delay.highCut = 1000.0f + rnd.nextFloat() * 19000.0f;
                s.delay.mode = rnd.nextInt (3);
                s.delay.width = rnd.nextFloat();
            }
            return s;
        }, [&] (size_t) { return 1 + rnd.nextInt (2048); });
        check (allFinite (out) && peak (out) < 8.0f, "30 s of random automation of every setting with random block sizes: finite and bounded", "peak " + juce::String (peak (out), 2));
    }
    for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
    {
        const auto ir = reverbIR (reverbOnly (1, 1.5f), sr, 2.8);
        const double t = rt60 (ir, sr);
        EffectsChain chain;
        chain.prepare (sr);
        prime (chain, delayOnly (0.3f, 0.0f, (int) DelayMode::stereo), sr);
        const auto d = run (chain, impulse (sr, 0.5), delayOnly (0.3f, 0.0f, (int) DelayMode::stereo));
        size_t at = 0;
        for (size_t i = 0; i < d.size(); ++i) if (std::abs (d.l[i]) > std::abs (d.l[at])) at = i;
        const double ms = 1000.0 * (double) at / sr;
        check (allFinite (ir) && t > 1.5 * 0.75 && t < 1.5 * 1.25 && std::abs (ms - 300.0) < 0.5,
               juce::String (sr / 1000.0, 1) + " kHz: reverb RT60 and delay time hold", "RT60 " + juce::String (t, 2) + " s (Length 1.5), echo " + juce::String (ms, 2) + " ms");
    }
    {
        // CPU per 512-sample block at 48 kHz (this machine, optimised build).
        const double sr = 48000.0;
        const int block = 512, blocks = 2000;
        auto measure = [&] (FxSettings s)
        {
            EffectsChain chain;
            chain.prepare (sr);
            auto in = noise (sr, (double) block / sr, 0.3f, 1);
            Stereo buf = in;
            for (int i = 0; i < 50; ++i) { buf = in; chain.process (buf.l.data(), buf.r.data(), block, s); }
            const auto t0 = juce::Time::getHighResolutionTicks();
            for (int i = 0; i < blocks; ++i) { buf = in; chain.process (buf.l.data(), buf.r.data(), block, s); }
            const double us = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1.0e6 / blocks;
            return us;
        };
        const double realTimeUs = 1.0e6 * block / sr;
        FxSettings d = delayOnly (0.375f, 0.3f, (int) DelayMode::pingPong, 0.2f);
        FxSettings r = reverbOnly (1, 2.2f, 0.25f);
        FxSettings rhq = r; rhq.reverb.hq = true;
        FxSettings both = rhq; both.delayOn = true; both.delay = d.delay; both.delayMix = 0.2f;
        FxSettings off;
        const double tOff = measure (off), tD = measure (d), tR = measure (r), tRhq = measure (rhq), tBoth = measure (both);
        auto pct = [&] (double us) { return juce::String (us, 1) + " us (" + juce::String (100.0 * us / realTimeUs, 2) + " %)"; };
        check (tBoth < realTimeUs * 0.1, "CPU per 512-sample block at 48 kHz (share of real time)",
               "off " + pct (tOff) + ", delay " + pct (tD) + ", reverb " + pct (tR) + ", reverb HQ " + pct (tRhq) + ", delay + reverb HQ " + pct (tBoth));
        // An effect switched off stops costing CPU once its tail is gone.
        EffectsChain chain;
        chain.prepare (sr);
        run (chain, noise (sr, 0.5, 0.3f, 2), both);
        Stereo silence ((size_t) (sr * 10.0));
        run (chain, silence, off);
        const bool asleep = ! chain.isReverbRunning() && ! chain.isDelayRunning();
        // On, but the instrument is silent: idle (no processing) once the tail has died away.
        EffectsChain idle;
        idle.prepare (sr);
        run (idle, noise (sr, 0.5, 0.3f, 2), both);
        run (idle, silence, both);
        check (asleep && idle.isReverbRunning() && ! idle.isReverbProcessing() && ! idle.isDelayProcessing(),
               "off + tail gone: both effects asleep; on + silent input: idle (skipped) after the tail");
        auto back = run (idle, impulse (sr, 0.5), both);
        check (peak (back, 1) > 0.0f && idle.isReverbProcessing(), "an idle effect wakes up at the next sound");
    }
}

// Regressions of the review of 16c4dd5: pre-delay read-head speed, delay time glide precision, settings changed
// while the reverb is idle.
void testGlidesAndIdleSwitch()
{
    section ("Effects: glide limits and precision, switching the reverb while idle");
    {
        // Pre-delay jumps (preset load, typed value, stepped automation): the read head of the pre-delay line must never
        // move faster than half a sample per sample (otherwise the input is played backwards / pitch-shifted into the
        // tail), at any sample rate, and must land exactly on the target.
        bool ok = true;
        juce::String detail;
        for (double sr : { 48000.0, 192000.0 })
        {
            ReverbEngine eng;
            eng.prepare (sr);
            ReverbSettings rs;
            rs.predelayMs = 20.0f;
            eng.setSettings (rs);
            eng.reset();
            float in[1] = { 0.0f }, ol[1], orr[1];
            double fastest = 0.0;
            for (float to : { 250.0f, 0.0f, 250.0f })
            {
                rs.predelayMs = to;
                eng.setSettings (rs);
                double last = eng.currentPredelayMs();
                for (int i = 0; i < (int) (2.5 * sr); ++i)
                {
                    eng.process (in, in, ol, orr, 1);
                    const double now = eng.currentPredelayMs();
                    fastest = std::max (fastest, std::abs (now - last) * 0.001 * sr);
                    last = now;
                }
                ok &= std::abs (eng.currentPredelayMs() - to) < 1.0e-4f;
                detail << juce::String (sr / 1000.0, 0) << " kHz -> " << juce::String (eng.currentPredelayMs(), 4) << " ms; ";
            }
            ok &= fastest <= ReverbEngine::kMaxPredelayRate + 0.01;   // + the float rounding of the reported value
            detail << "fastest " << juce::String (fastest, 3) << " samples/sample; ";
        }
        check (ok, "pre-delay 20 -> 250 -> 0 -> 250 ms jumps: read head never faster than 0.5 sample per sample, lands on the target",
               detail.trim());
    }
    {
        // Long synced delay time changes: the glide must reach the target exactly (a float glide stalled up to 480
        // samples short at 192 kHz, so synced echoes stayed off the beat).
        struct Case { double sr; float from, to; };
        bool ok = true;
        juce::String detail;
        for (auto c : { Case { 192000.0, 2.0f, 4.0f }, Case { 192000.0, 1.0f, 0.5f }, Case { 96000.0, 2.0f, 4.0f }, Case { 48000.0, 2.0f, 4.0f } })
        {
            DelayEngine d;
            d.prepare (c.sr);
            DelaySettings ds;
            ds.timeSeconds = c.from;
            d.setSettings (ds);
            std::vector<float> z (32, 0.0f), wl (32), wr (32);
            d.process (z.data(), z.data(), wl.data(), wr.data(), 32);
            ds.timeSeconds = c.to;
            d.setSettings (ds);
            for (int pos = 0; pos < (int) (8.0 * c.sr); pos += 32) d.process (z.data(), z.data(), wl.data(), wr.data(), 32);
            const double errSamples = std::abs ((double) d.currentDelaySeconds() - (double) c.to) * c.sr;
            ok &= errSamples < 0.01;
            detail << juce::String (c.sr / 1000.0, 0) << " kHz " << juce::String (c.from, 1) << " -> " << juce::String (c.to, 1) << " s: "
                   << juce::String (errSamples, 2) << " samples off; ";
        }
        check (ok, "delay time 2 -> 4 s and 1 -> 0.5 s at up to 192 kHz: the glide lands exactly on the target", detail.trim());
    }
    {
        // Algorithm or HQ changed while the reverb is idle (on, silent input, silent tail): the next note must reach the
        // new reverb whole, like a reverb that was just switched on with these settings.
        const double sr = 48000.0;
        struct Case { const char* what; FxSettings before, after; };
        auto room = reverbOnly (0, 1.0f), plate = reverbOnly (2, 1.0f), hall = reverbOnly (1, 1.0f), hallHq = hall;
        hallHq.reverb.hq = true;
        for (const auto& c : { Case { "Room -> Plate", room, plate }, Case { "Hall -> Hall HQ", hall, hallHq } })
        {
            EffectsChain chain;
            chain.prepare (sr);
            run (chain, noise (sr, 0.3, 0.3f, 3), c.before);
            run (chain, Stereo ((size_t) (6.0 * sr)), c.before);
            const bool idle = chain.isReverbRunning() && ! chain.isReverbProcessing();
            const auto out = run (chain, impulse (sr, 1.0), c.after);
            const auto ref = reverbIR (c.after, sr, 1.0);
            auto db = [] (double a, double b) { return 10.0 * std::log10 ((a + 1e-30) / (b + 1e-30)); };
            const size_t early = (size_t) (0.03 * sr);
            const double dbEarly = db (energy (out, 0, early), energy (ref, 0, early)), dbAll = db (energy (out, 0, out.size()), energy (ref, 0, ref.size()));
            check (idle && std::abs (dbEarly) < 1.0 && std::abs (dbAll) < 1.0,
                   juce::String (c.what) + " while idle: the next note's attack reaches the new reverb whole (same energy as a fresh start)",
                   juce::String ("first 30 ms ") + juce::String (dbEarly, 2) + " dB, 1 s " + juce::String (dbAll, 2) + " dB vs fresh"
                       + (idle ? "" : " (stage was not idle)"));
        }
    }
}

void testProcessor (const juce::File& libraryRoot, bool quick)
{
    section ("Effects in the processor");
    auto base = testTempFolder().getChildFile ("swellkeys-fx-tests");
    base.deleteRecursively();
    auto lib = base.getChildFile ("Library");
    const bool written = writeTone (lib.getChildFile ("Keys/Tone/Tone C4.wav"), 48, 1.0) && writeTone (lib.getChildFile ("Keys/Tone/Tone C5.wav"), 60, 1.0);
    check (written, "synthetic library written");
    const auto savedSupport = paths::supportFolder();
    paths::setSupportFolderOverride (base.getChildFile ("Support"));
    paths::setLibraryRootOverride (lib);
    {
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 256);
        p.prepareToPlay (48000, 256);
        waitUntil ([&] { return p.getLibrary().hasScanned() && p.getCurrentPresetKey().isNotEmpty(); }, 30000);
        const juce::String id = "Keys/Tone";
        p.selectInstrument (id);
        waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == id; }, 30000);
        renderProc (p, {}, 512, 256);

        bool defaultsOn = param (p, params::id::revOn) >= 0.5f && param (p, params::id::dlyOn) >= 0.5f;
        for (auto* fxId : params::effectIds)
        {
            auto* prm = dynamic_cast<juce::RangedAudioParameter*> (p.apvts.getParameter (fxId));
            defaultsOn &= prm != nullptr && prm->getVersionHint() == params::kVersionHintEffects;
        }
        check (defaultsOn, "20 effect parameters (version hint 2), both effects on by default (owner's settings)");
        check (p.apvts.getParameter (params::id::dlyDivision)->getCurrentValueAsText() == params::defaults::dlyDivision && param (p, params::id::dlySync) >= 0.5f,
               juce::String ("delay synced to ") + params::defaults::dlyDivision + " by default");
        // The instrument's own tail first: effects off (switched on again by noteTail).
        setParam (p, params::id::revOn, 0.0f);
        setParam (p, params::id::dlyOn, 0.0f);
        setParam (p, params::id::release, 0.05f);
        const double baseTail = p.getTailLengthSeconds();

        // Tempo from the play head (fallback 120 BPM).
        FixedPlayHead head;
        head.bpm = 90.0;
        p.setPlayHead (&head);
        renderProc (p, {}, 256, 256);
        check (std::abs (p.getHostBpm() - 90.0) < 1e-9 && std::abs (p.getDelayTimeMs() - 2000.0 / 3.0) < 1e-3, "host at 90 BPM: the default 1/4 runs at 667 ms",
               juce::String (p.getDelayTimeMs(), 2) + " ms");
        head.bpm = 124.0;   // the owner's session: the delay read 484 ms
        renderProc (p, {}, 256, 256);
        check (std::abs (p.getDelayTimeMs() - 60000.0 / 124.0) < 1e-3 && juce::roundToInt (p.getDelayTimeMs()) == 484, "host at 124 BPM: 1/4 = 484 ms",
               juce::String (p.getDelayTimeMs(), 2) + " ms");
        head.bpm = {};
        renderProc (p, {}, 256, 256);
        check (std::abs (p.getHostBpm() - 120.0) < 1e-9 && std::abs (p.getDelayTimeMs() - 500.0) < 1e-3, "host without tempo: 120 BPM, 1/4 = 500 ms");
        head.bpm = 120.0;
        head.playing = false;

        // Tails continue after the notes and with the transport stopped.
        auto noteTail = [&] (bool fxOn)
        {
            setParam (p, params::id::revOn, fxOn ? 1.0f : 0.0f);
            setParam (p, params::id::dlyOn, fxOn ? 1.0f : 0.0f);
            renderProc (p, {}, 4800, 256);   // the 20 ms power crossfade completes before the note (spill-over otherwise)
            auto out = renderProc (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110) }, { 4800, juce::MidiMessage::noteOff (1, 60) } }, 48000 * 2, 256);
            return std::sqrt (energy (out, 48000, 48000 + 24000) / 48000.0);
        };
        const double dryTail = noteTail (false), wetTail = noteTail (true);
        check (wetTail > 1.0e-4 && dryTail < 1.0e-5, "tails ring after note-off with the transport stopped (1 s later, release 50 ms, default effects)",
               "RMS " + juce::String (juce::Decibels::gainToDecibels ((float) wetTail), 1) + " dBFS with effects, "
                   + juce::String (juce::Decibels::gainToDecibels ((float) dryTail + 1e-12f), 1) + " dBFS without");
        const double tail = p.getTailLengthSeconds();
        check (tail > baseTail + param (p, params::id::revLength) && tail < 120.0, "getTailLengthSeconds includes the reverb length and the echoes",
               juce::String (baseTail, 2) + " s -> " + juce::String (tail, 2) + " s");
        setParam (p, params::id::revOn, 0.0f);
        setParam (p, params::id::dlyOn, 0.0f);
        check (std::abs (p.getTailLengthSeconds() - baseTail) < 1e-9, "effects off: tail length back to the instrument's");
        renderProc (p, {}, 48000 * 12, 512);
        check (! p.isReverbRunning() && ! p.isDelayRunning(), "after switching off, the effects stop once their tail is gone");

        // Every effect parameter automated at random, random block sizes, notes playing.
        {
            juce::Random rnd (99);
            bool finite = true;
            float pk = 0.0f;
            juce::AudioBuffer<float> buf (2, 2048);
            for (int b = 0; b < (quick ? 300 : 1200); ++b)
            {
                for (auto* fxId : params::effectIds)
                    if (rnd.nextFloat() < 0.3f) p.apvts.getParameter (fxId)->setValueNotifyingHost (rnd.nextFloat());
                const int n = 1 + rnd.nextInt (2048);
                buf.setSize (2, n, false, false, true);
                juce::MidiBuffer midi;
                if (b % 7 == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 48 + rnd.nextInt (24), (juce::uint8) 100), rnd.nextInt (n));
                if (b % 11 == 0) midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
                p.processBlock (buf, midi);
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < n; ++i) { finite &= std::isfinite (buf.getSample (c, i)); pk = std::max (pk, std::abs (buf.getSample (c, i))); }
            }
            check (finite && pk < 4.0f, "processor: random automation of every effect parameter with notes and random blocks stays finite",
                   "peak " + juce::String (pk, 2));
            for (auto* fxId : params::effectIds) { auto* prm = p.apvts.getParameter (fxId); prm->setValueNotifyingHost (prm->getDefaultValue()); }
        }

        // Sample rates and a mono output.
        for (double sr : { 44100.0, 88200.0, 96000.0, 48000.0 })
        {
            p.releaseResources();
            p.setPlayConfigDetails (0, 2, sr, 333);
            p.prepareToPlay (sr, 333);
            setParam (p, params::id::revOn, 1.0f);
            setParam (p, params::id::dlyOn, 1.0f);
            auto out = renderProc (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) }, { 2000, juce::MidiMessage::noteOff (1, 60) } }, (int) sr, 333);
            check (allFinite (out) && peak (out, (size_t) (0.8 * sr)) > 1.0e-4f && peak (out) < 1.0f,
                   "processor at " + juce::String (sr / 1000.0, 1) + " kHz with both effects: finite, tail present");
        }
        p.releaseResources();
        p.setPlayConfigDetails (0, 1, 48000, 256);
        p.prepareToPlay (48000, 256);
        {
            auto out = renderProc (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) }, { 2000, juce::MidiMessage::noteOff (1, 60) } }, 48000, 256, 1);
            check (allFinite (out) && peak (out.l, 30000) > 1.0e-4f, "mono output with both effects: finite, tail present");
        }
        p.releaseResources();
        p.setPlayConfigDetails (0, 2, 48000, 256);
        p.prepareToPlay (48000, 256);

        // State round trip, old states, presets.
        setParam (p, params::id::revAlgo, 2.0f);
        setParam (p, params::id::revMix, 37.0f);
        setParam (p, params::id::revHQ, 1.0f);
        setParam (p, params::id::dlySync, 0.0f);
        setParam (p, params::id::dlyTimeMs, 420.0f);
        setParam (p, params::id::dlyMode, 0.0f);
        juce::MemoryBlock state;
        p.getStateInformation (state);
        {
            SwellKeysProcessor q;
            q.setStateInformation (state.getData(), (int) state.getSize());
            bool same = true;
            juce::String differs;
            for (auto* fxId : params::effectIds)
                if (std::abs (p.apvts.getParameter (fxId)->getValue() - q.apvts.getParameter (fxId)->getValue()) >= 1e-5f) { same = false; differs << fxId << " " << param (p, fxId) << "/" << param (q, fxId) << " "; }
            check (same && param (q, params::id::revOn) >= 0.5f && std::abs (param (q, params::id::dlyTimeMs) - 420.0f) < 0.05f,
                   "state round trip keeps every effect parameter", differs);
            // A project saved before the effects existed: no effect parameter in it -> switched off, the rest at defaults.
            auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
            for (auto* fxId : params::effectIds)
                if (auto* e = xml->getChildByAttribute ("id", fxId)) xml->removeChildElement (e, true);
            juce::MemoryBlock old;
            juce::AudioProcessor::copyXmlToBinary (*xml, old);
            q.setStateInformation (old.getData(), (int) old.getSize());   // over a state with both effects on
            check (param (q, params::id::revOn) < 0.5f && param (q, params::id::dlyOn) < 0.5f
                   && std::abs (param (q, params::id::revMix) - params::defaults::revMix) < 1e-3f,
                   "an older project without effect parameters restores them off (other effect parameters at their defaults)");
        }
        const auto key = p.saveUserPreset ("FX Test", {}, true);
        check (key.isNotEmpty(), "user preset saved with both effects on", p.getPresetError());
        setParam (p, params::id::revOn, 0.0f);
        setParam (p, params::id::revMix, 80.0f);
        setParam (p, params::id::dlyOn, 0.0f);
        check (p.isPresetModified(), "changing an effect marks the preset as edited");
        p.loadPreset (key);
        check (param (p, params::id::revOn) >= 0.5f && param (p, params::id::dlyOn) >= 0.5f && std::abs (param (p, params::id::revMix) - 37.0f) < 0.05f
               && std::lround (param (p, params::id::revAlgo)) == 2 && param (p, params::id::revHQ) >= 0.5f && std::lround (param (p, params::id::dlyMode)) == 0,
               "the user preset reloads its effect settings");
        p.loadPreset ("inst:" + id);
        bool reset = true;
        for (auto* fxId : params::effectIds)
        {
            auto* prm = p.apvts.getParameter (fxId);
            reset &= std::abs (prm->getValue() - prm->getDefaultValue()) < 1e-6f;
        }
        check (reset && param (p, params::id::revOn) >= 0.5f && param (p, params::id::dlyOn) >= 0.5f && ! p.isPresetModified(),
               "the instrument preset puts every effect back to its default (both on, owner's settings), not shown as edited");
        p.getPresets().remove (key);   // the shared user preset folder is used by later tests

        p.setPlayHead (nullptr);
        std::cout << "  (licence-locked silence with effects on: not tested here - swell::Licence has no lock hook for tests; "
                     "the locked path returns before the effects and clears their tails)" << std::endl;
    }
    paths::setSupportFolderOverride (savedSupport);
    paths::setLibraryRootOverride ({});
    base.deleteRecursively();

    if (libraryRoot.isDirectory())
    {
        // The real library: the first instrument, a fortissimo chord with both effects: no overload, finite.
        paths::setLibraryRootOverride (libraryRoot);
        {
            SwellKeysProcessor p;
            p.setPlayConfigDetails (0, 2, 48000, 512);
            p.prepareToPlay (48000, 512);
            waitUntil ([&] { return p.getLibrary().hasScanned() && p.getSelectedInstrumentId().isNotEmpty(); }, 60000);
            waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == p.getSelectedInstrumentId(); }, 60000);
            renderProc (p, {}, 512, 512);
            setParam (p, params::id::revOn, 1.0f);
            setParam (p, params::id::dlyOn, 1.0f);
            std::vector<std::pair<int, juce::MidiMessage>> ev;
            for (int k : { 48, 55, 60, 64, 67, 72 }) ev.push_back ({ 0, juce::MidiMessage::noteOn (1, k, (juce::uint8) 127) });
            ev.push_back ({ 48000, juce::MidiMessage::allNotesOff (1) });
            const auto out = renderProc (p, ev, 48000 * 3, 512);
            check (allFinite (out) && peak (out) < 1.0f && peak (out, 48000 * 2) > 1.0e-4f, "real instrument (" + p.getLoadedInstrumentId() + "), fortissimo chord with both effects",
                   "peak " + juce::String (juce::Decibels::gainToDecibels (peak (out)), 1) + " dBFS");
        }
        paths::setLibraryRootOverride ({});
    }
}

//==============================================================================
// The owner's effects on every preset that does not store its own (owner's rules: "reverb and delay on every preset we
// click, otherwise it sounds flat and dry", then his settings by ear: "modern, all presets in the same register; the user
// lowers it himself"), and projects older than the effects keep their sound.
bool effectsAtDefaults (SwellKeysProcessor& p, juce::String& differs)
{
    bool ok = true;
    for (auto* fxId : params::effectIds)
    {
        auto* prm = p.apvts.getParameter (fxId);
        if (std::abs (prm->getValue() - prm->getDefaultValue()) > 1.0e-6f) { ok = false; differs << fxId << "=" << param (p, fxId) << " "; }
    }
    return ok;
}

std::map<juce::String, float> effectValues (SwellKeysProcessor& p)   // normalised
{
    std::map<juce::String, float> v;
    for (auto* fxId : params::effectIds) v[fxId] = p.apvts.getParameter (fxId)->getValue();
    return v;
}

bool sameValues (const std::map<juce::String, float>& a, const std::map<juce::String, float>& b, juce::String& differs)
{
    bool ok = true;
    for (auto& [id, v] : a)
        if (auto it = b.find (id); it == b.end() || std::abs (it->second - v) > 1.0e-5f) { ok = false; differs << id << " "; }
    return ok;
}

juce::String fxSummary (SwellKeysProcessor& p)
{
    juce::String t;
    for (auto* fxId : params::effectIds) t << fxId << " " << p.apvts.getParameter (fxId)->getCurrentValueAsText() << ", ";
    return t.dropLastCharacters (2);
}

// A fresh processor on the instrument preset of 'id' (its default effects); 'mode': 0 effects switched off before any
// audio (bit-exact dry), 1 as loaded (both), 2 reverb only, 3 delay only. Offline, so a streamed sample never fades
// out on late disk data.
Stereo renderFresh (const juce::String& id, int mode, const std::vector<std::pair<int, juce::MidiMessage>>& ev, int total, juce::String& error)
{
    SwellKeysProcessor p;
    p.setNonRealtime (true);
    p.setPlayConfigDetails (0, 2, 48000, 512);
    p.prepareToPlay (48000, 512);
    waitUntil ([&] { return p.getLibrary().hasScanned(); }, 60000);
    p.loadPreset ("inst:" + id, false);
    if (! waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == id; }, 120000)) { error = "instrument not loaded: " + id; return Stereo(); }
    juce::String differs;
    if (! effectsAtDefaults (p, differs) || p.isPresetModified()) error = "instrument preset not at the default effects: " + differs;
    if (mode == 0 || mode == 3) setParam (p, params::id::revOn, 0.0f);
    if (mode == 0 || mode == 2) setParam (p, params::id::dlyOn, 0.0f);
    renderProc (p, {}, 512, 512);   // the audio thread takes the instrument
    return renderProc (p, ev, total, 512);
}

struct Levels
{
    // Energy the effects add (render with them - dry render) vs the dry energy of the note: over the note, and in the
    // 1 s after note-off (also vs the dry signal in that same second).
    double noteDb = 0, tailDb = 0, tailVsDryTailDb = 0, reverbNoteDb = 0, delayNoteDb = 0;
    float peakDry = 0, peakFx = 0;   // fortissimo 10-note chord
    juce::String error;
    juce::String text() const
    {
        auto dbfs = [] (float g) { return juce::String (juce::Decibels::gainToDecibels (g, -200.0f), 1); };
        return "added energy vs dry: " + juce::String (noteDb, 1) + " dB over the note (reverb alone " + juce::String (reverbNoteDb, 1)
               + ", delay alone " + juce::String (delayNoteDb, 1) + "), " + juce::String (tailDb, 1) + " dB in the 1 s after note-off ("
               + juce::String (tailVsDryTailDb, 1) + " dB vs the dry signal there); ff 10-note chord peak " + dbfs (peakDry) + " dBFS dry -> "
               + dbfs (peakFx) + " dBFS with the default effects";
    }
};

// The default effects measured on an instrument: a 4-note chord (velocity 100) held 2 s, then a fortissimo 10-note chord.
// "Added" = (render with the effects) - (dry render), sample by sample: the dry path stays at unity below 50 % mix,
// so the difference is exactly what the reverb and the delay add.
Levels measureDefaults (const juce::String& id)
{
    Levels L;
    const int sr = 48000, offAt = 2 * sr, total = offAt + sr;
    std::vector<std::pair<int, juce::MidiMessage>> chord;
    for (int k : { 48, 55, 60, 64 }) chord.push_back ({ 0, juce::MidiMessage::noteOn (1, k, (juce::uint8) 100) });
    for (int k : { 48, 55, 60, 64 }) chord.push_back ({ offAt, juce::MidiMessage::noteOff (1, k) });
    const auto dry = renderFresh (id, 0, chord, total, L.error);
    auto db = [] (double a, double b) { return 10.0 * std::log10 ((a + 1e-30) / (b + 1e-30)); };
    auto addedEnergy = [&] (const Stereo& with, size_t from, size_t to)
    {
        double e = 0.0;
        for (size_t i = from; i < std::min (to, with.size()); ++i)
        {
            const double dl = (double) with.l[i] - dry.l[i], dr = (double) with.r[i] - dry.r[i];
            e += dl * dl + dr * dr;
        }
        return e;
    };
    const auto both = renderFresh (id, 1, chord, total, L.error), rev = renderFresh (id, 2, chord, total, L.error), dly = renderFresh (id, 3, chord, total, L.error);
    for (auto* r : { &dry, &both, &rev, &dly })
        if (r->size() != (size_t) total && L.error.isEmpty()) L.error = "render failed";
    if (L.error.isNotEmpty()) return L;
    const double dryNote = energy (dry, 0, (size_t) offAt);
    L.noteDb = db (addedEnergy (both, 0, (size_t) offAt), dryNote);
    L.reverbNoteDb = db (addedEnergy (rev, 0, (size_t) offAt), dryNote);
    L.delayNoteDb = db (addedEnergy (dly, 0, (size_t) offAt), dryNote);
    L.tailDb = db (addedEnergy (both, (size_t) offAt, (size_t) total), dryNote);
    L.tailVsDryTailDb = db (addedEnergy (both, (size_t) offAt, (size_t) total), energy (dry, (size_t) offAt, (size_t) total));

    std::vector<std::pair<int, juce::MidiMessage>> ff;
    for (int k : { 36, 43, 48, 52, 55, 60, 64, 67, 72, 76 }) ff.push_back ({ 0, juce::MidiMessage::noteOn (1, k, (juce::uint8) 127) });
    ff.push_back ({ sr, juce::MidiMessage::allNotesOff (1) });
    const auto ffDry = renderFresh (id, 0, ff, 3 * sr, L.error), ffWet = renderFresh (id, 1, ff, 3 * sr, L.error);
    L.peakDry = peak (ffDry);
    L.peakFx = allFinite (ffWet) ? peak (ffWet) : 1.0e9f;
    return L;
}

// The owner's register ("modern, not soft; the user lowers it himself"): the space is clearly there over the note
// (more than the former light setting, which sat near -14 dB), the dry instrument stays in front (the added energy
// stays under the dry note), and the tail after note-off dies away instead of washing (well under the note).
bool inDefaultRegister (const Levels& L)
{
    return L.error.isEmpty() && L.noteDb > -13.0 && L.noteDb < -4.0 && L.tailDb < -12.0;
}

// Peak: below -1 dBFS. 'strict' (the instrument a first launch plays): always. Otherwise an instrument whose dry chord
// already reaches -1 dBFS (an instrument level, not the effects) passes when the effects add at most 0.5 dB to it.
bool peakOk (const Levels& L, bool strict)
{
    const float limit = juce::Decibels::decibelsToGain (-1.0f);
    if (L.peakFx < limit) return true;
    return ! strict && L.peakDry >= limit && L.peakFx <= L.peakDry * juce::Decibels::decibelsToGain (0.5f);
}

void testDefaultEffects (const juce::File& libraryRoot, bool quick)
{
    section ("Effects: the owner's reverb, delay and envelope on every preset that does not store its own");
    auto base = testTempFolder().getChildFile ("swellkeys-fx-defaults");
    base.deleteRecursively();
    auto lib = base.getChildFile ("Library");
    const juce::String id = "Keys/Tone", id2 = "Keys/Tone Two";
    bool written = writeTone (lib.getChildFile (id + "/Tone C4.wav"), 48, 1.5) && writeTone (lib.getChildFile (id + "/Tone C5.wav"), 60, 1.5)
                   && writeTone (lib.getChildFile (id2 + "/Two C4.wav"), 48, 1.5);
    // Library presets: one without effect values, one with its own effect section.
    written &= lib.getChildFile (id + "/Warm.skpreset").replaceWithText (
        R"({ "format": "swellkeys.preset", "formatVersion": 1, "name": "Warm", "instrument": { "id": "Keys/Tone" }, "parameters": { "release": 1.0 } })");
    written &= lib.getChildFile (id + "/Wide.skpreset").replaceWithText (
        R"({ "format": "swellkeys.preset", "formatVersion": 1, "name": "Wide", "instrument": { "id": "Keys/Tone" },)"
        R"( "parameters": { "release": 0.8, "envCurve": 1, "revOn": 1, "revAlgo": 0, "revMix": 30, "revLength": 0.9, "dlyOn": 0, "dlyMix": 35 } })");
    check (written, "synthetic library written (2 instruments, 2 library presets: one without effect values, one with)");
    const auto savedSupport = paths::supportFolder();
    paths::setSupportFolderOverride (base.getChildFile ("Support"));
    paths::setLibraryRootOverride (lib);
    {
        // The defaults themselves.
        {
            SwellKeysProcessor fresh;
            juce::String differs;
            auto text = [&] (const char* pid) { return fresh.apvts.getParameter (pid)->getCurrentValueAsText(); };
            auto is = [&] (const char* pid, float v) { return std::abs (param (fresh, pid) - v) <= 1e-5f * std::max (1.0f, std::abs (v)); };
            // The owner's settings (FL Studio screenshot), value and text as shown on the knobs.
            const bool reverb = param (fresh, params::id::revOn) >= 0.5f && text (params::id::revAlgo) == "Ambient" && is (params::id::revMix, 25)
                                && is (params::id::revLength, 3.27f) && text (params::id::revLength) == "3.27 s" && is (params::id::revSize, 70)
                                && is (params::id::revPredelay, 15) && text (params::id::revPredelay) == "15 ms" && is (params::id::revTone, 60)
                                && is (params::id::revDamping, 50) && is (params::id::revWidth, 100) && param (fresh, params::id::revHQ) >= 0.5f;
            const bool delay = param (fresh, params::id::dlyOn) >= 0.5f && text (params::id::dlyMode) == "Ping-Pong" && param (fresh, params::id::dlySync) >= 0.5f
                               && text (params::id::dlyDivision) == "1/4" && is (params::id::dlyMix, 10) && is (params::id::dlyFeedback, 20)
                               && is (params::id::dlyWidth, 80) && is (params::id::dlyLowCut, 250) && text (params::id::dlyLowCut) == "250 Hz"
                               && is (params::id::dlyHighCut, 4500) && text (params::id::dlyHighCut) == "4.50 kHz" && is (params::id::dlyTimeMs, 375);
            check (reverb && delay && effectsAtDefaults (fresh, differs),
                   "new instance, before any preset: reverb Ambient 25 %, 3.27 s, size 70 %, HQ; delay Ping-Pong 1/4, mix 10 %, feedback 20 %",
                   fxSummary (fresh));
            const bool envelope = is (params::id::attack, 0) && is (params::id::decay, 2) && text (params::id::decay) == "2.00 s" && is (params::id::sustain, 100)
                                  && is (params::id::release, 0.45f) && text (params::id::release) == "450 ms" && text (params::id::envCurve) == "Linear";
            const bool playing = is (params::id::velocitySens, 85) && is (params::id::transpose, 0) && is (params::id::fineTune, 0)
                                 && is (params::id::pitchBendRange, 2) && text (params::id::polyphony) == "128";
            check (envelope && playing, "new instance: envelope 0 ms / 2.00 s / 100 % / 450 ms, curve Linear; velocity 85 %, transpose 0, fine 0, bend 2, 128 voices",
                   text (params::id::attack) + " " + text (params::id::decay) + " " + text (params::id::sustain) + " " + text (params::id::release) + " "
                       + text (params::id::envCurve));

            // CPU of the defaults (HQ reverb + delay) per 512-sample block at 48 kHz: best of 5 runs (other processes).
            const auto settings = fresh.currentFxSettings (120.0);
            const double sr = 48000.0, realTimeUs = 1.0e6 * 512.0 / sr;
            double best = 1.0e9;
            for (int run = 0; run < 5; ++run)
            {
                EffectsChain chain;
                chain.prepare (sr);
                auto in512 = noise (sr, 512.0 / sr, 0.3f, run + 1);
                Stereo buf = in512;
                for (int i = 0; i < 50; ++i) { buf = in512; chain.process (buf.l.data(), buf.r.data(), 512, settings); }
                const auto t0 = juce::Time::getHighResolutionTicks();
                for (int i = 0; i < 400; ++i) { buf = in512; chain.process (buf.l.data(), buf.r.data(), 512, settings); }
                best = std::min (best, juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1.0e6 / 400.0);
            }
            check (settings.reverbOn && settings.delayOn && settings.reverb.hq == params::defaults::revHQ && best < 0.01 * realTimeUs,
                   "default effects (Ambient HQ reverb + delay) cost under 1 % of a 512-sample block at 48 kHz",
                   juce::String (best, 1) + " us per block (" + juce::String (100.0 * best / realTimeUs, 2) + " %), HQ " + (settings.reverb.hq ? "on" : "off"));
        }

        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 256);
        p.prepareToPlay (48000, 256);
        // First launch: the first preset of the library, with the default effects, not edited.
        check (waitUntil ([&] { return p.getLibrary().hasScanned() && p.getCurrentPresetKey().isNotEmpty(); }, 30000), "first launch: a preset is loaded");
        juce::String differs;
        check (effectsAtDefaults (p, differs) && param (p, params::id::revOn) >= 0.5f && param (p, params::id::dlyOn) >= 0.5f && ! p.isPresetModified(),
               "first launch (" + p.getCurrentPresetKey() + "): the default reverb and delay on, not shown as edited", differs);
        auto& pm = p.getPresets();

        // Every instrument preset.
        int instPresets = 0;
        bool allDefault = true;
        juce::String bad;
        juce::StringArray instKeys;
        for (auto& info : pm.all()) if (info.source == PresetSource::instrument) instKeys.add (info.key);
        for (auto& key : instKeys)
        {
            ++instPresets;
            setParam (p, params::id::revOn, 0.0f);   // whatever was there before
            setParam (p, params::id::dlyMix, 50.0f);
            differs.clear();
            setParam (p, params::id::envCurve, 1.0f);
            const bool ok = p.loadPreset (key, false) && effectsAtDefaults (p, differs) && param (p, params::id::revOn) >= 0.5f
                            && param (p, params::id::dlyOn) >= 0.5f && param (p, params::id::envCurve) < 0.5f && ! p.isPresetModified();
            if (! ok) { allDefault = false; bad << key << ": " << differs << " "; }
        }
        check (instPresets == (int) p.getLibrary().model()->instruments.size() && instPresets > 0 && allDefault,
               "every instrument preset (" + juce::String (instPresets) + ") loads the owner's reverb, delay and Linear envelope, not edited", bad);
        // Edited, then Reset Preset: back to the defaults.
        setParam (p, params::id::revMix, 60.0f);
        setParam (p, params::id::dlyOn, 0.0f);
        setParam (p, params::id::envCurve, 1.0f);
        setParam (p, params::id::release, 2.0f);
        const bool edited = p.isPresetModified();
        p.resetPreset();
        differs.clear();
        check (edited && effectsAtDefaults (p, differs) && param (p, params::id::dlyOn) >= 0.5f && param (p, params::id::envCurve) < 0.5f
               && std::abs (param (p, params::id::release) - params::defaults::release) < 1e-4f && ! p.isPresetModified(),
               "effects / envelope changed = edited; Reset Preset returns to the owner's defaults (Linear curve, 450 ms)", differs);

        // Library presets.
        juce::String plainKey, ownKey;
        for (auto& info : pm.all())
            if (info.source == PresetSource::library) (info.name == "Warm" ? plainKey : ownKey) = info.key;
        differs.clear();
        check (plainKey.isNotEmpty() && p.loadPreset (plainKey, false) && effectsAtDefaults (p, differs) && param (p, params::id::revOn) >= 0.5f
               && std::abs (param (p, params::id::release) - 1.0f) < 1e-3f && param (p, params::id::envCurve) < 0.5f && ! p.isPresetModified(),
               "library preset without effect / curve values: its own values + the default reverb, delay and Linear curve", differs);
        check (ownKey.isNotEmpty() && p.loadPreset (ownKey, false) && param (p, params::id::revOn) >= 0.5f && std::lround (param (p, params::id::revAlgo)) == 0
               && std::abs (param (p, params::id::revMix) - 30.0f) < 0.05f && std::abs (param (p, params::id::revLength) - 0.9f) < 1e-3f
               && param (p, params::id::dlyOn) < 0.5f && std::abs (param (p, params::id::dlyMix) - 35.0f) < 0.05f && param (p, params::id::envCurve) >= 0.5f
               && std::abs (param (p, params::id::revPredelay) - params::defaults::revPredelay) < 1e-3f && ! p.isPresetModified(),
               "library preset with its own effect section and curve: exactly its values (delay off, Exponential as stored), the others at their defaults",
               fxSummary (p));

        // User preset written before the effects existed (no rev* / dly* in the file).
        PresetData oldUser;
        oldUser.name = "Old User";
        oldUser.instrumentId = id2;
        oldUser.parameters = { { params::id::attack, 0.1f }, { params::id::release, 0.7f } };
        const auto oldKey = pm.saveNew (oldUser);
        differs.clear();
        check (oldKey.isNotEmpty() && p.loadPreset (oldKey, false) && effectsAtDefaults (p, differs) && param (p, params::id::revOn) >= 0.5f
               && std::abs (param (p, params::id::attack) - 0.1f) < 1e-3f && ! p.isPresetModified(),
               "user preset saved before the effects existed: the default reverb and delay", differs);

        // User preset saved with both effects off: stays off.
        p.loadPreset ("inst:" + id, false);
        setParam (p, params::id::revOn, 0.0f);
        setParam (p, params::id::dlyOn, 0.0f);
        const auto offKey = p.saveUserPreset ("FX Off", {}, true);
        p.loadPreset ("inst:" + id2, false);
        const bool onBetween = param (p, params::id::revOn) >= 0.5f;
        check (offKey.isNotEmpty() && onBetween && p.loadPreset (offKey, false) && param (p, params::id::revOn) < 0.5f && param (p, params::id::dlyOn) < 0.5f
               && ! p.isPresetModified(), "user preset saved with the effects off reloads with them off", p.getPresetError());
        setParam (p, params::id::revOn, 1.0f);
        p.resetPreset();
        check (param (p, params::id::revOn) < 0.5f && ! p.isPresetModified(), "and its Reset Preset keeps them off");

        // User preset with its own effect settings: exactly those.
        p.loadPreset ("inst:" + id, false);
        setParam (p, params::id::revAlgo, 3.0f);
        setParam (p, params::id::revMix, 33.0f);
        setParam (p, params::id::revLength, 3.1f);
        setParam (p, params::id::revHQ, 0.0f);
        setParam (p, params::id::dlyFeedback, 41.0f);
        setParam (p, params::id::dlyMode, 1.0f);
        setParam (p, params::id::dlyLowCut, 90.0f);
        const auto custom = effectValues (p);
        const auto customKey = p.saveUserPreset ("FX Custom", {}, true);
        p.loadPreset (oldKey, false);
        differs.clear();
        check (customKey.isNotEmpty() && p.loadPreset (customKey, false) && sameValues (custom, effectValues (p), differs) && ! p.isPresetModified(),
               "user preset with custom effect settings reloads exactly them", differs);

        // DAW projects.
        juce::MemoryBlock withFx;
        p.getStateInformation (withFx);   // FX Custom: custom effects, both on
        {
            SwellKeysProcessor q;
            q.setStateInformation (withFx.getData(), (int) withFx.getSize());
            differs.clear();
            check (sameValues (custom, effectValues (q), differs) && ! q.isPresetModified(), "project with effect values: restores exactly them", differs);
        }
        p.loadPreset (offKey, false);
        juce::MemoryBlock withFxOff;
        p.getStateInformation (withFxOff);
        {
            SwellKeysProcessor q;
            q.setStateInformation (withFxOff.getData(), (int) withFxOff.getSize());
            check (param (q, params::id::revOn) < 0.5f && param (q, params::id::dlyOn) < 0.5f && ! q.isPresetModified(),
                   "project saved with the effects off: restores them off");
        }
        // Projects saved before the effects existed (state v2 of phase 3 and v1 of phase 2): no rev* / dly* anywhere, and
        // the envelope curve at the default of those builds (Exponential), in the state and in the preset snapshot.
        auto withoutEffects = [] (const juce::MemoryBlock& st, int version)
        {
            auto xml = juce::AudioProcessor::getXmlFromBinary (st.getData(), (int) st.getSize());
            for (auto* fxId : params::effectIds)
                while (auto* e = xml->getChildByAttribute ("id", fxId)) xml->removeChildElement (e, true);
            if (auto* e = xml->getChildByAttribute ("id", params::id::envCurve)) e->setAttribute ("value", 1.0);
            auto snap = juce::JSON::parse (xml->getStringAttribute ("presetSnapshot"));
            if (auto* o = snap.getDynamicObject())
            {
                for (auto* fxId : params::effectIds) o->removeProperty (fxId);
                o->setProperty (params::id::envCurve, 1.0);
            }
            xml->setAttribute ("presetSnapshot", juce::JSON::toString (snap, true));
            xml->setAttribute ("stateFormatVersion", version);
            if (version < 2)
                for (auto* a : { "presetKey", "presetName", "presetFile", "presetSnapshot" }) xml->removeAttribute (a);
            juce::MemoryBlock mb;
            juce::AudioProcessor::copyXmlToBinary (*xml, mb);
            return mb;
        };
        p.loadPreset (oldKey, false);   // an untouched preset: the old project is "not edited"
        juce::MemoryBlock plain;
        p.getStateInformation (plain);
        {
            const auto old2 = withoutEffects (plain, 2);
            SwellKeysProcessor q;
            q.loadPreset ("inst:" + id, false);   // an instance with the default effects on, then the project
            q.setStateInformation (old2.getData(), (int) old2.getSize());
            const bool off = param (q, params::id::revOn) < 0.5f && param (q, params::id::dlyOn) < 0.5f;
            check (off && std::abs (param (q, params::id::attack) - 0.1f) < 1e-3f && param (q, params::id::envCurve) >= 0.5f
                   && q.getCurrentPresetKey() == oldKey && ! q.isPresetModified(),
                   "project (v2) saved before the effects existed: effects off (the mix keeps its sound), its parameters (Exponential curve), not edited",
                   fxSummary (q));
            q.resetPreset();
            check (param (q, params::id::revOn) < 0.5f && param (q, params::id::dlyOn) < 0.5f && param (q, params::id::envCurve) >= 0.5f
                   && ! q.isPresetModified(), "its Reset Preset keeps the effects off and the Exponential curve (what that preset applied then)");
            q.loadPreset (oldKey, false);
            check (param (q, params::id::revOn) >= 0.5f && param (q, params::id::dlyOn) >= 0.5f, "clicking the preset again gives the default effects");
        }
        {
            // The same old project, opened and saved again by a build that had the effects with other defaults: the
            // effect parameters are in the state (off, other settings), the preset snapshot still has none of them.
            const std::vector<std::pair<const char*, float>> stored { { params::id::revOn, 0.0f }, { params::id::dlyOn, 0.0f },
                                                                       { params::id::revMix, 25.0f }, { params::id::revLength, 2.2f },
                                                                       { params::id::revHQ, 0.0f }, { params::id::dlyFeedback, 30.0f },
                                                                       { params::id::dlyMix, 20.0f } };
            auto xml = juce::AudioProcessor::getXmlFromBinary (plain.getData(), (int) plain.getSize());
            auto snap = juce::JSON::parse (xml->getStringAttribute ("presetSnapshot"));
            if (auto* o = snap.getDynamicObject())
            {
                for (auto* fxId : params::effectIds) o->removeProperty (fxId);
                o->setProperty (params::id::envCurve, 1.0);   // that build's default curve, in the snapshot and the state
            }
            xml->setAttribute ("presetSnapshot", juce::JSON::toString (snap, true));
            if (auto* e = xml->getChildByAttribute ("id", params::id::envCurve)) e->setAttribute ("value", 1.0);
            bool allThere = true;
            for (auto& [fxId, v] : stored)
            {
                auto* e = xml->getChildByAttribute ("id", fxId);
                allThere &= e != nullptr;
                if (e != nullptr) e->setAttribute ("value", (double) v);
            }
            juce::MemoryBlock resaved;
            juce::AudioProcessor::copyXmlToBinary (*xml, resaved);
            SwellKeysProcessor q;
            q.loadPreset ("inst:" + id, false);
            q.setStateInformation (resaved.getData(), (int) resaved.getSize());
            auto asStored = [&]
            {
                bool same = true;
                for (auto& [fxId, v] : stored) same &= std::abs (param (q, fxId) - v) < 1e-3f;
                return same;
            };
            check (allThere && asStored() && param (q, params::id::envCurve) >= 0.5f && ! q.isPresetModified(),
                   "project re-saved by an earlier effects build (effect values stored, none in the snapshot): its values, not edited", fxSummary (q));
            q.resetPreset();
            check (asStored() && param (q, params::id::envCurve) >= 0.5f && ! q.isPresetModified(),
                   "its Reset Preset changes no effect setting, keeps them off and the Exponential curve", fxSummary (q));
        }
        {
            p.loadPreset ("inst:" + id2, false);
            juce::MemoryBlock st;
            p.getStateInformation (st);
            const auto old1 = withoutEffects (st, 1);
            SwellKeysProcessor q;
            q.loadPreset ("inst:" + id, false);
            q.setStateInformation (old1.getData(), (int) old1.getSize());
            check (param (q, params::id::revOn) < 0.5f && param (q, params::id::dlyOn) < 0.5f && param (q, params::id::envCurve) >= 0.5f
                   && q.getCurrentPresetKey() == "inst:" + id2 && ! q.isPresetModified(),
                   "project (v1, phase 2): effects off, its Exponential curve, instrument preset, not edited", fxSummary (q));
            q.resetPreset();
            check (param (q, params::id::envCurve) >= 0.5f && param (q, params::id::revOn) < 0.5f && ! q.isPresetModified(),
                   "its Reset Preset keeps the Exponential curve (the instrument preset's default then) and the effects off");
            q.loadPreset ("inst:" + id2, false);
            check (param (q, params::id::envCurve) < 0.5f && param (q, params::id::revOn) >= 0.5f, "clicking its preset again gives the Linear curve and the effects");
        }
        {
            // Guard: a state without envCurve at all (never written by any build: every state stores every parameter) keeps
            // the curve of the builds before the owner's defaults, not the new one.
            p.loadPreset ("inst:" + id2, false);
            juce::MemoryBlock st;
            p.getStateInformation (st);
            auto xml = juce::AudioProcessor::getXmlFromBinary (st.getData(), (int) st.getSize());
            while (auto* e = xml->getChildByAttribute ("id", params::id::envCurve)) xml->removeChildElement (e, true);
            auto snap = juce::JSON::parse (xml->getStringAttribute ("presetSnapshot"));
            if (auto* o = snap.getDynamicObject()) o->removeProperty (params::id::envCurve);
            xml->setAttribute ("presetSnapshot", juce::JSON::toString (snap, true));
            juce::MemoryBlock noCurve;
            juce::AudioProcessor::copyXmlToBinary (*xml, noCurve);
            SwellKeysProcessor q;
            q.setStateInformation (noCurve.getData(), (int) noCurve.getSize());
            check (param (q, params::id::envCurve) >= 0.5f && param (q, params::id::revOn) >= 0.5f && ! q.isPresetModified(),
                   "state without envCurve: Exponential (its old sound), its effects as stored, not edited");
        }

        // How present: measured on a synthetic instrument (the real library below when given).
        const auto L = measureDefaults (id);
        check (inDefaultRegister (L) && L.peakFx <= L.peakDry * juce::Decibels::decibelsToGain (1.0f), "default effects on the synthetic tone (" + id + ")",
               L.error.isNotEmpty() ? L.error : L.text());

        p.getPresets().remove (oldKey);
        p.getPresets().remove (offKey);
        p.getPresets().remove (customKey);
    }
    paths::setSupportFolderOverride (savedSupport);
    paths::setLibraryRootOverride ({});
    base.deleteRecursively();

    if (libraryRoot.isDirectory())
    {
        // Real instruments: the first-launch instrument, then (full run) the first instrument of every category.
        paths::setLibraryRootOverride (libraryRoot);
        juce::StringArray ids;
        {
            SwellKeysProcessor p;
            waitUntil ([&] { return p.getLibrary().hasScanned() && p.getSelectedInstrumentId().isNotEmpty(); }, 60000);
            ids.add (p.getSelectedInstrumentId());
            if (! quick)
            {
                auto m = p.getLibrary().model();
                for (auto& c : m->categories)
                    if (! c.instruments.empty()) ids.addIfNotAlreadyThere (m->instruments[(size_t) c.instruments.front()].id);
            }
        }
        double lowest = 1.0e9, highest = -1.0e9;
        for (int i = 0; i < ids.size(); ++i)
        {
            const auto& rid = ids[i];
            if (rid.isEmpty()) { check (false, "real library: no first-launch instrument"); continue; }
            const auto L = measureDefaults (rid);
            const bool strict = i == 0;
            const float limit = juce::Decibels::decibelsToGain (-1.0f);
            check (inDefaultRegister (L) && peakOk (L, strict), "default effects on a real instrument (" + rid + (strict ? ", first launch" : "") + ")",
                   (L.error.isNotEmpty() ? L.error : L.text())
                       + (L.peakDry >= limit ? juce::String (" - the DRY chord already reaches -1 dBFS: instrument level, not the effects") : juce::String()));
            if (L.error.isEmpty()) { lowest = std::min (lowest, L.noteDb); highest = std::max (highest, L.noteDb); }
        }
        // "All presets in the same register": the space the defaults add over the note differs little between instruments.
        if (ids.size() > 1)
            check (highest - lowest < 3.0, "every measured instrument in the same register (added energy over the note within 3 dB)",
                   juce::String (lowest, 1) + " .. " + juce::String (highest, 1) + " dB over " + juce::String (ids.size()) + " instruments");
        paths::setLibraryRootOverride ({});
    }
}
}

void runFxTests (const juce::File& libraryRoot, bool quick)
{
    testBypassAndMix();
    testReverbImpulses();
    testReverbControls();
    testDelay();
    testChainDynamics();
    testGlidesAndIdleSwitch();
    testProcessor (libraryRoot, quick);
    testDefaultEffects (libraryRoot, quick);
}
