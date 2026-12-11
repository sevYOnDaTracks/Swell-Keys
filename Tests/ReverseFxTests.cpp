// Swell Keys - phase 5 tests, package B: Tempo Reverse FX (B1-B12). Documentation/PHASE5_DESIGN.md §8.
// Owned by package B. Test helpers are copied into the anonymous namespace of this file (no shared test code).
//
// Most tests drive the engine through EffectsChain (the real call pattern: beginBlock once per host block, then
// 32-sample sub-blocks) with every other effect off, and a synthetic transport. An "index-coded ramp" input
// (x(i) = i / 2^18, exact in float) lets a test decode, for every output sample, which input sample it came from, so
// boundaries and the reversed order are checked exactly (0 samples, 0 error). The processor tests use a synthetic
// library written to a temporary folder; the real library (when given) is only read.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "Engine/Effects/EffectsChain.h"
#include "Engine/Effects/OutputLimiter.h"
#include "Engine/Effects/TempoReverseEngine.h"
#include "Engine/ReverseEngine/ReverseTypes.h"
#include "Utilities/AppPaths.h"
#include "TestCommon.h"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <numeric>

using namespace swellkeys;
using namespace swellkeys::fx;

// These tests check exact sample values on purpose (index-coded ramps, digital silence): == on floats is intended.
#if defined (__clang__)
 #pragma clang diagnostic ignored "-Wfloat-equal"
#endif

namespace
{
using int64 = juce::int64;

//==============================================================================
// Signals.
struct Stereo
{
    std::vector<float> l, r;
    explicit Stereo (size_t n = 0) : l (n, 0.0f), r (n, 0.0f) {}
    size_t size() const { return l.size(); }
    int64 len() const { return (int64) l.size(); }
};

constexpr float kRampScale = 1.0f / 262144.0f;   // 2^-18: i * scale is exact for i < 2^24
float rampAt (int64 i) { return (float) i * kRampScale; }

Stereo ramp (double sr, double seconds)
{
    Stereo s ((size_t) (sr * seconds));
    for (size_t i = 0; i < s.size(); ++i) { s.l[i] = rampAt ((int64) i); s.r[i] = -s.l[i]; }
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

// Noise bursts separated by digital silence (the engine goes idle in the gaps). 'floor' fills the gaps instead (a tiny
// non-zero value keeps the engine from going idle, for an idle-versus-running comparison).
Stereo bursts (double sr, double seconds, int seed, float floorValue = 0.0f)
{
    auto s = noise (sr, seconds, 0.4f, seed);
    const double on[][2] { { 0.10, 0.70 }, { 2.20, 2.60 }, { 3.15, 3.30 }, { 4.90, 5.60 } };
    for (size_t i = 0; i < s.size(); ++i)
    {
        const double ts = (double) i / sr;
        bool audible = false;
        for (auto& iv : on) audible = audible || (ts >= iv[0] && ts < iv[1]);
        if (! audible) { s.l[i] = (i & 1) ? floorValue : -floorValue; s.r[i] = s.l[i]; }
    }
    return s;
}

bool allFinite (const Stereo& s)
{
    for (size_t i = 0; i < s.size(); ++i) if (! std::isfinite (s.l[i]) || ! std::isfinite (s.r[i])) return false;
    return true;
}

float peak (const Stereo& s, int64 from = 0, int64 to = -1)
{
    float p = 0.0f;
    const auto end = to < 0 ? s.len() : std::min (to, s.len());
    for (auto i = std::max<int64> (0, from); i < end; ++i) p = std::max ({ p, std::abs (s.l[(size_t) i]), std::abs (s.r[(size_t) i]) });
    return p;
}

double energy (const Stereo& s, int64 from, int64 to)
{
    double e = 0.0;
    for (auto i = std::max<int64> (0, from); i < std::min (to, s.len()); ++i) e += (double) s.l[(size_t) i] * s.l[(size_t) i] + (double) s.r[(size_t) i] * s.r[(size_t) i];
    return e;
}

double rmsDb (const Stereo& s, int64 from, int64 to)
{
    const double n = (double) std::max<int64> (1, std::min (to, s.len()) - from) * 2.0;
    return 10.0 * std::log10 (energy (s, from, to) / n + 1.0e-30);
}

float maxStep (const Stereo& s, int64 from = 1, int64 to = -1)
{
    float m = 0.0f;
    const auto end = to < 0 ? s.len() : std::min (to, s.len());
    for (auto i = std::max<int64> (1, from); i < end; ++i)
        m = std::max ({ m, std::abs (s.l[(size_t) i] - s.l[(size_t) i - 1]), std::abs (s.r[(size_t) i] - s.r[(size_t) i - 1]) });
    return m;
}

bool sameBits (const Stereo& a, const Stereo& b, int64 from, int64 to)
{
    if (to <= from) return true;
    const auto n = (size_t) (to - from) * sizeof (float);
    return std::memcmp (a.l.data() + from, b.l.data() + from, n) == 0 && std::memcmp (a.r.data() + from, b.r.data() + from, n) == 0;
}

// Samples in [from, to) that are not exactly the ramp reversed about boundary b: out(t) = x(2b - 1 - t).
// 'minSource' skips sources recorded while the 20 ms on-gate was still opening.
int64 reversedMismatches (const Stereo& out, int64 b, int64 from, int64 to, int64 minSource = 0, int64* firstBad = nullptr)
{
    int64 bad = 0;
    for (auto t = from; t < std::min (to, out.len()); ++t)
    {
        const auto src = 2 * b - 1 - t;
        if (src < minSource) continue;
        if (out.l[(size_t) t] != rampAt (src) || out.r[(size_t) t] != -rampAt (src))
        {
            if (bad == 0 && firstBad != nullptr) *firstBad = t;
            ++bad;
        }
    }
    return bad;
}

//==============================================================================
// Settings and transport.
TempoReverseSettings rfx (int division, bool sync, bool continuous, float mix, float xfadeMs, bool fadeIn = false, bool fadeOut = false)
{
    TempoReverseSettings s;
    s.on = true;
    s.division = division;
    s.sync = sync;
    s.continuous = continuous;
    s.mix = mix;
    s.crossfadeMs = xfadeMs;
    s.fadeIn = fadeIn;
    s.fadeOut = fadeOut;
    return s;
}

constexpr int kDiv32 = 0, kDiv16 = 1, kDiv8 = 2, kDiv4 = 3, kDiv1Bar = 5, kDiv4Bars = 7, kDivFree = 8;   // indexes into reverse::kFxDivisions

using TransportFn = std::function<TransportInfo (int64 pos)>;

TransportInfo songAt (double sr, double bpm, double ppq, int num = 4, int den = 4)
{
    TransportInfo t;
    t.playing = true;
    t.hasPpq = true;
    t.hostBpm = true;
    t.bpm = bpm;
    t.ppqAtBlockStart = ppq;
    const double barBeats = num * 4.0 / den;
    t.hasBarStart = true;
    t.barStartPpq = std::floor (ppq / barBeats) * barBeats;
    t.hasBarCount = true;
    t.barCount = (int64) std::floor (ppq / barBeats);
    t.hasTimeSig = true;
    t.timeSigNum = num;
    t.timeSigDen = den;
    juce::ignoreUnused (sr);
    return t;
}

TransportFn song (double sr, double bpm, double ppqStart, int num = 4, int den = 4)
{
    return [=] (int64 pos) { return songAt (sr, bpm, ppqStart + (double) pos * bpm / (60.0 * sr), num, den); };
}

TransportFn stoppedTransport()
{
    return [] (int64) { return TransportInfo(); };   // no host tempo: 120 BPM
}

struct Job
{
    std::function<TempoReverseSettings (int64)> settings;
    std::function<int (int64)> block;                 // host block size at that position (default 512)
    TransportFn transport;                            // default: stopped, no host tempo
    std::vector<int64> notes;                         // absolute note-on positions
    std::function<int (int64)> latency;               // reported latency (Grid Align), default 0
    std::function<void (int64 pos, int n, const EffectsChain&)> afterBlock;
    bool mono = false;
};

FxSettings only (const TempoReverseSettings& s)
{
    FxSettings f;
    f.reverbOn = false;
    f.delayOn = false;
    f.reverseReverbOn = false;
    f.tempoReverse = s;
    return f;
}

Stereo render (EffectsChain& chain, const Stereo& in, const Job& job)
{
    Stereo out = in;
    int64 pos = 0;
    std::vector<int> offsets;
    offsets.reserve (FxContext::kMaxNoteOns);
    while (pos < in.len())
    {
        const int want = job.block ? job.block (pos) : 512;
        const int n = (int) std::min<int64> (juce::jmax (1, want), in.len() - pos);
        FxContext ctx;
        ctx.transport = job.transport ? job.transport (pos) : TransportInfo();
        offsets.clear();
        for (auto nt : job.notes)
            if (nt >= pos && nt < pos + n && (int) offsets.size() < FxContext::kMaxNoteOns) offsets.push_back ((int) (nt - pos));
        ctx.noteOnOffsets = offsets.data();
        ctx.numNoteOns = (int) offsets.size();
        ctx.alignLatencySamples = job.latency ? job.latency (pos) : 0;
        chain.process (out.l.data() + pos, job.mono ? nullptr : out.r.data() + pos, n, only (job.settings (pos)), ctx);
        if (job.afterBlock) job.afterBlock (pos, n, chain);
        pos += n;
    }
    return out;
}

juce::String ms (double samples, double sr) { return juce::String (1000.0 * samples / sr, 2) + " ms"; }

//==============================================================================
// B1: off and asleep leave the buffer untouched; the engine falls asleep within 2 S + crossfade (+ the 20 ms gate).
void testOffAndSleep()
{
    section ("Tempo Reverse B1: off / asleep is bit-exact, sleeps within 2 segments + crossfade");
    const double sr = 48000.0;
    const auto in = noise (sr, 12.0, 0.5f, 3);
    {
        EffectsChain chain;
        chain.prepare (sr);
        Job job;
        job.settings = [] (int64) { auto s = rfx (kDiv4, true, true, 0.8f, 8.0f, true, true); s.on = false; return s; };
        job.transport = song (sr, 120.0, 0.0);
        const auto out = render (chain, in, job);
        check (sameBits (out, in, 0, in.len()) && ! chain.isTempoReverseRunning(), "off from the start: 12 s of noise byte-identical (memcmp), engine asleep");
    }

    for (int variant = 0; variant < 3; ++variant)
    {
        // 0: grid (playing), continuous; 1: stopped, free-running; 2: stopped, note-anchored with notes.
        EffectsChain chain;
        chain.prepare (sr);
        const double S = 0.5 * sr;   // 1/4 at 120 BPM
        const int64 X = (int64) std::lround (0.008 * sr), gate = (int64) std::lround (0.02 * sr);
        struct Interval { int64 on, off; };
        const std::vector<Interval> ons { { 48000, 86400 }, { 192000, 273600 }, { 360000, 374400 }, { 440000, 441000 } };
        auto isOn = [&] (int64 pos) { for (auto& iv : ons) if (pos >= iv.on && pos < iv.off) return true; return false; };
        Job job;
        job.block = [] (int64 pos) { return pos < 200000 ? 512 : 300; };
        job.settings = [&] (int64 pos) { auto s = rfx (kDiv4, true, variant != 2, 0.6f, 8.0f, true, false); s.on = isOn (pos); return s; };
        job.transport = variant == 0 ? song (sr, 120.0, 0.0) : stoppedTransport();
        if (variant == 2) job.notes = { 50000, 60000, 200000, 365000 };
        std::vector<std::pair<int64, bool>> runningAtEnd;
        job.afterBlock = [&] (int64 pos, int n, const EffectsChain& c) { runningAtEnd.push_back ({ pos + n, c.isTempoReverseRunning() }); };
        const auto out = render (chain, in, job);

        bool ok = true;
        double worst = 0.0;
        juce::String detail;
        for (size_t k = 0; k < ons.size(); ++k)
        {
            const auto off = ons[k].off, nextOn = k + 1 < ons.size() ? ons[k + 1].on : in.len();
            int64 asleepAt = -1;
            for (auto& [end, run] : runningAtEnd)
                if (end > off && end <= nextOn && ! run) { asleepAt = end; break; }
            if (asleepAt < 0) { ok = false; detail << "interval " << (int) k << ": never asleep; "; continue; }
            const double delay = (double) (asleepAt - off);
            worst = std::max (worst, delay);
            // Bound: 2 segments + crossfade + gate + one host block of granularity.
            if (delay > 2.0 * S + (double) (X + gate) + 512.0) { ok = false; detail << "interval " << (int) k << " slept late; "; }
            if (! sameBits (out, in, asleepAt, nextOn)) { ok = false; detail << "interval " << (int) k << ": not bit-exact once asleep; "; }
        }
        static const char* names[] { "grid (playing)", "free-running (stopped)", "note-anchored (stopped)" };
        check (ok, juce::String ("toggled on/off 4 times, ") + names[variant] + ": asleep within 2 S + crossfade + gate after each switch-off, then byte-identical",
               detail + "slowest " + ms (worst, sr) + " after switch-off (2 S + X + gate = " + ms (2.0 * S + (double) (X + gate), sr) + ")");
    }
}

//==============================================================================
// B2: the grid is sample exact and the reversed order exact.
void testGridExact()
{
    section ("Tempo Reverse B2: grid boundaries and reversed order are exact (PPQ start 0.37, 1/4, 120 BPM)");
    for (double sr : { 48000.0, 44100.0 })
    {
        EffectsChain chain;
        chain.prepare (sr);
        const double spb = 60.0 * sr / 120.0;
        const auto in = ramp (sr, 3.0);
        Job job;
        job.settings = [] (int64) { return rfx (kDiv4, true, true, 1.0f, 1.0f); };
        job.transport = song (sr, 120.0, 0.37);
        const auto out = render (chain, in, job);
        const auto X = (int64) std::lround (0.001 * sr);
        const auto gateSamples = (int64) std::ceil (0.02 * sr) + 2;
        auto bk = [&] (int k) { return (int64) std::ceil (((double) k - 0.37) * spb - 1.0e-6); };
        int64 bad = 0, checked = 0, firstBad = -1;
        juce::String detail;
        for (int k = 1; k <= 4; ++k)
        {
            const auto b = bk (k), e = bk (k + 1);
            int64 fb = -1;
            const auto m = reversedMismatches (out, b, b + X, e, k == 1 ? gateSamples : 0, &fb);
            if (m > 0 && firstBad < 0) firstBad = fb;
            bad += m;
            checked += e - b - X;
            if (k >= 3)
            {
                // At the boundary sample itself the outgoing playback still sounds alone (the new one starts at gain 0).
                const auto prev = bk (k - 1);
                if (out.l[(size_t) b] != rampAt (2 * prev - 1 - b)) { ++bad; detail << "boundary " << k << " not on its sample; "; }
            }
        }
        // The first segment after the start was shorter (0.63 beat): its reversed playback ends, then the wet is silent.
        const auto first = bk (1), firstLen = first;
        const bool gapSilent = peak (out, first + firstLen + X, bk (2)) == 0.0f;
        check (bad == 0 && gapSilent,
               juce::String (sr / 1000.0, 1) + " kHz: boundaries at ceil((k - 0.37) * " + juce::String (spb, 0) + ") within 0 samples, wet(b_k + j) == x(b_k - 1 - j) exactly",
               juce::String (checked) + " samples checked, " + juce::String (bad) + " wrong" + (firstBad >= 0 ? " (first at " + juce::String (firstBad) + ")" : juce::String())
                   + "; b1 = " + juce::String (bk (1)) + ", b2 = " + juce::String (bk (2)) + "; silence after the short first segment: " + (gapSilent ? "yes" : "NO") + " " + detail);
    }
}

//==============================================================================
// Bar anchoring: 2 / 4 bar segments start on even / multiple-of-4 bars; note lengths restart at every bar.
void testBarAnchoring()
{
    section ("Tempo Reverse B2 (bars): 2-bar segments on even bars, bar-cut note lengths in 3/4, without bar count");
    const double sr = 48000.0;
    const int64 X = 48;
    {
        // 2 Bars, starting at ppq 4.37 (bar 1, odd): boundaries at ppq 8 (bar 2) and ppq 16 (bar 4).
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, 7.0);
        Job job;
        job.settings = [] (int64) { return rfx (6, true, true, 1.0f, 1.0f); };   // 2 Bars
        job.transport = song (sr, 120.0, 4.37);
        const auto out = render (chain, in, job);
        const int64 b1 = 87120, b2 = 279120;
        int64 bad = reversedMismatches (out, b1, b1 + X, b2, 1000);
        bad += reversedMismatches (out, b2, b2 + X, out.len());
        // Same without the host's bar count: the bar index comes from the bar start (ppq / 4).
        Job noCount = job;
        noCount.transport = [&] (int64 pos) { auto t = song (sr, 120.0, 4.37) (pos); t.hasBarCount = false; return t; };
        EffectsChain chain2;
        chain2.prepare (sr);
        const auto out2 = render (chain2, in, noCount);
        const bool same = sameBits (out, out2, 0, out.len());
        check (bad == 0 && same, "2 Bars from bar 1: the first full segment starts on bar 2 (ppq 8), the next on bar 4; same result without the host's bar count",
               juce::String (bad) + " wrong samples");
    }
    {
        // 1/2 in 3/4 from ppq 0: segments of 2 then 1 beat in every bar (the anchor is the bar start).
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, 4.0);
        Job job;
        job.settings = [] (int64) { return rfx (kDiv4 + 1, true, true, 1.0f, 1.0f); };   // 1/2
        job.transport = song (sr, 120.0, 0.0, 3, 4);
        const auto out = render (chain, in, job);
        const std::vector<int64> b { 0, 48000, 72000, 120000, 144000, 192000 };
        int64 bad = 0;
        for (size_t k = 1; k + 1 < b.size(); ++k) bad += reversedMismatches (out, b[k], b[k] + X, std::min (b[k + 1], b[k] + (b[k] - b[k - 1])), k == 1 ? 1000 : 0);
        // The 1-beat segment [48000, 72000) is reversed during [72000, 96000), then the wet stops until 120000.
        const bool gap = peak (out, 96000 + X, 120000) == 0.0f;
        check (bad == 0 && gap, "1/2 in 3/4: 2 + 1 beat per bar, each segment reversed exactly in the next; silence after the shorter one",
               juce::String (bad) + " wrong samples");
    }
}

//==============================================================================
// B3: the output does not depend on the host block size.
void testBlockSizes (bool quick)
{
    section ("Tempo Reverse B3: identical output for host blocks of 32, 77, 512 and 1024 samples");
    std::vector<double> rates { 44100.0, 48000.0, 96000.0, 192000.0 };
    for (double sr : rates)
    {
        struct Config { const char* name; std::function<TempoReverseSettings (int64)> settings; TransportFn transport; std::vector<int64> notes; bool align; };
        std::vector<Config> configs;
        configs.push_back ({ "grid 1/8, continuous, fades, mix 50 %", [] (int64) { return rfx (kDiv8, true, true, 0.5f, 8.0f, true, true); }, song (sr, 120.0, 0.37), {}, false });
        configs.push_back ({ "grid 1/4 at 97 BPM, notes only, mix 70 %", [] (int64) { return rfx (kDiv4, true, false, 0.7f, 5.0f, true, false); }, song (sr, 97.0, 0.0),
                             { (int64) (0.3 * sr), (int64) (1.1 * sr), (int64) (2.5 * sr) }, false });
        configs.push_back ({ "stopped, note-anchored", [] (int64) { return rfx (kDiv4, true, false, 0.5f, 8.0f, true, false); }, stoppedTransport(),
                             { (int64) (0.2 * sr), (int64) (0.9 * sr), (int64) (1.05 * sr), (int64) (2.7 * sr) }, false });
        configs.push_back ({ "stopped, Free 333 ms, fade out", [] (int64) { auto s = rfx (kDivFree, false, true, 0.5f, 20.0f, false, true); s.freeMs = 333.0f; return s; },
                             stoppedTransport(), {}, false });
        configs.push_back ({ "grid 1/4 + Grid Align", [] (int64) { auto s = rfx (kDiv4, true, true, 0.5f, 8.0f, true, false); s.align = true; return s; },
                             song (sr, 120.0, 0.0), {}, true });
        configs.push_back ({ "bursts + silences (idle), grid 1/4 continuous, fades", [] (int64) { return rfx (kDiv4, true, true, 0.5f, 8.0f, true, true); },
                             song (sr, 120.0, 0.37), {}, false });
        configs.push_back ({ "bursts + silences (idle), stopped, Free 700 ms continuous", [] (int64) { auto s = rfx (kDivFree, true, true, 0.5f, 8.0f, true, false); s.freeMs = 700.0f; return s; },
                             stoppedTransport(), {}, false });
        configs.push_back ({ "bursts + silences (idle), stopped, note-anchored", [] (int64) { return rfx (kDiv4, true, false, 0.5f, 8.0f, true, false); }, stoppedTransport(),
                             { (int64) (0.15 * sr), (int64) (1.5 * sr), (int64) (2.25 * sr), (int64) (5.0 * sr) }, false });
        const auto in = noise (sr, quick ? 3.0 : 4.0, 0.4f, 11);
        const auto gaps = bursts (sr, 6.0, 12);
        double worst = 0.0;
        juce::String worstWhat;
        bool finite = true;
        for (auto& c : configs)
        {
            Stereo reference;
            for (int block : { 512, 32, 77, 1024 })
            {
                EffectsChain chain;
                chain.prepare (sr);
                Job job;
                job.settings = c.settings;
                job.transport = c.transport;
                job.notes = c.notes;
                job.block = [block] (int64) { return block; };
                if (c.align) job.latency = [&] (int64) { return TempoReverseEngine::latencySamplesFor (c.settings (0), 120.0, 4, 4, sr); };
                const auto out = render (chain, juce::String (c.name).startsWith ("bursts") ? gaps : in, job);
                finite &= allFinite (out);
                if (block == 512) { reference = out; continue; }
                double d = 0.0;
                for (size_t i = 0; i < out.size(); ++i) d = std::max ({ d, (double) std::abs (out.l[i] - reference.l[i]), (double) std::abs (out.r[i] - reference.r[i]) });
                if (d > worst) { worst = d; worstWhat = juce::String (c.name) + ", block " + juce::String (block); }
            }
        }
        check (finite && worst <= 1.0e-6, juce::String (sr / 1000.0, 1) + " kHz: 8 configurations (3 with silences: idle) x 4 block sizes identical (1e-6)",
               "largest difference " + juce::String (worst, 9) + (worstWhat.isNotEmpty() ? " (" + worstWhat + ")" : juce::String()));
    }
}

//==============================================================================
// B4: Grid Align (latency compensation).
void testGridAlign()
{
    section ("Tempo Reverse B4: Grid Align reports one segment of latency and delays the dry path by exactly that");
    const double sr = 48000.0;
    auto s = rfx (kDiv4, true, true, 1.0f, 1.0f);
    s.align = true;
    const int L = TempoReverseEngine::latencySamplesFor (s, 120.0, 4, 4, sr);
    auto offS = s; offS.on = false;
    auto noAlign = s; noAlign.align = false;
    auto fourBars = s; fourBars.division = kDiv4Bars;
    auto oneBar = s; oneBar.division = kDiv1Bar;
    auto free4 = s; free4.division = kDivFree; free4.freeMs = 4000.0f;
    auto free4b = free4; free4b.freeMs = 4100.0f;
    const bool latencyRules = L == 24000 && TempoReverseEngine::latencySamplesFor (offS, 120.0, 4, 4, sr) == 0
                              && TempoReverseEngine::latencySamplesFor (noAlign, 120.0, 4, 4, sr) == 0
                              && TempoReverseEngine::latencySamplesFor (fourBars, 120.0, 4, 4, sr) == 0
                              && TempoReverseEngine::latencySamplesFor (oneBar, 60.0, 4, 4, sr) == 192000
                              && TempoReverseEngine::latencySamplesFor (s, 97.0, 4, 4, sr) == 29691
                              && TempoReverseEngine::latencySamplesFor (free4, 120.0, 4, 4, sr) == 192000
                              && TempoReverseEngine::latencySamplesFor (free4b, 120.0, 4, 4, sr) == 0;
    check (latencyRules, "latency = one segment when on + Grid Align + S <= 4 s (1/4 at 120: 24000; at 97 BPM: 29691; 1 bar at 60: 192000; Free 4 s), else 0",
           "1/4 at 120 BPM: " + juce::String (L) + " samples");

    // Wet: what is heard after the host's compensation (out(t + L)) over grid segment k is segment k reversed.
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, 3.0);
        Job job;
        job.settings = [&] (int64) { return s; };
        job.transport = song (sr, 120.0, 0.0);
        job.latency = [&] (int64) { return L; };
        const auto out = render (chain, in, job);
        const int64 X = 48;
        int64 bad = 0, checked = 0;
        for (int k = 1; k <= 4; ++k)
        {
            const int64 bk = 24000 * k;   // grid segment k = [bk, bk + 24000)
            for (int64 j = X; j < 24000; ++j)
            {
                const auto t = bk + j + L;
                if (t >= out.len()) break;
                ++checked;
                const auto src = bk + 24000 - 1 - j;
                if (out.l[(size_t) t] != rampAt (src) || out.r[(size_t) t] != -rampAt (src)) ++bad;
            }
        }
        check (bad == 0 && checked > 0, "mix 100 %: out(t + L) over grid segment k is the reversed input of segment k, exactly",
               juce::String (checked) + " samples, " + juce::String (bad) + " wrong");
    }
    // Dry: an impulse comes out exactly L later, nothing else (mix 0 %).
    {
        EffectsChain chain;
        chain.prepare (sr);
        Stereo in ((size_t) (sr * 1.5));
        in.l[5000] = in.r[5000] = 1.0f;
        auto dryOnly = s;
        dryOnly.mix = 0.0f;
        Job job;
        job.settings = [&] (int64) { return dryOnly; };
        job.transport = song (sr, 120.0, 0.0);
        job.latency = [&] (int64) { return L; };
        const auto out = render (chain, in, job);
        int nonZero = 0;
        for (size_t i = 0; i < out.size(); ++i) if (out.l[i] != 0.0f || out.r[i] != 0.0f) ++nonZero;
        check (nonZero == 1 && out.l[(size_t) (5000 + L)] == 1.0f && out.r[(size_t) (5000 + L)] == 1.0f, "dry impulse delayed by exactly L = 24000 samples (mix 0 %)",
               juce::String (nonZero) + " non-zero samples");
    }
    // Mix 50 %: dry (delayed) + wet, both at unity, exactly.
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, 2.5);
        auto half = s;
        half.mix = 0.5f;
        Job job;
        job.settings = [&] (int64) { return half; };
        job.transport = song (sr, 120.0, 0.0);
        job.latency = [&] (int64) { return L; };
        const auto out = render (chain, in, job);
        int64 bad = 0;
        for (int64 t = 48000 + 48; t < 72000; ++t)
            if (out.l[(size_t) t] != rampAt (t - L) + rampAt (2 * 48000 - 1 - t)) ++bad;
        check (bad == 0, "mix 50 %: out = x(t - L) + reversed segment, exactly", juce::String (bad) + " wrong");
    }
    // A change of the reported latency glides the dry delay over 20 ms (no discontinuity beyond the glide).
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = sine (sr, 3.0, 230.0, 0.5f);   // 12000 samples = 57.5 periods: the two delays are in antiphase
        auto dryOnly = s;
        dryOnly.mix = 0.0f;
        Job job;
        job.settings = [&] (int64) { return dryOnly; };
        job.transport = song (sr, 120.0, 0.0);
        job.latency = [&] (int64 pos) { return pos < 96000 ? L : 12000; };
        const auto out = render (chain, in, job);
        const float step = maxStep (out, 96000 - 10, 96000 + 2000);
        int64 bad = 0;
        for (int64 t = 96000 + 960 + 512; t < out.len(); ++t) if (out.l[(size_t) t] != in.l[(size_t) (t - 12000)]) ++bad;
        check (bad == 0 && step < 0.05f, "reported latency 24000 -> 12000: the dry delay glides in 20 ms, then is exactly 12000",
               "largest step " + juce::String (step, 4) + " (230 Hz sine at 0.5)");
    }
}

//==============================================================================
// Regression: Grid Align outside 30..300 BPM. The PPQ grid follows the host's real tempo, so the reported latency must
// be one grid segment at that tempo too (it used the 30..300 BPM clamp: reversed segments landed 0.4 s late at 25 BPM).
void testGridAlignExtremeTempo()
{
    section ("Tempo Reverse B4b: Grid Align at 25 and 320 BPM (latency = one grid segment at the host's real tempo)");
    const double sr = 48000.0;
    auto s = rfx (kDiv4, true, true, 1.0f, 1.0f);
    s.align = true;
    for (double bpm : { 25.0, 320.0 })
    {
        const int L = TempoReverseEngine::latencySamplesFor (s, bpm, 4, 4, sr);
        const auto S = (int64) std::llround (60.0 * sr / bpm);   // 1/4 at that tempo: 115200 at 25, 9000 at 320
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, (double) (5 * S) / sr);
        Job job;
        job.settings = [&] (int64) { return s; };
        job.transport = song (sr, bpm, 0.0);
        job.latency = [&] (int64) { return L; };
        const auto out = render (chain, in, job);
        const int64 X = 48;
        int64 bad = 0, checked = 0;
        for (int k = 1; k <= 3; ++k)
        {
            const int64 bk = S * k;   // grid segment k = [bk, bk + S)
            for (int64 j = X; j < S; ++j)
            {
                const auto t = bk + j + L;
                if (t >= out.len()) break;
                ++checked;
                const auto src = bk + S - 1 - j;
                if (out.l[(size_t) t] != rampAt (src) || out.r[(size_t) t] != -rampAt (src)) ++bad;
            }
        }
        check (L == S && bad == 0 && checked > 0,
               juce::String (bpm, 0) + " BPM, 1/4: latency = " + juce::String (S) + " samples and out(t + L) over grid segment k is segment k reversed, exactly",
               "latency " + juce::String (L) + ", " + juce::String (checked) + " samples, " + juce::String (bad) + " wrong");
    }
    // Stopped (free-running, G2) with Grid Align: the segments use the same tempo as the latency.
    {
        const double bpm = 25.0;
        const int L = TempoReverseEngine::latencySamplesFor (s, bpm, 4, 4, sr);
        check (std::abs (TempoReverseEngine::effectiveSegmentSeconds (s, bpm, 4, 4) * sr - (double) L) < 0.5
                   && std::abs (TempoReverseEngine::segmentSeconds (s, bpm, 4, 4) - 2.0) < 1.0e-9,
               "free-running with Grid Align: segment = the latency (2.4 s at 25 BPM); without Align the 30..300 BPM limit stays (2.0 s)");
    }
}

// Regression: the grid position is extrapolated within a block at the block-start tempo; the next block re-anchors it
// on the host PPQ. A re-anchor a few samples back across a boundary just crossed (below the 1/64-beat jump threshold)
// must not make a second boundary (a tiny segment, a 1-sample crossfade cutting the reversed segment: click, loss).
void testGridReanchorBackwards()
{
    section ("Tempo Reverse B6b: a small backward PPQ re-anchor across a boundary makes no second boundary");
    const double sr = 48000.0;
    const int64 B = 24000, cut = B + 100, back = 200;   // block ends 100 samples after the boundary; next PPQ 200 samples back
    auto transport = [&] (int64 pos) { return songAt (sr, 120.0, (double) (pos < cut ? pos : pos - back) / 24000.0); };
    auto blocks = [&] (int64 pos) { return pos < cut ? (int) juce::jmin<int64> (4096, cut - pos) : 4096; };
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, 2.0);
        Job job;
        job.settings = [] (int64) { return rfx (kDiv4, true, true, 1.0f, 8.0f); };
        job.transport = transport;
        job.block = blocks;
        const auto out = render (chain, in, job);
        // The reversed segment [0, B) plays from B: out(t) = x(2B - 1 - t), from past its 8 ms fade-in to its end B samples
        // later (the next boundary, per the re-anchored PPQ, is at 2B + back), sources recorded after the 20 ms on-gate.
        int64 firstBad = -1;
        const auto bad = reversedMismatches (out, B, B + 384, 2 * B, 960, &firstBad);
        check (bad == 0, "ramp: the reversed segment plays whole after the boundary (no second, tiny segment)",
               juce::String (bad) + " wrong samples" + (firstBad >= 0 ? ", first at " + juce::String (firstBad) : juce::String()));
    }
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = sine (sr, 2.0, 220.0, 0.5f);
        Job job;
        job.settings = [] (int64) { return rfx (kDiv4, true, true, 1.0f, 8.0f); };
        job.transport = transport;
        job.block = blocks;
        const auto out = render (chain, in, job);
        const float step = maxStep (out, B - 2000, B + 4000);
        check (allFinite (out) && step < 0.05f, "220 Hz sine at 0.5: no click around the re-anchored boundary", "largest step " + juce::String (step, 4));
    }
}

//==============================================================================
// B5: tempo change; B6: transport jump.
void testTempoAndJump()
{
    section ("Tempo Reverse B5/B6: tempo change at a block, transport jump back");
    const double sr = 48000.0;
    const int64 T0 = 96000;   // tempo 120 -> 90 here (ppq 4)
    auto tempoChange = [&] (int64 pos) { return pos < T0 ? songAt (sr, 120.0, (double) pos / 24000.0) : songAt (sr, 90.0, 4.0 + (double) (pos - T0) / 32000.0); };
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, 4.0);
        Job job;
        job.settings = [] (int64) { return rfx (kDiv4, true, true, 1.0f, 1.0f); };
        job.transport = tempoChange;
        const auto out = render (chain, in, job);
        const int64 X = 48;
        // Boundaries: 24000 k before, T0 + 32000 k after.
        int64 bad = reversedMismatches (out, 72000, 72000 + X, T0);
        bad += reversedMismatches (out, T0, T0 + X, T0 + 24000);       // plays the 24000-sample segment before T0
        const bool gap = peak (out, T0 + 24000 + X, T0 + 32000) == 0.0f; // then silent until the next boundary
        bad += reversedMismatches (out, T0 + 32000, T0 + 32000 + X, T0 + 64000);
        bad += reversedMismatches (out, T0 + 64000, T0 + 64000 + X, T0 + 96000);
        // The reversed segment after the change is exactly 32000 samples (0.6667 s) long: its playback reads x(T0) last.
        const bool len32000 = out.l[(size_t) (T0 + 64000 - 1)] == rampAt (T0) && out.l[(size_t) (T0 + 64000 + X)] == rampAt (T0 + 64000 - 1 - X);
        check (bad == 0 && gap && len32000, "120 -> 90 BPM at a block: boundaries follow the PPQ, new segments last 0.6667 s (32000 samples, 0 error)",
               juce::String (bad) + " wrong samples; silence after the shorter old segment: " + (gap ? "yes" : "NO"));
    }
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = sine (sr, 4.0, 440.0, 0.5f);
        Job job;
        job.settings = [] (int64) { return rfx (kDiv4, true, true, 1.0f, 8.0f); };
        job.transport = tempoChange;
        const auto out = render (chain, in, job);
        const float step = maxStep (out, 24000);
        check (allFinite (out) && step < 0.05f, "tempo change on a 440 Hz sine at 0.5 (crossfade 8 ms): no NaN, no click", "largest step " + juce::String (step, 4));
    }

    // B6: a jump back by 4 beats at J.
    {
        const int64 J = 150016;   // ppq 6.2507 -> 2.2507
        auto jump = [&] (int64 pos) { return songAt (sr, 120.0, (double) pos / 24000.0 - (pos >= J ? 4.0 : 0.0)); };
        const int64 nextB = 168000;   // ppq 3.0 after the jump
        for (int variant = 0; variant < 2; ++variant)
        {
            EffectsChain chain;
            chain.prepare (sr);
            const auto in = variant == 0 ? ramp (sr, 4.5) : noise (sr, 4.5, 0.5f, 5);
            Job job;
            job.settings = [] (int64) { return rfx (kDiv4, true, true, 1.0f, 8.0f); };
            job.transport = jump;
            const auto out = render (chain, in, job);
            const int64 X = 384, fiveMs = 240;
            const bool fades = peak (out, J + X, nextB) == 0.0f;
            const double energyBefore = energy (out, J - 4800, J);
            if (variant == 1)
            {
                check (fades && energyBefore > 0.0, "jump back 4 beats (noise): the wet fades out within the crossfade (8 ms) and stays silent in the first segment after the jump",
                       "wet peak from J + 8 ms to the next boundary: " + juce::String (peak (out, J + X, nextB)));
                continue;
            }
            // The next segment starts at the jump sample: at the next boundary, [J, nextB) comes back reversed, then silence
            // (what preceded the jump is never played).
            const auto len = nextB - J;
            const auto bad = reversedMismatches (out, nextB, nextB + X, nextB + len);
            const bool noStale = peak (out, nextB + len + X, 192000) == 0.0f;
            const bool fadeWithin = peak (out, J + X + fiveMs, nextB) == 0.0f;
            check (bad == 0 && noStale && fadeWithin, "after the jump the next segment starts at the jump sample; history before the jump is never played",
                   juce::String (bad) + " wrong samples in the reversed post-jump segment; stale audio after it: " + (noStale ? "none" : "PRESENT"));
        }
    }
}

//==============================================================================
// B7: stopped transport. B8: notes in the grid.
void testStoppedAndNotes()
{
    section ("Tempo Reverse B7/B8: stopped transport (free-running, note-anchored), Continuous off in the grid");
    const double sr = 48000.0;
    const int64 S = 24000, X = 48;
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, 3.0);
        Job job;
        job.settings = [] (int64) { return rfx (kDiv4, true, true, 1.0f, 1.0f); };   // Sync on but the transport is stopped
        job.transport = stoppedTransport();
        const auto out = render (chain, in, job);
        int64 bad = 0;
        for (int k = 1; k <= 4; ++k) bad += reversedMismatches (out, S * k, S * k + X, S * (k + 1), k == 1 ? 1000 : 0);
        const bool silentFirst = peak (out, 960, S) == 0.0f;
        check (bad == 0 && silentFirst, "stopped, Continuous on: free-running boundaries every S (1/4 at 120 BPM without host tempo = 24000) from the wake-up, exact",
               juce::String (bad) + " wrong samples; first segment silent: " + (silentFirst ? "yes" : "NO"));
    }
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, 3.0);
        Job job;
        job.settings = [] (int64) { auto s = rfx (kDivFree, true, true, 1.0f, 1.0f); s.freeMs = 333.0f; return s; };
        job.transport = song (sr, 120.0, 0.0);   // Free ignores the grid even while playing
        const auto out = render (chain, in, job);
        const int64 F = 15984;
        int64 bad = 0;
        for (int k = 2; k <= 6; ++k) bad += reversedMismatches (out, F * k, F * k + X, F * (k + 1));
        check (bad == 0, "Free 333 ms while playing: free-running segments of exactly 15984 samples", juce::String (bad) + " wrong samples");
    }
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, 3.0);
        const int64 c = 30000, c2 = c + S + 5000;
        Job job;
        job.settings = [] (int64) { return rfx (kDiv4, true, false, 1.0f, 1.0f); };
        job.transport = stoppedTransport();
        job.notes = { c, c + 100, c2 };   // a note during a capture belongs to it; a note during the playback starts a new capture
        const auto out = render (chain, in, job);
        const bool before = peak (out, 960, c + S) == 0.0f;
        const bool startsExactly = out.l[(size_t) (c + S)] == 0.0f && out.l[(size_t) (c + S + 1)] != 0.0f;
        int64 bad = reversedMismatches (out, c + S, c + S + X, c + 2 * S);
        bad += reversedMismatches (out, c2 + S, c2 + S + X, c2 + 2 * S);
        const bool after = peak (out, c2 + 2 * S + X, out.len()) == 0.0f;
        check (before && startsExactly && bad == 0 && after,
               "stopped, Continuous off: a note's reversed capture starts exactly S after its note-on and lasts S; a note during the playback starts a new capture",
               juce::String ("silent before: ") + (before ? "yes" : "NO") + ", starts at c + S: " + (startsExactly ? "yes" : "NO") + ", " + juce::String (bad)
                   + " wrong samples, silent after: " + (after ? "yes" : "NO"));
    }
    // B8: playing, Continuous off: a note in segment k gives wet in k+1 only.
    {
        const auto in = noise (sr, 3.0, 0.5f, 9);
        auto run = [&] (bool continuous, std::vector<int64> notes)
        {
            EffectsChain chain;
            chain.prepare (sr);
            Job job;
            job.settings = [continuous] (int64) { return rfx (kDiv4, true, continuous, 1.0f, 1.0f); };
            job.transport = song (sr, 120.0, 0.0);
            job.notes = std::move (notes);
            return render (chain, in, job);
        };
        const auto off = run (false, { 2 * S + 1000 });
        const bool ok = peak (off, 960, 3 * S) == 0.0f && rmsDb (off, 3 * S + X, 4 * S) > -20.0 && peak (off, 4 * S + X, off.len()) == 0.0f;
        const auto on = run (true, {});
        bool every = true;
        for (int k = 1; k < 5; ++k) every &= rmsDb (on, k * S + X, (k + 1) * S) > -20.0;
        check (ok && every, "playing, Continuous off: a note in segment k gives wet in k+1 only (k and k+2 silent); Continuous on: every segment",
               "wet in k+1: " + juce::String (rmsDb (off, 3 * S + X, 4 * S), 1) + " dBFS RMS, k+2: " + (peak (off, 4 * S + X, off.len()) == 0.0f ? "silent" : "NOT silent"));
    }
}

//==============================================================================
// B9: fades and crossfades. B10: mix law.
void testFadesAndMix()
{
    section ("Tempo Reverse B9/B10: fades, crossfade clicks, mix law");
    const double sr = 48000.0;
    const int64 S = 24000;
    const auto in = noise (sr, 3.0, 0.5f, 21);
    auto run = [&] (const TempoReverseSettings& s, const Stereo& input)
    {
        EffectsChain chain;
        chain.prepare (sr);
        Job job;
        job.settings = [s] (int64) { return s; };
        job.transport = stoppedTransport();
        return render (chain, input, job);
    };
    {
        // One reversed segment alone (note-anchored, no neighbour crossfading in or out): note at 10000, plays from 34000.
        auto run1 = [&] (const TempoReverseSettings& s1)
        {
            EffectsChain chain;
            chain.prepare (sr);
            Job job;
            job.settings = [s1] (int64) { return s1; };
            job.transport = stoppedTransport();
            job.notes = { 10000 };
            return render (chain, in, job);
        };
        const auto out = run1 (rfx (kDiv4, true, false, 1.0f, 8.0f, true, false));
        const int64 b = 10000 + S;
        const double first = rmsDb (out, b, b + S / 10), middle = rmsDb (out, b + 4 * S / 10, b + 6 * S / 10);
        const auto outF = run1 (rfx (kDiv4, true, false, 1.0f, 8.0f, false, true));
        const double last = rmsDb (outF, b + S - S / 20, b + S), middleF = rmsDb (outF, b + 4 * S / 10, b + 6 * S / 10);
        check (middle - first >= 12.0 && middleF - last >= 12.0, "Fade In: first 10 % at least 12 dB under the middle; Fade Out: last 5 % likewise",
               "Fade In " + juce::String (middle - first, 1) + " dB, Fade Out " + juce::String (middleF - last, 1) + " dB");
    }
    {
        const auto tone = sine (sr, 3.0, 440.0, 0.5f);
        const auto x8 = run (rfx (kDiv4, true, true, 1.0f, 8.0f), tone);
        const auto x1 = run (rfx (kDiv4, true, true, 1.0f, 1.0f), tone);
        const auto x1f = run (rfx (kDiv4, true, true, 1.0f, 1.0f, true, true), tone);
        const auto grid8 = [&]
        {
            EffectsChain chain;
            chain.prepare (sr);
            Job job;
            job.settings = [] (int64) { return rfx (kDiv16, true, true, 1.0f, 8.0f); };
            job.transport = song (sr, 120.0, 0.37);
            return render (chain, tone, job);
        }();
        const float steady = 0.5f * (float) (juce::MathConstants<double>::twoPi * 440.0 / sr);
        const float s8 = maxStep (x8, S), s1 = maxStep (x1, S), s1f = maxStep (x1f, S), sg = maxStep (grid8, 0);
        check (s8 < 0.05f && sg < 0.05f, "crossfade 8 ms: no click across boundaries on a 440 Hz sine at 0.5 (largest step below 0.05)",
               "8 ms: " + juce::String (s8, 4) + " (free-running), " + juce::String (sg, 4) + " (grid 1/16); 1 ms: " + juce::String (s1, 4) + " ("
                   + juce::String (s1f, 4) + " with both fades); a steady sine steps " + juce::String (steady, 4));
    }
    {
        // Switching on and off with notes ringing (mix 50 %, a 0.25 sine so that dry + wet stay under 0.5).
        const auto tone = sine (sr, 6.0, 440.0, 0.25f);
        EffectsChain chain;
        chain.prepare (sr);
        Job job;
        job.settings = [] (int64 pos) { auto s = rfx (kDiv8, true, true, 0.5f, 8.0f, true, false); s.on = (pos > 30000 && pos < 100000) || (pos > 130000 && pos < 200000); return s; };
        job.transport = song (sr, 120.0, 0.0);
        const auto out = render (chain, tone, job);
        const float step = maxStep (out, 1);
        check (allFinite (out) && step < 0.05f, "switching on and off twice while a sine plays (mix 50 %): no click", "largest step " + juce::String (step, 4));
    }
    {
        // B10: mix 50 % = dry at unity + wet at unity (least squares on noise).
        EffectsChain chain;
        chain.prepare (sr);
        Job job;
        job.settings = [] (int64) { return rfx (kDiv4, true, true, 0.5f, 1.0f); };
        job.transport = stoppedTransport();
        const auto out = render (chain, in, job);
        double sxx = 0, sww = 0, sxw = 0, sxo = 0, swo = 0;
        for (int k = 2; k <= 3; ++k)
            for (int64 t = k * S + 48; t < (k + 1) * S; ++t)
            {
                const double x = in.l[(size_t) t], w = in.l[(size_t) (2 * k * S - 1 - t)], o = out.l[(size_t) t];
                sxx += x * x; sww += w * w; sxw += x * w; sxo += x * o; swo += w * o;
            }
        const double det = sxx * sww - sxw * sxw;
        const double gd = (sxo * sww - swo * sxw) / det, gw = (swo * sxx - sxo * sxw) / det;
        const double dbD = 20.0 * std::log10 (gd), dbW = 20.0 * std::log10 (gw);
        check (std::abs (dbD) <= 0.05 && std::abs (dbW) <= 0.05, "mix 50 %: dry gain 1 and wet gain 1 (+-0.05 dB)",
               "dry " + juce::String (dbD, 4) + " dB, wet " + juce::String (dbW, 4) + " dB");
    }
}

//==============================================================================
// B11: longest segment, ring size. B12: CPU.
void testLimitsAndCpu (bool quick)
{
    section ("Tempo Reverse B11/B12: 16 s segment limit, ring memory, CPU");
    auto divName = [] (int i) { return juce::String (reverse::kFxDivisions[(size_t) i].name); };
    check (divName (kDiv32) == "1/32" && divName (kDiv16) == "1/16" && divName (kDiv8) == "1/8" && divName (kDiv4) == "1/4" && divName (kDiv4 + 1) == "1/2"
               && divName (kDiv1Bar) == "1 Bar" && divName (kDiv4Bars) == "4 Bars" && divName (kDivFree) == "Free" && kDivFree == reverse::kFxDivisionFree,
           "division indexes used by these tests match reverse::kFxDivisions");
    TempoReverseSettings s4 = rfx (kDiv4Bars, true, true, 1.0f, 1.0f);
    check (std::abs (TempoReverseEngine::segmentSeconds (s4, 30.0, 4, 4) - 16.0) < 1e-9 && std::abs (TempoReverseEngine::segmentSeconds (s4, 120.0, 4, 4) - 8.0) < 1e-9
               && std::abs (TempoReverseEngine::segmentSeconds (rfx (kDiv32, true, true, 1, 1), 300.0, 4, 4) - 0.025) < 1e-9
               && std::abs (TempoReverseEngine::segmentSeconds (rfx (kDiv1Bar, true, true, 1, 1), 120.0, 6, 8) - 1.5) < 1e-9
               && std::abs (TempoReverseEngine::segmentSeconds (rfx (kDiv4, true, true, 1, 1), 1000.0, 4, 4) - 0.2) < 1e-9,
           "segment length: 4 bars at 30 BPM clamped to 16 s; 1/32 at 300 = 25 ms; 1 bar of 6/8 at 120 = 1.5 s; BPM limited to 30-300");

    juce::String sizes;
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        TempoReverseEngine e;
        e.prepare (sr);
        sizes << juce::String (sr / 1000.0, 1) << " kHz: " << juce::String ((double) e.memoryBytes() / 1.0e6, 1) << " MB (ring "
              << juce::String ((double) e.ringFrames() * 8.0 / 1.0e6, 1) << " MB + gate " << juce::String ((double) e.ringFrames() / 1.0e6, 1) << " MB); ";
    }
    check (true, "memory per instance (allocated in prepare)", sizes);

    // The longest segment (16 s at 30 BPM, 4 bars) through the ring, sample exact.
    for (double sr : quick ? std::vector<double> { 48000.0 } : std::vector<double> { 48000.0, 192000.0 })
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, 34.0);
        Job job;
        job.settings = [&] (int64) { return s4; };
        job.transport = song (sr, 30.0, 0.0);
        job.block = [] (int64) { return 1024; };
        const auto out = render (chain, in, job);
        const auto S = (int64) std::llround (16.0 * sr), X = (int64) std::lround (0.001 * sr);
        int64 bad = reversedMismatches (out, S, S + X, 2 * S, 4000);
        bad += reversedMismatches (out, 2 * S, 2 * S + X, out.len());
        check (bad == 0, juce::String (sr / 1000.0, 1) + " kHz, 4 bars at 30 BPM: 16 s segments (cut at 16 s inside the 32 s group) reversed exactly",
               juce::String (bad) + " wrong samples over " + juce::String ((double) (out.len() - S) / sr, 1) + " s");
    }

    // CPU per 512-sample block at 48 kHz (engine as the chain drives it: one beginBlock, 16 sub-blocks of 32).
    const double sr = 48000.0, blockUs = 1.0e6 * 512.0 / sr;
    auto measure = [&] (const TempoReverseSettings& st, bool playing, bool silentInput)
    {
        double best = 1.0e9;
        for (int rep = 0; rep < 5; ++rep)
        {
            TempoReverseEngine e;
            e.prepare (sr);
            const auto src = silentInput ? Stereo (512) : noise (sr, 512.0 / sr, 0.3f, rep + 1);
            Stereo buf = src;
            std::vector<double> times;
            int64 pos = 0;
            for (int b = 0; b < 400; ++b)
            {
                buf = src;
                FxContext ctx;
                ctx.transport = playing ? songAt (sr, 120.0, (double) pos / 24000.0) : TransportInfo();
                const auto t0 = juce::Time::getHighResolutionTicks();
                e.beginBlock (ctx, 512);
                for (int o = 0; o < 512; o += 32) e.process (buf.l.data() + o, buf.r.data() + o, 32, st);
                const auto t1 = juce::Time::getHighResolutionTicks();
                if (b >= 350) times.push_back (juce::Time::highResolutionTicksToSeconds (t1 - t0) * 1.0e6);
                pos += 512;
            }
            std::nth_element (times.begin(), times.begin() + 25, times.end());
            best = std::min (best, times[25]);
        }
        return best;
    };
    const double gridCont = measure (rfx (kDiv16, true, true, 0.5f, 8.0f, true, true), true, false);
    const double free50 = [&] { auto st = rfx (kDivFree, false, true, 0.5f, 20.0f, true, false); st.freeMs = 50.0f; return measure (st, false, false); }();
    const double aligned = [&] { auto st = rfx (kDiv4, true, true, 0.5f, 8.0f, true, false); st.align = true; return measure (st, true, false); }();
    auto offSt = rfx (kDiv4, true, true, 0.5f, 8.0f); offSt.on = false;
    const double asleep = measure (offSt, true, false);
    const double idleCost = measure (rfx (kDiv4, true, true, 0.5f, 8.0f), true, true);
    check (gridCont < 0.01 * blockUs, "CPU per instance, Continuous at 48 kHz: under 1 % of a 512-sample block (median of 50 blocks, best of 5)",
           "grid 1/16 continuous + fades " + juce::String (gridCont, 2) + " us (" + juce::String (100.0 * gridCont / blockUs, 3) + " %); Free 50 ms "
               + juce::String (free50, 2) + " us; Grid Align (dry delay, no dry glide) " + juce::String (aligned, 2) + " us; asleep " + juce::String (asleep, 3)
               + " us; idle " + juce::String (idleCost, 3) + " us");
}

//==============================================================================
// Idle: skipping digital silence changes nothing (compared with the same input whose gaps hold a tiny non-zero value).
void testIdleEquivalence()
{
    section ("Tempo Reverse: idle in digital silence is skipped, and resuming gives the same output as running all along");
    const double sr = 48000.0;
    const auto silent = bursts (sr, 6.0, 31), tiny = bursts (sr, 6.0, 31, 1.0e-20f);
    struct Config { const char* name; TempoReverseSettings s; TransportFn transport; std::vector<int64> notes; bool align; };
    std::vector<Config> configs;
    configs.push_back ({ "grid 1/4, continuous, fades", rfx (kDiv4, true, true, 0.6f, 8.0f, true, true), song (sr, 120.0, 0.37), {}, false });
    configs.push_back ({ "grid 1/2, notes only", rfx (kDiv4 + 1, true, false, 0.6f, 8.0f, true, false), song (sr, 110.0, 0.0),
                         { (int64) (0.12 * sr), (int64) (2.3 * sr), (int64) (4.95 * sr) }, false });
    configs.push_back ({ "grid 1/4 + Grid Align", [] { auto s = rfx (kDiv4, true, true, 0.5f, 8.0f, true, false); s.align = true; return s; }(), song (sr, 120.0, 0.0), {}, true });
    configs.push_back ({ "stopped, Free 700 ms", [] { auto s = rfx (kDivFree, true, true, 0.5f, 8.0f, true, true); s.freeMs = 700.0f; return s; }(), stoppedTransport(), {}, false });
    configs.push_back ({ "stopped, note-anchored", rfx (kDiv4, true, false, 0.5f, 8.0f, true, false), stoppedTransport(),
                         { (int64) (0.15 * sr), (int64) (1.5 * sr), (int64) (2.25 * sr), (int64) (5.0 * sr) }, false });
    for (auto& c : configs)
    {
        int idleBlocks = 0, blocks = 0;
        auto run = [&] (const Stereo& in, bool count)
        {
            EffectsChain chain;
            chain.prepare (sr);
            Job job;
            job.settings = [&] (int64) { return c.s; };
            job.transport = c.transport;
            job.notes = c.notes;
            job.block = [] (int64) { return 333; };
            if (c.align) job.latency = [&] (int64) { return TempoReverseEngine::latencySamplesFor (c.s, 120.0, 4, 4, sr); };
            if (count) job.afterBlock = [&] (int64, int, const EffectsChain& ch) { ++blocks; idleBlocks += ch.tempoReverseEngine().isIdle() ? 1 : 0; };
            return render (chain, in, job);
        };
        const auto a = run (silent, true), b = run (tiny, false);
        double d = 0.0;
        int64 firstDiff = -1;
        for (size_t i = 0; i < a.size(); ++i)
        {
            const double di = std::max ((double) std::abs (a.l[i] - b.l[i]), (double) std::abs (a.r[i] - b.r[i]));
            if (di > 1.0e-6 && firstDiff < 0) firstDiff = (int64) i;
            d = std::max (d, di);
        }
        check (d <= 1.0e-6 && idleBlocks > 0, juce::String ("idle == running: ") + c.name,
               "idle in " + juce::String (idleBlocks) + " of " + juce::String (blocks) + " blocks, largest difference " + juce::String (d, 9)
                   + (firstDiff >= 0 ? " (first at " + juce::String ((double) firstDiff / sr, 4) + " s)" : juce::String()));
    }
}

//==============================================================================
// Robustness: NaN input, mono, random automation and transport.
void testRobustness (bool quick)
{
    section ("Tempo Reverse: non-finite input, mono, random settings, blocks, notes and transport");
    const double sr = 48000.0;
    {
        EffectsChain chain;
        chain.prepare (sr);
        auto in = noise (sr, 2.0, 0.5f, 4);
        for (size_t i = 1000; i < in.size(); i += 7919) { in.l[i] = std::numeric_limits<float>::quiet_NaN(); in.r[i] = std::numeric_limits<float>::infinity(); }
        Job job;
        job.settings = [] (int64) { return rfx (kDiv8, true, true, 0.7f, 8.0f, true, false); };
        job.transport = song (sr, 120.0, 0.0);
        const auto out = render (chain, in, job);
        check (allFinite (out), "NaN / inf input samples are recorded as 0: the output stays finite");
    }
    {
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = ramp (sr, 2.0);
        Job job;
        job.mono = true;
        job.settings = [] (int64) { return rfx (kDiv4, true, true, 1.0f, 1.0f); };
        job.transport = song (sr, 120.0, 0.0);
        const auto out = render (chain, in, job);
        int64 bad = 0;
        for (int64 t = 24000 * 2 + 48; t < 24000 * 3; ++t) if (out.l[(size_t) t] != rampAt (2 * 48000 - 1 - t)) ++bad;
        check (bad == 0, "mono output (right channel null): reversed exactly", juce::String (bad) + " wrong samples");
    }
    {
        juce::Random rnd (77);
        EffectsChain chain;
        chain.prepare (sr);
        const auto in = noise (sr, quick ? 20.0 : 60.0, 0.5f, 8);
        std::vector<int64> notes;
        for (int64 p = 1000; p < in.len(); p += 2000 + rnd.nextInt (40000)) notes.push_back (p);
        TempoReverseSettings cur = rfx (kDiv4, true, true, 0.5f, 8.0f);
        double ppq = 0.0, bpm = 120.0;
        bool playing = true;
        int64 lastPos = -1;
        TransportInfo lastT;
        Job job;
        job.block = [&] (int64) { return 1 + rnd.nextInt (2048); };
        job.settings = [&] (int64) { return cur; };
        job.transport = [&] (int64 pos)
        {
            if (pos != lastPos)
            {
                if (lastPos >= 0 && playing) ppq += (double) (pos - lastPos) * bpm / (60.0 * sr);
                if (rnd.nextFloat() < 0.02f) ppq = rnd.nextFloat() * 64.0f;                          // locate
                if (rnd.nextFloat() < 0.02f) bpm = 20.0 + rnd.nextFloat() * 400.0f;                   // out of range too
                if (rnd.nextFloat() < 0.01f) playing = ! playing;
                if (rnd.nextFloat() < 0.05f)
                {
                    cur.on = rnd.nextFloat() < 0.8f;
                    cur.division = rnd.nextInt (9);
                    cur.sync = rnd.nextBool();
                    cur.continuous = rnd.nextBool();
                    cur.fadeIn = rnd.nextBool();
                    cur.fadeOut = rnd.nextBool();
                    cur.crossfadeMs = 1.0f + rnd.nextFloat() * 49.0f;
                    cur.freeMs = 10.0f + rnd.nextFloat() * rnd.nextFloat() * 16000.0f;
                    cur.mix = rnd.nextFloat();
                    cur.align = rnd.nextBool();
                }
                lastT = songAt (sr, bpm, ppq, rnd.nextFloat() < 0.9f ? 4 : 7, rnd.nextFloat() < 0.9f ? 4 : 8);
                lastT.playing = playing;
                lastPos = pos;
            }
            return lastT;
        };
        job.notes = notes;
        job.latency = [&] (int64) { return TempoReverseEngine::latencySamplesFor (cur, bpm, 4, 4, sr); };
        const auto out = render (chain, in, job);
        const float pk = peak (out);
        check (allFinite (out) && pk < 3.0f, "random settings, block sizes (1..2048), note-ons, locates, tempo (20-420 BPM), start/stop and latency: finite, bounded",
               "peak " + juce::String (pk, 2) + " for a 0.5 noise input");
    }
}

//==============================================================================
// Through the processor: the parameters, the note-on offsets from MIDI, the transport, latency and tail.
bool waitUntil (std::function<bool()> cond, int msTimeout)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) msTimeout;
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

class SongPlayHead : public juce::AudioPlayHead
{
public:
    juce::Optional<double> bpm { 120.0 };
    bool playing = false;
    double ppq = 0.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        if (bpm.hasValue()) info.setBpm (*bpm);
        info.setIsPlaying (playing);
        info.setPpqPosition (ppq);
        info.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
        info.setBarCount ((int64) std::floor (ppq / 4.0));
        info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
        return info;
    }
};

void setParam (SwellKeysProcessor& p, const char* id, float realValue)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (realValue));
}

// Renders 'total' samples; while the play head plays, its PPQ follows the rendered samples (from 'ppqStart').
Stereo renderProc (SwellKeysProcessor& p, SongPlayHead* head, std::vector<std::pair<int, juce::MidiMessage>> events, int total, int block, double ppqStart = 0.0,
                   int channels = 2)
{
    Stereo out ((size_t) total);
    juce::AudioBuffer<float> buf (channels, block);
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = juce::jmin (block, total - pos);
        buf.setSize (channels, n, false, false, true);
        juce::MidiBuffer midi;
        for (auto& [t, m] : events) if (t >= pos && t < pos + n) midi.addEvent (m, t - pos);
        if (head != nullptr && head->playing) head->ppq = ppqStart + (double) pos * (head->bpm.hasValue() ? *head->bpm : 120.0) / (60.0 * 48000.0);
        p.processBlock (buf, midi);
        std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + n, out.l.begin() + pos);
        std::copy (buf.getReadPointer (channels > 1 ? 1 : 0), buf.getReadPointer (channels > 1 ? 1 : 0) + n, out.r.begin() + pos);
    }
    return out;
}

void testProcessor (const juce::File& libraryRoot, bool quick)
{
    section ("Tempo Reverse through the processor: parameters, MIDI note-ons, transport, latency, tail");
    auto base = testTempFolder().getChildFile ("swellkeys-rfx-tests");
    base.deleteRecursively();
    auto lib = base.getChildFile ("Library");
    const bool written = writeTone (lib.getChildFile ("Keys/Tone/Tone C4.wav"), 48, 3.0) && writeTone (lib.getChildFile ("Keys/Tone/Tone C5.wav"), 60, 3.0);
    check (written, "synthetic library written");
    const auto savedSupport = paths::supportFolder();
    paths::setSupportFolderOverride (base.getChildFile ("Support"));
    paths::setLibraryRootOverride (lib);
    {
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 512);
        p.prepareToPlay (48000, 512);
        waitUntil ([&] { return p.getLibrary().hasScanned() && p.getCurrentPresetKey().isNotEmpty(); }, 30000);
        const juce::String id = "Keys/Tone";
        p.selectInstrument (id);
        check (waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == id; }, 30000), "synthetic instrument loaded");
        SongPlayHead head;
        p.setPlayHead (&head);
        setParam (p, params::id::revOn, 0.0f);
        setParam (p, params::id::dlyOn, 0.0f);
        setParam (p, params::id::release, 0.05f);
        renderProc (p, &head, {}, 1024, 512);
        check (p.getGridAlignLatencySamples() == 0 && p.getLatencySamples() == p.getOutputLimiterLatencySamples() && ! p.isTempoReverseRunning(),
               "defaults: Tempo Reverse off, asleep, no Grid Align latency (only the output limiter's look-ahead is reported)");
        const double baseTail = p.getTailLengthSeconds();

        // Latency (Grid Align) as the processor reports it.
        setParam (p, params::id::rfxOn, 1.0f);
        setParam (p, params::id::rfxAlign, 1.0f);
        renderProc (p, &head, {}, 512, 512);
        p.updateReverseServices();
        const int l120 = p.getGridAlignLatencySamples();
        head.bpm = 97.0;
        renderProc (p, &head, {}, 512, 512);
        p.updateReverseServices();
        const int l97 = p.getGridAlignLatencySamples();
        setParam (p, params::id::rfxDivision, (float) kDiv4Bars);
        p.updateReverseServices();
        const int l4bars = p.getGridAlignLatencySamples();
        setParam (p, params::id::rfxDivision, (float) kDiv4);
        setParam (p, params::id::rfxAlign, 0.0f);
        p.updateReverseServices();
        const int lNoAlign = p.getGridAlignLatencySamples();
        setParam (p, params::id::rfxAlign, 1.0f);
        setParam (p, params::id::rfxOn, 0.0f);
        p.updateReverseServices();
        const int lOff = p.getGridAlignLatencySamples();
        check (l120 == 24000 && l97 == 29691 && l4bars == 0 && lNoAlign == 0 && lOff == 0 && p.getGridAlignLatencySamples() == 0,
               "reported latency: 1/4 + Grid Align = 24000 at 120 BPM, 29691 at 97; 0 for 4 bars (8 s > 4 s), Align off or Tempo Reverse off",
               juce::String (l120) + " / " + juce::String (l97) + " / " + juce::String (l4bars) + " / " + juce::String (lNoAlign) + " / " + juce::String (lOff));
        // The host is told the sum of both latencies: the output limiter's look-ahead (always) + the Grid Align segment.
        // Neither part overwrites the other: switching Grid Align on / off, a new sample rate (prepareToPlay) and the
        // 10 Hz timer all keep the limiter's part, and the limiter's prepareToPlay keeps the Grid Align part.
        {
            setParam (p, params::id::rfxDivision, (float) kDiv4);
            setParam (p, params::id::rfxAlign, 1.0f);
            setParam (p, params::id::rfxOn, 1.0f);
            head.bpm = 120.0;
            renderProc (p, &head, {}, 512, 512);
            p.updateReverseServices();
            const int lim48 = p.getOutputLimiterLatencySamples();
            const int sum48 = p.getLatencySamples(), align48 = p.getGridAlignLatencySamples();
            p.updateReverseServices();   // a timer tick with nothing changed: still the sum
            const int sumTick = p.getLatencySamples();
            p.prepareToPlay (96000, 512);   // new rate: the limiter's look-ahead and the Grid Align segment both follow
            const int lim96 = p.getOutputLimiterLatencySamples(), sum96 = p.getLatencySamples(), align96 = p.getGridAlignLatencySamples();
            p.prepareToPlay (48000, 512);
            renderProc (p, &head, {}, 512, 512);
            setParam (p, params::id::rfxAlign, 0.0f);
            p.updateReverseServices();
            const int sumNoAlign = p.getLatencySamples();
            setParam (p, params::id::rfxAlign, 1.0f);
            p.updateReverseServices();
            const int sumBack = p.getLatencySamples();
            setParam (p, params::id::rfxOn, 0.0f);
            p.updateReverseServices();
            const int sumOff = p.getLatencySamples();
            check (lim48 == fx::OutputLimiter::latencyFor (48000.0) && lim48 == 72 && align48 == 24000 && sum48 == 72 + 24000 && sumTick == sum48
                       && lim96 == fx::OutputLimiter::latencyFor (96000.0) && align96 == 48000 && sum96 == lim96 + 48000
                       && sumNoAlign == 72 && sumBack == 72 + 24000 && sumOff == 72 && p.getReportedLatencySamples() == p.getLatencySamples(),
                   "reported latency = output limiter look-ahead + Grid Align segment (neither overwrites the other: Align on / off, "
                   "timer ticks, prepareToPlay at a new rate)",
                   juce::String (sum48) + " = " + juce::String (lim48) + " + " + juce::String (align48) + " at 48 kHz, " + juce::String (sum96) + " = "
                       + juce::String (lim96) + " + " + juce::String (align96) + " at 96 kHz; Align off " + juce::String (sumNoAlign) + ", back "
                       + juce::String (sumBack) + ", Tempo Reverse off " + juce::String (sumOff));
        }
        // Regressions: the Grid Align latency is reported at the project's tempo before the first block (saved with the
        // state), and it does not follow every small tempo move while the transport plays (hysteresis + debounce) or
        // during an offline render (latched).
        {
            struct LatencyCounter : juce::AudioProcessorListener
            {
                int changes = 0;
                void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
                void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override { if (d.latencyChanged) ++changes; }
            };
            setParam (p, params::id::rfxOn, 1.0f);
            setParam (p, params::id::rfxAlign, 1.0f);
            setParam (p, params::id::rfxDivision, (float) kDiv4);
            head.bpm = 90.0;
            renderProc (p, &head, {}, 512, 512);
            p.updateReverseServices();
            const int l90 = p.getGridAlignLatencySamples();
            juce::MemoryBlock state;
            p.getStateInformation (state);
            int restored = -1, fallback = -1, firstBlock = -1;
            {
                SwellKeysProcessor q;   // a project reopened: state first, then prepareToPlay, no block yet
                q.setPlayConfigDetails (0, 2, 48000, 512);
                q.setStateInformation (state.getData(), (int) state.getSize());
                q.prepareToPlay (48000, 512);
                restored = q.getGridAlignLatencySamples();
            }
            {
                // A state saved before the tempo was stored: 120 BPM until the first block, then the real tempo at once
                // (even while playing).
                auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
                xml->removeAttribute ("hostBpm");
                juce::MemoryBlock old;
                juce::AudioProcessor::copyXmlToBinary (*xml, old);
                SwellKeysProcessor q;
                q.setPlayConfigDetails (0, 2, 48000, 512);
                q.setStateInformation (old.getData(), (int) old.getSize());
                q.prepareToPlay (48000, 512);
                fallback = q.getGridAlignLatencySamples();
                SongPlayHead h2;
                h2.bpm = 90.0;
                h2.playing = true;
                q.setPlayHead (&h2);
                renderProc (q, &h2, {}, 512, 512);
                q.updateReverseServices();
                firstBlock = q.getGridAlignLatencySamples();
                q.setPlayHead (nullptr);
            }
            check (l90 == 32000 && restored == 32000 && fallback == 24000 && firstBlock == 32000,
                   "Grid Align latency at prepareToPlay of a reopened project: the saved tempo (90 BPM: 32000), not 120 BPM; "
                   "an older state: 120 BPM, then the first real tempo at once",
                   juce::String (l90) + " saved, " + juce::String (restored) + " restored; old state " + juce::String (fallback) + " -> " + juce::String (firstBlock));

            // Playing: a tempo ramp 90 -> 94.5 BPM (+5 %) over 5 s of 10 Hz ticks.
            LatencyCounter counter;
            p.addListener (&counter);
            head.playing = true;
            double ppq = 0.0;
            bool smallHeld = true;
            for (int tick = 0; tick < 50; ++tick)
            {
                head.bpm = 90.0 + 4.5 * (tick + 1) / 50.0;
                renderProc (p, &head, {}, 512, 512, ppq);
                ppq += 512.0 * *head.bpm / (60.0 * 48000.0);
                p.updateReverseServices();
                if (tick < 9) smallHeld = smallHeld && p.getGridAlignLatencySamples() == 32000;   // under 1 %: unchanged
            }
            const int afterRamp = p.getGridAlignLatencySamples(), rampChanges = counter.changes;
            const int exactEnd = (int) std::llround (60.0 / 94.5 * 48000.0);
            // The tempo then holds still: the exact value comes back once (after 1 s).
            for (int tick = 0; tick < 15; ++tick) { renderProc (p, &head, {}, 512, 512, ppq); p.updateReverseServices(); }
            const bool converged = p.getGridAlignLatencySamples() == exactEnd && counter.changes <= rampChanges + 1;
            // A floating tempo (+-0.3 % every tick) while playing: never applied.
            for (int tick = 0; tick < 30; ++tick)
            {
                head.bpm = 94.5 * (tick % 2 == 0 ? 1.003 : 0.997);
                renderProc (p, &head, {}, 512, 512, ppq);
                p.updateReverseServices();
            }
            const bool jitterIgnored = p.getGridAlignLatencySamples() == exactEnd;
            // Offline render: latched, even for a large move.
            p.setNonRealtime (true);
            head.bpm = 120.0;
            for (int tick = 0; tick < 20; ++tick) { renderProc (p, &head, {}, 512, 512, ppq); p.updateReverseServices(); }
            const bool offlineLatched = p.getGridAlignLatencySamples() == exactEnd;
            p.setNonRealtime (false);
            // Stopped: exact at once.
            head.playing = false;
            renderProc (p, &head, {}, 512, 512);
            p.updateReverseServices();
            const int stopped = p.getGridAlignLatencySamples();
            p.removeListener (&counter);
            check (smallHeld && rampChanges >= 1 && rampChanges <= 6 && std::abs (afterRamp - exactEnd) <= exactEnd * 3 / 200 && converged && jitterIgnored
                       && offlineLatched && stopped == 24000,
                   "Grid Align latency while playing: a +5 % tempo ramp makes at most 6 latency changes (not one per tick), within 1.5 % "
                   "of exact, exact once the tempo holds still; a floating tempo and an offline render keep it; stopped, exact at once",
                   juce::String (rampChanges) + " changes over 50 ticks, " + juce::String (afterRamp) + " vs exact " + juce::String (exactEnd)
                       + ", stopped at 120 BPM: " + juce::String (stopped));
        }
        setParam (p, params::id::rfxAlign, 0.0f);
        setParam (p, params::id::rfxOn, 0.0f);
        head.bpm = 120.0;
        p.updateReverseServices();   // latency back to 0

        // Tail: two segments when on.
        setParam (p, params::id::rfxOn, 1.0f);
        renderProc (p, &head, {}, 512, 512);
        const double tailOn = p.getTailLengthSeconds();
        check (std::abs (tailOn - baseTail - 1.0) < 1.0e-6, "tail adds 2 segments when on (1/4 at 120: +1.0 s)", juce::String (baseTail, 3) + " s -> " + juce::String (tailOn, 3) + " s");

        // Note-anchored, from MIDI (transport stopped): the reversed note starts exactly S after its note-on.
        setParam (p, params::id::rfxContinuous, 0.0f);
        setParam (p, params::id::rfxMix, 100.0f);
        setParam (p, params::id::rfxFadeIn, 0.0f);
        setParam (p, params::id::rfxXfade, 1.0f);
        renderProc (p, &head, {}, 9600, 512);
        float phaseMid = -1.0f;
        Stereo out ((size_t) 96000);
        {
            const std::vector<std::pair<int, juce::MidiMessage>> ev { { 10000, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110) },
                                                                    { 40000, juce::MidiMessage::noteOff (1, 60) } };
            const auto a = renderProc (p, &head, ev, 22016, 512);
            phaseMid = p.getTempoReversePhase();
            std::vector<std::pair<int, juce::MidiMessage>> rest;
            for (auto& [t, m] : ev) if (t >= 22016) rest.push_back ({ t - 22016, m });
            const auto b = renderProc (p, &head, rest, 96000 - 22016, 512);
            std::copy (a.l.begin(), a.l.end(), out.l.begin());
            std::copy (a.r.begin(), a.r.end(), out.r.begin());
            std::copy (b.l.begin(), b.l.end(), out.l.begin() + 22016);
            std::copy (b.r.begin(), b.r.end(), out.r.begin() + 22016);
        }
        const bool silentBefore = peak (out, 0, 34000) == 0.0f;
        const bool wetAfter = rmsDb (out, 34048, 58000) > -40.0;
        const bool silentAfter = peak (out, 58100, 96000) == 0.0f;
        check (silentBefore && wetAfter && silentAfter && phaseMid > 0.45f && phaseMid < 0.55f,
               "MIDI note-on at sample 10000, transport stopped, Continuous off, mix 100 %: wet from 34000 (S = 24000 later) for one segment only; UI phase follows the capture",
               juce::String ("silent before: ") + (silentBefore ? "yes" : "NO") + ", wet RMS " + juce::String (rmsDb (out, 34048, 58000), 1) + " dBFS, silent after: "
                   + (silentAfter ? "yes" : "NO") + ", phase half-way " + juce::String (phaseMid, 3));

        // Playing, PPQ from the play head: a note in segment 2 comes back in segment 3 only.
        head.playing = true;
        const auto g = renderProc (p, &head, { { 49000, juce::MidiMessage::noteOn (1, 48, (juce::uint8) 110) }, { 60000, juce::MidiMessage::noteOff (1, 48) } },
                                   120000, 512, 0.0);
        const bool gridOk = peak (g, 0, 72000) == 0.0f && rmsDb (g, 72048, 96000) > -40.0 && peak (g, 96100, 120000) == 0.0f;
        check (gridOk, "playing (PPQ from the play head), Continuous off: a MIDI note in segment 2 is reversed in segment 3 only",
               "wet in segment 3: " + juce::String (rmsDb (g, 72048, 96000), 1) + " dBFS RMS");
        head.playing = false;

        // Random automation of every Tempo Reverse parameter, notes, random block sizes, transport on/off: finite.
        {
            juce::Random rnd (31);
            bool finite = true;
            float pk = 0.0f;
            juce::AudioBuffer<float> buf (2, 2048);
            const char* ids[] { params::id::rfxOn, params::id::rfxDivision, params::id::rfxSync, params::id::rfxFreeMs, params::id::rfxContinuous,
                                params::id::rfxFadeIn, params::id::rfxFadeOut, params::id::rfxXfade, params::id::rfxMix, params::id::rfxAlign };
            double ppq = 0.0;
            for (int b = 0; b < (quick ? 300 : 1200); ++b)
            {
                for (auto* pid : ids) if (rnd.nextFloat() < 0.2f) p.apvts.getParameter (pid)->setValueNotifyingHost (rnd.nextFloat());
                if (b % 50 == 0) p.updateReverseServices();
                if (rnd.nextFloat() < 0.02f) head.playing = ! head.playing;
                const int n = 1 + rnd.nextInt (2048);
                head.ppq = ppq;
                ppq += (double) n / 24000.0;
                buf.setSize (2, n, false, false, true);
                juce::MidiBuffer midi;
                if (b % 5 == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 48 + rnd.nextInt (24), (juce::uint8) 100), rnd.nextInt (n));
                if (b % 13 == 0) midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
                p.processBlock (buf, midi);
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < n; ++i) { finite &= std::isfinite (buf.getSample (c, i)); pk = std::max (pk, std::abs (buf.getSample (c, i))); }
            }
            check (finite && pk < 4.0f, "processor: random automation of every Tempo Reverse parameter with notes, random blocks and transport", "peak " + juce::String (pk, 2));
            for (auto* pid : ids) { auto* prm = p.apvts.getParameter (pid); prm->setValueNotifyingHost (prm->getDefaultValue()); }
            p.updateReverseServices();
            head.playing = false;
        }

        // Mono output bus.
        {
            p.releaseResources();
            p.setPlayConfigDetails (0, 1, 48000, 512);
            p.prepareToPlay (48000, 512);
            setParam (p, params::id::rfxOn, 1.0f);
            setParam (p, params::id::rfxContinuous, 1.0f);
            const auto m = renderProc (p, &head, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) } }, 72000, 512, 0.0, 1);
            check (allFinite (m) && rmsDb (m, 48000, 72000) > -40.0, "mono output: Tempo Reverse runs and stays finite");
            setParam (p, params::id::rfxOn, 0.0f);
            p.releaseResources();
        }
        p.setPlayHead (nullptr);
    }
    paths::setSupportFolderOverride (savedSupport);
    paths::setLibraryRootOverride ({});
    base.deleteRecursively();

    if (libraryRoot.isDirectory())
    {
        // The real library: the first-launch instrument, a chord through Tempo Reverse (grid 1/8, continuous, mix 50 %).
        paths::setLibraryRootOverride (libraryRoot);
        {
            SwellKeysProcessor p;
            p.setPlayConfigDetails (0, 2, 48000, 512);
            p.prepareToPlay (48000, 512);
            waitUntil ([&] { return p.getLibrary().hasScanned() && p.getSelectedInstrumentId().isNotEmpty(); }, 60000);
            waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == p.getSelectedInstrumentId(); }, 60000);
            SongPlayHead head;
            head.playing = true;
            p.setPlayHead (&head);
            renderProc (p, &head, {}, 512, 512);
            std::vector<std::pair<int, juce::MidiMessage>> ev;
            for (int k : { 48, 55, 60, 64, 67 }) ev.push_back ({ 1000, juce::MidiMessage::noteOn (1, k, (juce::uint8) 110) });
            ev.push_back ({ 60000, juce::MidiMessage::allNotesOff (1) });
            const auto dry = renderProc (p, &head, ev, 48000 * 3, 512, 0.0);
            renderProc (p, &head, { { 0, juce::MidiMessage::allSoundOff (1) } }, 48000 * 4, 512, 100.0);
            setParam (p, params::id::rfxOn, 1.0f);
            setParam (p, params::id::rfxDivision, (float) kDiv8);
            setParam (p, params::id::rfxContinuous, 1.0f);
            renderProc (p, &head, {}, 4800, 512, 200.0);
            const auto wet = renderProc (p, &head, ev, 48000 * 3, 512, 0.0);
            double diff = 0.0;
            for (size_t i = 12000; i < wet.size(); ++i) diff += std::pow ((double) wet.l[i] - dry.l[i], 2.0);
            check (allFinite (wet) && peak (wet) < 1.5f && diff > 1.0e-3,
                   "real instrument (" + p.getLoadedInstrumentId() + "): chord through Tempo Reverse (1/8, continuous, mix 50 %) - finite, reversed material added",
                   "peak " + juce::String (juce::Decibels::gainToDecibels (peak (wet)), 1) + " dBFS (dry " + juce::String (juce::Decibels::gainToDecibels (peak (dry)), 1)
                       + " dBFS), added energy " + juce::String (diff, 3));
            p.setPlayHead (nullptr);
        }
        paths::setLibraryRootOverride ({});
    }
}
}

void runReverseFxTests (const juce::File& libraryRoot, bool quick)
{
    testOffAndSleep();
    testGridExact();
    testBarAnchoring();
    testBlockSizes (quick);
    testGridAlign();
    testGridAlignExtremeTempo();
    testTempoAndJump();
    testGridReanchorBackwards();
    testStoppedAndNotes();
    testFadesAndMix();
    testLimitsAndCpu (quick);
    testIdleEquivalence();
    testRobustness (quick);
    testProcessor (libraryRoot, quick);
}
