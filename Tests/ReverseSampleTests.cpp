// Swell Keys - phase 5 tests, package A: Sample Reverse, voice engine (A1-A18). Documentation/PHASE5_DESIGN.md §8.
// Owned by package A. Test helpers are copied into the anonymous namespace of this file (no shared test code).
// Synthetic material is built in memory or written as WAV files to a temporary folder; the real library (when given)
// is only read.
#include "TestCommon.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include "Engine/ReverseEngine/SampleReverse.h"
#include "Engine/SampleEngine/InstrumentLoader.h"
#include "Engine/SampleEngine/SampleAnalysis.h"
#include "Engine/VoiceManager/VoiceManager.h"
#include "Library/LibraryIndexer/LibraryIndex.h"
#include "Library/LibraryScanner/LibraryScanner.h"
#include "Library/Metadata/DisplayNames.h"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <map>

using namespace swellkeys;

#if defined(__has_feature)
 #if __has_feature(address_sanitizer)
  #define SWELL_KEYS_ASAN_BUILD 1
 #endif
#endif
#ifndef SWELL_KEYS_ASAN_BUILD
 #define SWELL_KEYS_ASAN_BUILD 0
#endif

namespace
{
constexpr double kSr = 48000.0;
using Mode = reverse::Mode;
using Params = reverse::SampleReverseParams;

//==============================================================================
// Synthetic instruments (in memory)
struct SampleSpec
{
    std::vector<std::vector<float>> ch;   // 1 or 2 channels
    double sr = kSr;
    int root = 60;
    bool int16 = false;
    bool release = false;
    juce::int64 startFrame = 0;
    juce::int64 usefulEnd = 0;            // 0 = unknown (endFrame is used)
};

Instrument::Ptr makeInstrument (const std::vector<SampleSpec>& specs)
{
    auto inst = Instrument::Ptr (new Instrument());
    inst->id = "synthetic/reverse";
    std::vector<int> roots, vels, rrs;
    std::vector<bool> rel;
    std::vector<float> tunes;
    std::vector<SampleAnalysis> an;
    for (auto& sp : specs)
    {
        SampleData d;
        d.isInt16 = sp.int16;
        d.numChannels = (int) sp.ch.size();
        d.numFrames = (juce::int64) sp.ch[0].size();
        d.sampleRate = sp.sr;
        const auto total = (size_t) d.stride() * (size_t) d.numChannels;
        if (d.isInt16) d.i16.calloc (total); else d.f32.calloc (total);
        for (int c = 0; c < d.numChannels; ++c)
        {
            const auto off = (size_t) c * (size_t) d.stride() + SampleData::kPadBefore;
            for (size_t i = 0; i < sp.ch[(size_t) c].size(); ++i)
            {
                const float v = sp.ch[(size_t) c][i];
                if (d.isInt16) d.i16[off + i] = (juce::int16) std::lround (juce::jlimit (-1.0f, 1.0f, v) * 32767.0f);
                else d.f32[off + i] = v;
            }
        }
        d.startFrame = sp.startFrame;
        d.endFrame = d.numFrames;
        d.usefulEndFrame = sp.usefulEnd;
        inst->samples.push_back (std::move (d));
        roots.push_back (sp.root);
        vels.push_back (-1);
        rrs.push_back (-1);
        rel.push_back (sp.release);
        tunes.push_back (0.0f);
        an.push_back ({});
    }
    LoadOptions opt;
    opt.loudnessMatch = false;
    finaliseInstrument (*inst, roots, vels, rrs, rel, tunes, an, opt);
    return inst;
}

// Value a voice reads at frame i (the padding around the data reads as silence).
float valueAt (const SampleData& d, int c, juce::int64 i)
{
    if (i < -SampleData::kPadBefore || i >= d.numFrames + SampleData::kPadAfter) return 0.0f;
    return d.isInt16 ? (float) d.channel16 (c)[i] * (1.0f / 32768.0f) : d.channel32 (c)[i];
}

float refHermite (const SampleData& d, int c, double pos)
{
    const auto idx = (juce::int64) std::floor (pos);
    const float frac = (float) (pos - (double) idx);
    const float y0 = valueAt (d, c, idx - 1), y1 = valueAt (d, c, idx), y2 = valueAt (d, c, idx + 1), y3 = valueAt (d, c, idx + 2);
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * frac + c2) * frac + c1) * frac + y1;
}

std::vector<float> ramp (int n) { std::vector<float> v ((size_t) n); for (int i = 0; i < n; ++i) v[(size_t) i] = -0.9f + 1.8f * (float) i / (float) n; return v; }
std::vector<float> noise (int n, int seed, float amp = 0.5f)
{
    juce::Random r (seed);
    std::vector<float> v ((size_t) n);
    for (auto& x : v) x = amp * (2.0f * r.nextFloat() - 1.0f);
    return v;
}
std::vector<float> sine (int n, double hz, float amp = 0.5f, double sr = kSr)
{
    std::vector<float> v ((size_t) n);
    for (int i = 0; i < n; ++i) v[(size_t) i] = amp * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / sr);
    return v;
}
std::vector<float> dc (int n, float v = 0.5f) { return std::vector<float> ((size_t) n, v); }
// Decaying harmonic tone (a plucked / struck note), with a little noise.
std::vector<float> tone (int n, double hz, double decaySeconds, int seed, double sr = kSr)
{
    juce::Random r (seed);
    std::vector<float> v ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        double x = 0;
        for (int h = 1; h <= 5; ++h) x += (0.4 / h) * std::sin (juce::MathConstants<double>::twoPi * hz * h * t + 0.2 * h);
        v[(size_t) i] = (float) (x * std::exp (-t / decaySeconds) * juce::jmin (1.0, t * 4000.0) + 0.002 * (r.nextDouble() * 2.0 - 1.0));
    }
    return v;
}

SampleSpec spec1 (std::vector<float> mono, bool int16 = false) { SampleSpec s; s.ch = { std::move (mono) }; s.int16 = int16; return s; }
SampleSpec spec2 (std::vector<float> l, std::vector<float> r, bool int16 = false) { SampleSpec s; s.ch = { std::move (l), std::move (r) }; s.int16 = int16; return s; }

//==============================================================================
// Rendering
VoiceManager::Settings settingsFor (Mode m, std::function<void (Params&)> tweak = {})
{
    VoiceManager::Settings s;
    s.polyphony = 128;
    s.env.attack = 0.0f;
    s.env.decay = 1.0f;
    s.env.sustain = 1.0f;
    s.env.release = 0.3f;
    s.env.exponential = true;
    s.reverse.mode = m;
    s.reverse.fadeInMs = 0.0f;
    s.reverse.fadeOutMs = 0.0f;
    s.reverse.lengthSeconds = reverse::kLengthFullSeconds;   // Full
    s.reverse.mix = 1.0f;
    if (tweak) tweak (s.reverse);
    return s;
}

struct Ev { int at; int type; int a; int b; };
enum { on = 0, off = 1, pedal = 2, mark = 3 };   // mark: only splits the blocks there (for 'beforeBlock')

struct Out
{
    std::vector<float> l, r;
    int freeAt = -1;          // first block end with no voice after one sounded (-1: never)
    int maxVoices = 0, maxChannels = 0;
};

Out renderSeq (VoiceManager& vm, const Instrument* inst, std::vector<Ev> evs, int total, int block = 512,
               std::function<float (int)> semis = {}, std::function<void (int)> beforeBlock = {})
{
    Out o;
    o.l.assign ((size_t) total, 0.0f);
    o.r.assign ((size_t) total, 0.0f);
    std::stable_sort (evs.begin(), evs.end(), [] (auto& x, auto& y) { return x.at < y.at; });
    size_t e = 0;
    bool sounded = false;
    for (int pos = 0; pos < total;)
    {
        while (e < evs.size() && evs[e].at <= pos)
        {
            auto& ev = evs[e++];
            if (ev.type == on) vm.noteOn (inst, 0, ev.a, ev.b);
            else if (ev.type == off) vm.noteOff (ev.a);
            else if (ev.type == pedal) vm.setSustainPedal (ev.a != 0);
        }
        if (beforeBlock) beforeBlock (pos);
        int n = juce::jmin (block, total - pos);
        if (e < evs.size()) n = juce::jmin (n, evs[e].at - pos);
        if (n <= 0) n = 1;
        const float s0 = semis ? semis (pos) : 0.0f, s1 = semis ? semis (pos + n) : 0.0f;
        vm.render (o.l.data() + pos, o.r.data() + pos, n, s0, s1);
        pos += n;
        const int active = vm.activeVoiceCount();
        o.maxVoices = juce::jmax (o.maxVoices, active);
        o.maxChannels = juce::jmax (o.maxChannels, vm.streamingChannelsHeld());
        if (active > 0) sounded = true;
        else if (sounded && o.freeAt < 0) o.freeAt = pos;
    }
    return o;
}

Out renderNote (const Instrument& inst, const VoiceManager::Settings& s, int key, int total, int block = 512, std::function<float (int)> semis = {})
{
    VoiceManager vm;
    vm.prepare (kSr);
    vm.setSettings (s);
    return renderSeq (vm, &inst, { { 0, on, key, 127 } }, total, block, std::move (semis));
}

float maxDiff (const Out& a, const Out& b, size_t from = 0, size_t to = SIZE_MAX)
{
    float m = 0;
    for (size_t i = from; i < juce::jmin (to, a.l.size()); ++i) m = juce::jmax (m, std::abs (a.l[i] - b.l[i]), std::abs (a.r[i] - b.r[i]));
    return m;
}
float maxStep (const std::vector<float>& v, size_t from = 1, size_t to = SIZE_MAX)
{
    float m = 0;
    for (size_t i = juce::jmax<size_t> (1, from); i < juce::jmin (to, v.size()); ++i) m = juce::jmax (m, std::abs (v[i] - v[i - 1]));
    return m;
}
double energy (const std::vector<float>& v, size_t from, size_t to)
{
    double e = 0;
    for (size_t i = from; i < juce::jmin (to, v.size()); ++i) e += (double) v[i] * v[i];
    return e;
}
double rmsDb (const std::vector<float>& v, size_t from, size_t to)
{
    const auto n = (double) juce::jmax<size_t> (1, juce::jmin (to, v.size()) - from);
    return 10.0 * std::log10 (energy (v, from, to) / n + 1e-30);
}
bool allFinite (const Out& o)
{
    for (size_t i = 0; i < o.l.size(); ++i) if (! std::isfinite (o.l[i]) || ! std::isfinite (o.r[i])) return false;
    return true;
}
bool silentFrom (const Out& o, size_t from)
{
    for (size_t i = from; i < o.l.size(); ++i) if (o.l[i] != 0.0f || o.r[i] != 0.0f) return false;
    return true;
}
bool same (double a, double b) { return std::equal_to<double>() (a, b); }   // exact comparison, on purpose
juce::String num (double v, int dec = 3) { return juce::String (v, dec); }

// The segment a note on 'key' reads (independent of the voice: the pure function, as the Reverse page uses it).
reverse::Segment segmentFor (const Instrument& inst, int key, const Params& p, float semis = 0.0f)
{
    int cand[KeyMap::kMaxCandidates];
    const int n = inst.keyMap.find (inst.zones, key, 127, false, cand);
    if (n <= 0) return {};
    const auto& z = inst.zones[(size_t) cand[0]];
    const auto& d = inst.samples[(size_t) z.sampleIndex];
    return reverse::computeSegment (d, p, reverse::playbackIncrement (d, z, key, semis, kSr), kSr);
}

constexpr int kFade = 96;   // the internal 2 ms fades at 48 kHz

//==============================================================================
// A1: Reverse, Full, at the root: output == sample[segHi - n].
void testA1()
{
    section ("Sample Reverse A1: exact reversed read (Full, root, no fades)");
    const int n = 24000;
    struct Mat { const char* name; SampleSpec spec; };
    std::vector<Mat> mats {
        { "mono ramp, int16", spec1 (ramp (n), true) },
        { "mono ramp, float", spec1 (ramp (n), false) },
        { "stereo noise, int16", spec2 (noise (n, 1), noise (n, 2), true) },
        { "stereo noise, float", spec2 (noise (n, 3), noise (n, 4), false) } };
    for (auto& m : mats)
    {
        auto inst = makeInstrument ({ m.spec });
        const auto s = settingsFor (Mode::reverse);
        const auto seg = segmentFor (*inst, 60, s.reverse);
        const auto out = renderNote (*inst, s, 60, n + 4000);
        const auto& d = inst->samples[0];
        const int len = (int) (seg.segHi - seg.segLo);
        float err = 0;
        for (int k = kFade; k < len - kFade; ++k)
        {
            const auto pos = (juce::int64) seg.segHi - k;
            err = juce::jmax (err, std::abs (out.l[(size_t) k] - valueAt (d, 0, pos)), std::abs (out.r[(size_t) k] - valueAt (d, d.numChannels > 1 ? 1 : 0, pos)));
        }
        check (seg.valid && same (seg.segHi, (double) n) && same (seg.segLo, 0.0) && err <= 1.0e-6f && silentFrom (out, (size_t) len + 1) && out.freeAt > 0 && out.freeAt <= len + 512,
               juce::String ("A1 ") + m.name + ": output == sample[segHi - n]",
               "max error " + juce::String (err, 9) + ", segment " + num (seg.segLo, 0) + ".." + num (seg.segHi, 0) + ", voice free at " + juce::String (out.freeAt));
    }
}

// A2: transposed reverse == reference Hermite read at the reversed positions.
void testA2()
{
    section ("Sample Reverse A2: transposed reverse (+12, -7 semitones)");
    const int n = 36000;
    for (bool i16 : { false, true })
    {
        auto inst = makeInstrument ({ spec2 (noise (n, 11), noise (n, 12), i16) });
        const auto& d = inst->samples[0];
        for (int semis : { 12, -7 })
        {
            const auto s = settingsFor (Mode::reverse);
            const int key = 60 + semis;
            const auto seg = segmentFor (*inst, key, s.reverse);
            const double inc = reverse::playbackIncrement (d, inst->zones[0], key, 0.0f, kSr);
            const int len = (int) std::floor ((seg.segHi - seg.segLo) / inc);
            const auto out = renderNote (*inst, s, key, len + 2000);
            float err = 0;
            double pos = seg.segHi;
            for (int k = 0; k < len - kFade; ++k, pos -= inc)
                if (k >= kFade)
                    err = juce::jmax (err, std::abs (out.l[(size_t) k] - refHermite (d, 0, pos)), std::abs (out.r[(size_t) k] - refHermite (d, 1, pos)));
            check (seg.valid && err <= 1.0e-4f, "A2 " + juce::String (semis > 0 ? "+" : "") + juce::String (semis) + " semitones, " + (i16 ? "int16" : "float")
                                                    + ": == reference Hermite read at segHi - n x inc",
                   "max error " + juce::String (err, 8) + ", inc " + num (inc, 5) + ", " + juce::String (len) + " samples");
        }
    }
}

// A3: the useful end skips a long near-silent tail.
void testA3 (const juce::File& tmp)
{
    section ("Sample Reverse A3: useful end (trailing analysis)");
    const int toneFrames = 48000, total = 48000 * 3;
    auto l = sine (toneFrames, 440.0, 0.5f);
    auto quiet = noise (total - toneFrames, 77, 1.0e-5f);   // -100 dB
    l.insert (l.end(), quiet.begin(), quiet.end());
    auto r = l;
    const float* chans[2] = { l.data(), r.data() };
    const auto a = analyseSample (chans, 2, total, kSr, 69);
    const auto postRoll = usefulEndPostRoll (kSr);
    const auto off = a.usefulEndFrame - toneFrames;
    check (off >= 0 && off <= postRoll + 480,
           "A3 usefulEndFrame sits within 10 ms (+10 ms post-roll) of the true end",
           "useful end " + juce::String (a.usefulEndFrame) + " (true end " + juce::String (toneFrames) + ", +" + num (1000.0 * (double) off / kSr, 2)
               + " ms); old tail (-80 dBFS) " + juce::String (a.tailEndFrame));

    auto sp = spec2 (l, r);
    sp.usefulEnd = a.usefulEndFrame;
    auto inst = makeInstrument ({ sp });
    auto firstAudible = [] (const Out& o) { for (size_t i = 0; i < o.l.size(); ++i) if (std::abs (o.l[i]) > 0.001f) return (int) i; return -1; };
    const auto out = renderNote (*inst, settingsFor (Mode::reverse), 60, 6000, 512);
    const int at = firstAudible (out);
    sp.usefulEnd = 0;
    auto unknown = makeInstrument ({ sp });
    const auto outUnknown = renderNote (*unknown, settingsFor (Mode::reverse), 60, total + 1000);
    const int atUnknown = firstAudible (outUnknown);
    check (at >= 0 && at <= 720, "A3 Reverse: first sample above -60 dBFS within 15 ms of note-on",
           num (1000.0 * at / kSr, 2) + " ms (without the useful end: " + num (1000.0 * atUnknown / kSr, 0) + " ms)");

    // Through the loader (RAM): the same value reaches SampleData::usefulEndFrame.
    auto folder = tmp.getChildFile ("A3/Keys/Quiet Tail");
    folder.createDirectory();
    auto file = folder.getChildFile ("Quiet Tail_A4.wav");
    {
        std::unique_ptr<juce::OutputStream> os (file.createOutputStream());
        juce::WavAudioFormat wav;
        auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (kSr).withNumChannels (2).withBitsPerSample (32));
        juce::AudioBuffer<float> b (2, total);
        b.copyFrom (0, 0, l.data(), total);
        b.copyFrom (1, 0, r.data(), total);
        if (w != nullptr) w->writeFromAudioSampleBuffer (b, 0, total);
    }
    DisplayNames names; names.loadBuiltIn();
    const auto model = LibraryScanner::scan (tmp.getChildFile ("A3"), names);
    const InstrumentEntry* e = model.instruments.empty() ? nullptr : &model.instruments.front();
    LoadOptions o; o.streaming = StreamingMode::off; o.loudnessMatch = false;
    const auto res = e != nullptr ? loadInstrument (*e, e->libraryRoot, o, {}, nullptr) : LoadResult();
    const juce::int64 loaded = res.instrument != nullptr ? res.instrument->samples[0].usefulEndFrame : -1;
    check (loaded == a.usefulEndFrame && ! res.analyses.empty() && res.analyses[0].second.usefulEndFrame == loaded,
           "A3 loader: SampleData::usefulEndFrame set from the fresh analysis (and returned for the index)",
           juce::String (loaded) + " vs " + juce::String (a.usefulEndFrame));
}

// A4: leading silence: the reverse ends at the onset; nothing after it.
void testA4()
{
    section ("Sample Reverse A4: the reverse ends at the onset (leading silence)");
    const int lead = 9600, body = 38400;
    auto l = std::vector<float> ((size_t) lead, 0.0f);
    auto t = tone (body, 330.0, 0.3, 5);
    l.insert (l.end(), t.begin(), t.end());
    const float* chans[1] = { l.data() };
    const auto a = analyseSample (chans, 1, (juce::int64) l.size(), kSr, 64);
    auto sp = spec1 (l);
    sp.startFrame = a.onsetFrame;       // what the loader does with trimLeadingSilence
    sp.usefulEnd = a.usefulEndFrame;
    auto inst = makeInstrument ({ sp });
    const auto s = settingsFor (Mode::reverse);
    const auto seg = segmentFor (*inst, 60, s.reverse);
    const int len = (int) std::ceil (seg.segHi - seg.segLo);
    const auto out = renderNote (*inst, s, 60, len + 4096, 512);

    // Block size 1 for the exact last read.
    VoiceManager vm; vm.prepare (kSr); vm.setSettings (s);
    vm.noteOn (inst.get(), 0, 60, 127);
    const auto* v = vm.firstActiveVoice();
    float scratchL[1], scratchR[1];
    int steps = 0;
    while (v != nullptr && ! v->isFree() && steps < len + 10) { scratchL[0] = scratchR[0] = 0; vm.render (scratchL, scratchR, 1, 0.0f, 0.0f); ++steps; }
    const double lastRead = v != nullptr ? v->getLastReverseRead() : -1.0;
    check (seg.valid && same (seg.segLo, (double) a.onsetFrame) && a.onsetFrame >= lead - 48 && a.onsetFrame <= lead
               && lastRead >= seg.segLo && lastRead < seg.segLo + 1.0,
           "A4 the last frame read is the onset (the leading silence is never played)",
           "onset " + juce::String (a.onsetFrame) + " (silence " + juce::String (lead) + "), last read " + num (lastRead, 2) + ", segLo " + num (seg.segLo, 1));
    check (out.freeAt > 0 && out.freeAt - len <= 512 && silentFrom (out, (size_t) len + 1),
           "A4 the voice is free within one block after segLo, no output after it",
           "segLo reached at " + juce::String (len) + ", free at block end " + juce::String (out.freeAt));
}

// A5: Ping-Pong once.
void testA5()
{
    section ("Sample Reverse A5: Ping-Pong (once)");
    const int n = 24000;
    auto inst = makeInstrument ({ spec2 (sine (n, 440.0, 0.5f), tone (n, 220.0, 0.4, 9)) });
    const auto s = settingsFor (Mode::pingPong, [] (Params& p) { p.startPct = 30.0f; });
    const auto seg = segmentFor (*inst, 60, s.reverse);
    const auto& d = inst->samples[0];
    const int S = (int) (seg.segHi - seg.segLo);
    // Block size 1: the exact length.
    VoiceManager vm; vm.prepare (kSr); vm.setSettings (s);
    vm.noteOn (inst.get(), 0, 60, 127);
    Out out;
    out.l.assign ((size_t) (2 * S + 100), 0.0f);
    out.r = out.l;
    int length = -1;
    for (int k = 0; k < (int) out.l.size(); ++k)
    {
        vm.render (out.l.data() + k, out.r.data() + k, 1, 0.0f, 0.0f);
        if (length < 0 && vm.activeVoiceCount() == 0) length = k + 1;
    }
    float err = 0;
    for (int k = kFade; k < 2 * S + 1 - kFade; ++k)
    {
        const double pos = k <= S ? seg.segHi - k : seg.segLo + (k - S);
        err = juce::jmax (err, std::abs (out.l[(size_t) k] - refHermite (d, 0, pos)), std::abs (out.r[(size_t) k] - refHermite (d, 1, pos)));
    }
    float localStep = 0;
    for (auto j = (juce::int64) seg.segLo - 50; j <= (juce::int64) seg.segLo + 50; ++j)
        localStep = juce::jmax (localStep, std::abs (valueAt (d, 0, j) - valueAt (d, 0, j - 1)));
    const float turnStep = maxStep (out.l, (size_t) (S - 50), (size_t) (S + 50));
    check (seg.valid && same (seg.segLo, 7200.0) && err <= 1.0e-6f, "A5 output = reversed then forward copy of [segLo, segHi]",
           "max error " + juce::String (err, 9) + ", segment " + num (seg.segLo, 0) + ".." + num (seg.segHi, 0));
    check (turnStep <= 1.5f * localStep, "A5 the turn is continuous (largest step <= 1.5 x the sample's local step)",
           "step at the turn " + juce::String (turnStep, 5) + ", local " + juce::String (localStep, 5));
    check (std::abs (length - 2 * S) <= 1, "A5 total length = 2 x segment +-1 sample",
           juce::String (length) + " samples for a segment of " + juce::String (S));
}

// A6: Reverse + Loop: crossfaded passes.
void testA6()
{
    section ("Sample Reverse A6: Reverse + Loop (30 ms equal-power crossfade)");
    const int n = 48000;
    auto s = settingsFor (Mode::reverse, [] (Params& p) { p.loop = true; p.crossfadeMs = 30.0f; });
    {
        auto inst = makeInstrument ({ spec2 (noise (n, 21), noise (n, 22)) });
        VoiceManager vm; vm.prepare (kSr); vm.setSettings (s);
        const auto out = renderSeq (vm, inst.get(), { { 0, on, 60, 127 } }, 48000 * 4);
        const auto* v = vm.firstActiveVoice();
        const int X = 1440, P = n - X;
        double worst = 0;
        juce::String detail;
        for (int k = 1; k <= 3; ++k)
        {
            const size_t t = (size_t) (k * P);
            const double seam = rmsDb (out.l, t, t + X), before = rmsDb (out.l, t - X, t), after = rmsDb (out.l, t + X, t + 2 * X);
            const double seamR = rmsDb (out.r, t, t + X), beforeR = rmsDb (out.r, t - X, t);
            worst = juce::jmax (worst, std::abs (seam - before), std::abs (seam - after), std::abs (seamR - beforeR));
            detail << "seam " << k << ": " << num (seam - before, 2) << " / " << num (seam - after, 2) << " dB; ";
        }
        check (worst <= 1.5 && v != nullptr && v->getReverseLoopCount() >= 4, "A6 noise: RMS over each seam within +-1.5 dB of its neighbours",
               detail + (v != nullptr ? juce::String (v->getReverseLoopCount()) + " passes" : juce::String ("voice gone")));
    }
    {
        auto inst = makeInstrument ({ spec2 (sine (n, 440.0), sine (n, 440.0)) });
        VoiceManager vm; vm.prepare (kSr); vm.setSettings (s);
        const auto out = renderSeq (vm, inst.get(), { { 0, on, 60, 127 }, { 48000 * 3, off, 60, 0 } }, 48000 * 4);
        const float step = maxStep (out.l, kFade);
        check (step < 0.05f && allFinite (out), "A6 sine: no click across the loop seams (largest step < 0.05)",
               "largest step " + juce::String (step, 4) + " (the sine alone: " + juce::String (0.5 * juce::MathConstants<double>::twoPi * 440.0 / kSr, 4) + ")");
    }
}

// A6b (regression): Reverse + Loop with the crossfade capped at half the segment, then the pitch raised while the note
// is held. The crossfade must stay continuous: a new pass starts at gain 0, the outgoing one ends at gain 0 first.
// A DC sample makes any gain step visible whatever the phase (two equal-power heads on DC sum smoothly).
void testA6CappedCrossfadeUnderBend()
{
    section ("Sample Reverse A6b: Reverse + Loop, crossfade capped at half the segment, pitch raised while held");
    auto inst = makeInstrument ({ spec2 (dc (96000, 0.5f), dc (96000, 0.5f)) });
    for (float target : { 0.0f, 2.0f, 12.0f, 24.0f })
    {
        auto s = settingsFor (Mode::reverse, [] (Params& p) { p.loop = true; p.lengthSeconds = 0.5f; p.crossfadeMs = 300.0f; });
        VoiceManager vm; vm.prepare (kSr); vm.setSettings (s);
        // Bend glides from 0 to 'target' semitones between 0.1 s and 0.2 s, after note-on.
        auto bend = [target] (int pos) { return target * (float) juce::jlimit (0.0, 1.0, (pos - 4800) / 4800.0); };
        const int total = 48000 * 4;
        const auto out = renderSeq (vm, inst.get(), { { 0, on, 60, 127 } }, total, 512, bend);
        const auto* v = vm.firstActiveVoice();
        const float step = maxStep (out.l, (size_t) kFade + 2);
        check (step < 0.005f && allFinite (out) && v != nullptr && v->getReverseLoopCount() >= 3,
               "A6b +" + num (target, 0) + " st: no gain step at any loop seam (largest step < 0.005 on a 0.5 DC)",
               "largest step " + juce::String (step, 5) + (v != nullptr ? ", " + juce::String (v->getReverseLoopCount()) + " passes" : juce::String (", voice gone")));
    }
}

// A7: Mix.
void testA7()
{
    section ("Sample Reverse A7: Mix (forward head + reverse head, equal power)");
    const int n = 48000;
    {   // Mix 0 == Forward, with a note-off, a looped sample and a bend.
        auto sp = spec2 (tone (n, 261.6, 0.5, 31), tone (n, 262.0, 0.5, 32));
        auto inst = makeInstrument ({ sp });
        auto bend = [] (int pos) { return 2.0f * std::sin ((float) pos / 9000.0f); };
        std::vector<Ev> evs { { 0, on, 60, 100 }, { 100, on, 64, 90 }, { 30000, off, 60, 0 }, { 40000, off, 64, 0 } };
        VoiceManager a, b;
        a.prepare (kSr); b.prepare (kSr);
        a.setSettings (settingsFor (Mode::forward));
        b.setSettings (settingsFor (Mode::reverse, [] (Params& p) { p.mix = 0.0f; p.fadeInMs = 50.0f; }));
        const auto ra = renderSeq (a, inst.get(), evs, 60000, 333, bend);
        const auto rb = renderSeq (b, inst.get(), evs, 60000, 333, bend);
        check (maxDiff (ra, rb) <= 1.0e-7f && ra.freeAt == rb.freeAt, "A7 Mix 0: output equals Forward mode",
               "max diff " + juce::String (maxDiff (ra, rb), 10) + ", voices end at " + juce::String (ra.freeAt) + " / " + juce::String (rb.freeAt));
    }
    auto inst = makeInstrument ({ spec2 (noise (n, 41), noise (n, 42)) });
    const auto& d = inst->samples[0];
    const auto fwd = renderNote (*inst, settingsFor (Mode::forward), 60, n);
    const auto rev = renderNote (*inst, settingsFor (Mode::reverse), 60, n);
    const auto half = renderNote (*inst, settingsFor (Mode::reverse, [] (Params& p) { p.mix = 0.5f; }), 60, n);
    {
        float err = 0;
        for (int k = kFade; k < n - kFade; ++k) err = juce::jmax (err, std::abs (rev.l[(size_t) k] - valueAt (d, 0, n - k)));
        check (err <= 1.0e-6f, "A7 Mix 100: pure Reverse (the forward head is silent)", "max error " + juce::String (err, 9));
    }
    {
        const size_t a = 4800, b = 24000;
        const double ef = energy (fwd.l, a, b) + energy (fwd.r, a, b), er = energy (rev.l, a, b) + energy (rev.r, a, b);
        const double em = energy (half.l, a, b) + energy (half.r, a, b);
        const double expected = 0.5 * ef + 0.5 * er;
        const double dB = 10.0 * std::log10 (em / expected);
        check (std::abs (dB) <= 0.5, "A7 Mix 50 on uncorrelated noise: energy = cos2 x Efwd + sin2 x Erev (+-0.5 dB)", num (dB, 3) + " dB");
    }
    {   // Mix moved during a note: constant material, so every step comes from the gains.
        auto dcInst = makeInstrument ({ spec2 (dc (96000), dc (96000)) });
        auto s = settingsFor (Mode::reverse, [] (Params& p) { p.loop = true; p.mix = 0.0f; });
        VoiceManager vm; vm.prepare (kSr); vm.setSettings (s);
        auto moves = [&] (int pos)
        {
            if (pos == 14400) { s.reverse.mix = 1.0f; vm.setSettings (s); }
            if (pos == 38400) { s.reverse.mix = 0.25f; vm.setSettings (s); }
        };
        const auto out = renderSeq (vm, dcInst.get(), { { 0, on, 60, 127 }, { 14400, mark, 0, 0 }, { 38400, mark, 0, 0 } }, 60000, 512, {}, moves);
        const float step = maxStep (out.l, 12000, 60000);
        const auto* v = vm.firstActiveVoice();
        check (step < 0.01f && v != nullptr && std::abs (v->getReverseMix() - 0.25f) < 1.0e-3f,
               "A7 Mix moved during a note (0 -> 100 -> 25 %): no step above 0.01 per sample (smoothed 20 ms)",
               "largest step " + juce::String (step, 5) + ", smoothed mix now " + (v != nullptr ? num (v->getReverseMix(), 3) : juce::String ("-")));

        auto sinInst = makeInstrument ({ spec2 (sine (96000, 440.0), sine (96000, 440.0)) });
        s.reverse.mix = 0.0f;
        VoiceManager vm2; vm2.prepare (kSr); vm2.setSettings (s);
        auto moves2 = [&] (int pos) { if (pos == 14400) { s.reverse.mix = 1.0f; vm2.setSettings (s); } };
        const auto out2 = renderSeq (vm2, sinInst.get(), { { 0, on, 60, 127 }, { 14400, mark, 0, 0 } }, 30000, 512, {}, moves2);
        const float step2 = maxStep (out2.l, 12000, 30000);
        check (step2 < 0.05f, "A7 Mix moved on a sine: no click", "largest step " + juce::String (step2, 4));
    }
}

// A8: synced length: the head reaches the attack point exactly one division after note-on.
void testA8()
{
    section ("Sample Reverse A8: Sync 1/2 at 120 BPM lands at note-on + 1.000 s");
    const int n = 48000 * 3;
    auto l = tone (n, 220.0, 0.6, 51);
    for (int i = 0; i < 8; ++i) l[(size_t) i] += 0.6f * (1.0f - (float) i / 8.0f);   // transient at the attack point
    auto inst = makeInstrument ({ spec2 (l, l) });
    const auto s = settingsFor (Mode::reverse, [] (Params& p) { p.sync = true; p.division = 3; p.bpm = 120.0; p.timeSigNum = 4; p.timeSigDen = 4; });
    for (int semis : { 0, 7, -5 })
    {
        VoiceManager vm; vm.prepare (kSr); vm.setSettings (s);
        vm.noteOn (inst.get(), 0, 60 + semis, 127);
        const auto* v = vm.firstActiveVoice();
        std::vector<float> L ((size_t) 60000, 0.0f), R = L;
        int freeAt = -1;
        for (int pos = 0; pos < 60000; pos += 4)
        {
            vm.render (L.data() + pos, R.data() + pos, 4, 0.0f, 0.0f);
            if (freeAt < 0 && vm.activeVoiceCount() == 0) freeAt = pos + 4;
        }
        size_t peakAt = 0;
        for (size_t i = 0; i < L.size(); ++i) if (std::abs (L[i]) > std::abs (L[peakAt])) peakAt = i;
        const double arrivalMs = 1000.0 * freeAt / kSr;
        check (v != nullptr && std::abs (arrivalMs - 1000.0) <= 1.0 && v->getLastReverseRead() < v->getReverseSegment().segLo + 2.0,
               "A8 " + juce::String (semis > 0 ? "+" : "") + juce::String (semis) + " semitones: the head reaches segLo at note-on + 1.000 s (+-1 ms)",
               "arrival " + num (arrivalMs, 3) + " ms (4-sample blocks), output peak at " + num (1000.0 * (double) peakAt / kSr, 2) + " ms");
    }
}

// A9: release-trigger zones always play forward.
void testA9()
{
    section ("Sample Reverse A9: release triggers play forward");
    auto main = spec2 (dc (48000, 0.0f), dc (48000, 0.0f));   // silent: only the release sample is heard
    auto rel = spec2 (tone (24000, 440.0, 0.1, 61), tone (24000, 441.0, 0.1, 62));
    rel.release = true;
    auto inst = makeInstrument ({ main, rel });
    std::vector<Ev> evs { { 0, on, 60, 100 }, { 4800, off, 60, 0 } };
    VoiceManager a, b;
    a.prepare (kSr); b.prepare (kSr);
    a.setSettings (settingsFor (Mode::forward));
    b.setSettings (settingsFor (Mode::reverse, [] (Params& p) { p.fadeInMs = 100.0f; }));
    renderSeq (a, inst.get(), evs, 4900);
    renderSeq (b, inst.get(), evs, 4900);
    bool relForward = false;
    for (int i = 0; i < VoiceManager::kPoolSize; ++i)
        if (! b.voiceAt (i).isFree() && b.voiceAt (i).isReleaseTrigger()) relForward = b.voiceAt (i).getReverseMode() == Mode::forward;
    a.prepare (kSr); b.prepare (kSr);
    const auto ra = renderSeq (a, inst.get(), evs, 40000);
    const auto rb = renderSeq (b, inst.get(), evs, 40000);
    float p = 0; for (auto x : ra.l) p = juce::jmax (p, std::abs (x));
    check (relForward && maxDiff (ra, rb) <= 1.0e-6f && p > 0.05f, "A9 release-trigger output in Reverse mode == Forward render",
           "max diff " + juce::String (maxDiff (ra, rb), 9) + ", release peak " + num (p, 3));
}

// A10: chords: voices are independent.
void testA10()
{
    section ("Sample Reverse A10: chord == sum of single notes");
    std::vector<SampleSpec> specs;
    for (int root : { 48, 55, 60, 64 })
    {
        const double hz = 440.0 * std::pow (2.0, (root - 69) / 12.0);
        auto sp = spec2 (tone (96000, hz, 0.8, root), tone (96000, hz * 1.001, 0.8, root + 100));
        sp.root = root;
        specs.push_back (sp);
    }
    auto inst = makeInstrument (specs);
    const auto s = settingsFor (Mode::reverse, [] (Params& p) { p.lengthSeconds = 1.5f; p.fadeInMs = 30.0f; p.fadeOutMs = 20.0f; });
    VoiceManager vm; vm.prepare (kSr); vm.setSettings (s);
    std::vector<Ev> evs;
    for (int k : { 48, 55, 60, 64 }) evs.push_back ({ 0, on, k, 110 });
    std::vector<int> counts;
    const auto chord = renderSeq (vm, inst.get(), evs, 80000, 512, {}, [&] (int pos) { if (pos == 512) counts.push_back (vm.activeVoiceCount()); });
    Out sum;
    sum.l.assign (80000, 0.0f); sum.r = sum.l;
    for (int k : { 48, 55, 60, 64 })
    {
        VoiceManager one; one.prepare (kSr); one.setSettings (s);
        const auto o = renderSeq (one, inst.get(), { { 0, on, k, 110 } }, 80000);
        for (size_t i = 0; i < sum.l.size(); ++i) { sum.l[i] += o.l[i]; sum.r[i] += o.r[i]; }
    }
    check (maxDiff (chord, sum) <= 1.0e-5f && ! counts.empty() && counts[0] == 4, "A10 4-note chord == sum of the single-note renders, 4 voices",
           "max diff " + juce::String (maxDiff (chord, sum), 9) + ", " + juce::String (counts.empty() ? -1 : counts[0]) + " voices");
}

// A11: sustain pedal.
void testA11()
{
    section ("Sample Reverse A11: sustain pedal");
    auto inst = makeInstrument ({ spec2 (tone (48000, 330.0, 0.5, 71), tone (48000, 331.0, 0.5, 72)) });
    VoiceManager vm; vm.prepare (kSr);
    vm.setSettings (settingsFor (Mode::reverse, [] (Params& p) { p.loop = true; }));
    renderSeq (vm, inst.get(), { { 0, on, 60, 100 }, { 1000, pedal, 1, 0 }, { 4800, off, 60, 0 } }, 9600);
    const auto* v = vm.firstActiveVoice();
    const bool sustained = v != nullptr && v->getState() == Voice::State::sustained && vm.activeVoiceCount() == 1;
    vm.setSustainPedal (false);
    float l[64] = {}, r[64] = {};
    vm.render (l, r, 64, 0.0f, 0.0f);
    const bool released = v != nullptr && v->getState() == Voice::State::released;
    for (int i = 0; i < 400 && vm.activeVoiceCount() > 0; ++i) { std::fill (l, l + 64, 0.0f); std::fill (r, r + 64, 0.0f); vm.render (l, r, 64, 0.0f, 0.0f); }
    check (sustained && released && vm.activeVoiceCount() == 0, "A11 note-off with the pedal down keeps the reverse voice (sustained); pedal up releases it",
           juce::String ("sustained ") + (sustained ? "yes" : "no") + ", released " + (released ? "yes" : "no"));
}

// A12 / A13: changes during a note are latched (only new notes use them).
void testA12A13()
{
    section ("Sample Reverse A12-A13: settings latched at note-on");
    auto inst = makeInstrument ({ spec2 (sine (72000, 110.0), tone (72000, 330.0, 0.6, 81)) });
    auto base = settingsFor (Mode::reverse, [] (Params& p) { p.lengthSeconds = 1.2f; p.fadeInMs = 40.0f; p.fadeOutMs = 30.0f; });
    auto renderWith = [&] (std::function<void (VoiceManager::Settings&)> change, bool secondNote, Mode* secondMode)
    {
        VoiceManager vm; vm.prepare (kSr); vm.setSettings (base);
        std::vector<Ev> evs { { 0, on, 60, 120 }, { 9600, mark, 0, 0 } };
        if (secondNote) evs.push_back ({ 24000, on, 67, 100 });
        auto o = renderSeq (vm, inst.get(), evs, 48000, 512, {}, [&] (int pos)
        {
            if (pos == 9600 && change) { auto s = base; change (s); vm.setSettings (s); }
            if (pos == 24000 && secondMode != nullptr)
                for (int i = 0; i < VoiceManager::kPoolSize; ++i)
                    if (! vm.voiceAt (i).isFree() && vm.voiceAt (i).getNoteNumber() == 67) *secondMode = vm.voiceAt (i).getReverseMode();
        });
        if (secondMode != nullptr)
            for (int i = 0; i < VoiceManager::kPoolSize; ++i)
                if (! vm.voiceAt (i).isFree() && vm.voiceAt (i).getNoteNumber() == 67) *secondMode = vm.voiceAt (i).getReverseMode();
        return o;
    };
    const auto ref = renderWith ({}, false, nullptr);
    for (auto target : { Mode::forward, Mode::pingPong })
    {
        const auto sw = renderWith ([target] (VoiceManager::Settings& s) { s.reverse.mode = target; }, false, nullptr);
        Mode second = Mode::reverse;
        const auto sw2 = renderWith ([target] (VoiceManager::Settings& s) { s.reverse.mode = target; }, true, &second);
        check (maxDiff (ref, sw) <= 1.0e-6f && second == target && allFinite (sw2) && maxStep (sw2.l, kFade) < 0.05f,
               juce::String ("A12 Reverse -> ") + reverse::modeName (target) + " mid-note: the running voice is unchanged, the next note uses the new mode",
               "max diff " + juce::String (maxDiff (ref, sw), 9) + ", new note mode " + reverse::modeName (second) + ", largest step " + juce::String (maxStep (sw2.l, kFade), 4));
    }
    const auto changed = renderWith ([] (VoiceManager::Settings& s)
    {
        s.reverse.startPct = 40.0f; s.reverse.endPct = 60.0f; s.reverse.lengthSeconds = 0.2f; s.reverse.sync = true;
        s.reverse.fadeInMs = 500.0f; s.reverse.fadeOutMs = 1.0f; s.reverse.loop = true; s.reverse.crossfadeMs = 200.0f; s.reverse.bpm = 77.0;
    }, false, nullptr);
    check (maxDiff (ref, changed) <= 1.0e-6f, "A13 Start / End / Length / Sync / fades / Loop changed mid-note: the running voice is unchanged",
           "max diff " + juce::String (maxDiff (ref, changed), 9));
}

// No click where a reverse starts or stops mid-waveform, even with 0 ms fades (the internal 2 ms fades).
void testNoClickEdges()
{
    section ("Sample Reverse: no click at the segment edges (fades at 0 ms)");
    auto inst = makeInstrument ({ spec2 (sine (96000, 440.0), sine (96000, 440.0)) });
    struct Case { const char* name; Mode mode; bool loop; };
    for (auto c : { Case { "Reverse", Mode::reverse, false }, Case { "Ping-Pong", Mode::pingPong, false }, Case { "Ping-Pong + Loop", Mode::pingPong, true },
                    Case { "Reverse + Loop (2 ms crossfade)", Mode::reverse, true } })
    {
        const auto s = settingsFor (c.mode, [c] (Params& p) { p.startPct = 37.3f; p.endPct = 81.7f; p.loop = c.loop; p.crossfadeMs = 0.0f; });
        const auto out = renderNote (*inst, s, 60, 150000, 512, [] (int pos) { return 0.3f * std::sin ((float) pos / 7000.0f); });
        const float step = maxStep (out.l);
        check (step < 0.05f && allFinite (out), juce::String ("no click: ") + c.name + ", segment cut mid-cycle, fades 0 ms, with a bend",
               "largest step " + juce::String (step, 4) + " (the sine alone: 0.0288)");
    }
}

// Forward mode ignores every Sample Reverse setting (the engine runs today's code).
void testForwardUntouched()
{
    section ("Sample Reverse: Forward mode is unchanged");
    auto inst = makeInstrument ({ spec2 (tone (48000, 261.6, 0.5, 91), tone (48000, 262.0, 0.5, 92), true) });
    std::vector<Ev> evs { { 0, on, 60, 100 }, { 500, on, 67, 80 }, { 20000, off, 60, 0 }, { 30000, off, 67, 0 } };
    VoiceManager a, b;
    a.prepare (kSr); b.prepare (kSr);
    a.setSettings (settingsFor (Mode::forward, [] (Params& p) { p = Params(); }));
    b.setSettings (settingsFor (Mode::forward, [] (Params& p) { p.startPct = 50; p.endPct = 70; p.loop = true; p.mix = 0.3f; p.sync = true; p.fadeInMs = 900; }));
    const auto ra = renderSeq (a, inst.get(), evs, 60000, 300, [] (int pos) { return (float) pos / 30000.0f; });
    const auto rb = renderSeq (b, inst.get(), evs, 60000, 300, [] (int pos) { return (float) pos / 30000.0f; });
    const bool identical = std::memcmp (ra.l.data(), rb.l.data(), ra.l.size() * sizeof (float)) == 0
                        && std::memcmp (ra.r.data(), rb.r.data(), ra.r.size() * sizeof (float)) == 0;
    check (identical, "Forward: every reverse setting changed, output byte-identical (memcmp)");
}

//==============================================================================
// Streamed instruments (A14, A15): WAV files in a temporary library.
bool writeWav (const juce::File& file, double seconds, int root, int seed, int leadingSilence = 2000, double tailSilenceSeconds = 0.0)
{
    file.deleteFile();
    file.getParentDirectory().createDirectory();
    const int frames = (int) ((seconds + tailSilenceSeconds) * kSr);
    const int toneEnd = (int) (seconds * kSr);
    juce::AudioBuffer<float> buf (2, frames);
    buf.clear();
    const double hz = 440.0 * std::pow (2.0, (root - 69) / 12.0);
    juce::Random rnd (seed);
    for (int c = 0; c < 2; ++c)
    {
        auto* d = buf.getWritePointer (c);
        for (int i = leadingSilence; i < toneEnd; ++i)
        {
            const double t = (double) (i - leadingSilence) / kSr;
            double v = 0;
            for (int h = 1; h <= 6; ++h) v += (0.45 / h) * std::sin (juce::MathConstants<double>::twoPi * hz * h * t + 0.3 * c * h);
            v *= std::exp (-t / (0.6 * seconds)) * juce::jmin (1.0, t * 2000.0);
            d[i] = (float) (v + 0.01 * (rnd.nextDouble() * 2.0 - 1.0));
        }
    }
    std::unique_ptr<juce::OutputStream> os (file.createOutputStream());
    if (os == nullptr) return false;
    juce::WavAudioFormat wav;
    auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (kSr).withNumChannels (2).withBitsPerSample (16));
    return w != nullptr && w->writeFromAudioSampleBuffer (buf, 0, frames);
}

LoadOptions streamOpts (StreamingMode m, int preload = 8192, double reverseSeconds = 0.0)
{
    LoadOptions o;
    o.streaming = m;
    o.preloadFrames = preload;
    o.reverseResidentSeconds = reverseSeconds;
    return o;
}

LoadResult loadEntry (const InstrumentEntry& e, const LoadOptions& o) { return loadInstrument (e, e.libraryRoot, o, {}, nullptr); }

// A RAM copy whose useful ends equal the windows of 'other' (streamed): its reverse heads read the same frames.
Instrument::Ptr ramMatching (const InstrumentEntry& e, const Instrument& other)
{
    auto r = loadEntry (e, streamOpts (StreamingMode::off));
    if (r.instrument == nullptr) return nullptr;
    for (size_t i = 0; i < r.instrument->samples.size() && i < other.samples.size(); ++i)
    {
        Params p;
        const auto seg = reverse::computeSegment (other.samples[i], p, 1.0, kSr);
        r.instrument->samples[i].usefulEndFrame = seg.windowHi;
    }
    return r.instrument;
}

Out renderPhrase (const Instrument& inst, const VoiceManager::Settings& s, bool offline, std::vector<int> keys, int total)
{
    VoiceManager vm;
    vm.prepare (kSr);
    vm.setSettings (s);
    vm.setNonRealtime (offline);
    std::vector<Ev> evs;
    int t = 0;
    for (auto k : keys) { evs.push_back ({ t, on, k, 100 }); evs.push_back ({ t + 30000, off, k, 0 }); t += 7000; }
    return renderSeq (vm, &inst, evs, total, 512, [] (int pos) { return 0.5f * std::sin ((float) pos / 20000.0f); });
}

void testStreamed (const juce::File& tmp, bool quick)
{
    section ("Sample Reverse A14: streamed instruments (reverse heads read RAM only)");
    auto root = tmp.getChildFile ("A14");
    auto folder = root.getChildFile ("Keys").getChildFile ("Rev Stream");
    const bool written = writeWav (folder.getChildFile ("Rev Stream_C3.wav"), 3.0, 48, 1)
                      && writeWav (folder.getChildFile ("Rev Stream_C4.wav"), 10.0, 60, 2)
                      && writeWav (folder.getChildFile ("Rev Stream_C5.wav"), 1.0, 72, 3, 1000, 4.0);   // 1 s tone + 4 s of silence
    DisplayNames names; names.loadBuiltIn();
    const auto model = LibraryScanner::scan (root, names);
    const InstrumentEntry* e = model.instruments.empty() ? nullptr : &model.instruments.front();
    if (! written || e == nullptr || e->samples.size() != 3) { check (false, "A14 synthetic streamed library written and scanned"); return; }

    juce::SharedResourcePointer<DiskStreamer> streamerHold;   // keeps the process-wide streamer alive for the whole test
    auto& streamer = streamerHold.getObject();
    const auto st = loadEntry (*e, streamOpts (StreamingMode::always));
    const auto stRev = loadEntry (*e, streamOpts (StreamingMode::always, 8192, 8.0));
    if (st.instrument == nullptr || stRev.instrument == nullptr) { check (false, "A14 streamed loads", st.error + stRev.error); return; }
    const auto& S = *st.instrument;
    const std::vector<int> keys { 48, 53, 60, 65, 72, 60, 48 };
    const auto rev100 = settingsFor (Mode::reverse, [] (Params& p) { p.fadeInMs = 5.0f; p.fadeOutMs = 5.0f; });

    {   // Without residency: clamped to the resident part, == RAM over that window, no channel, no underrun.
        bool clamped = true;
        juce::String windows;
        for (auto& d : S.samples)
        {
            const auto seg = reverse::computeSegment (d, Params(), 1.0, kSr);
            clamped = clamped && d.isStreamed() && seg.clampedByResidency && seg.windowHi == d.numFrames - 3;
            windows << num ((double) (seg.windowHi - seg.windowLo) / kSr, 3) << " s ";
        }
        auto ram = ramMatching (*e, S);
        const auto under0 = streamer.underruns();
        const auto a = renderPhrase (*ram, rev100, false, keys, 96000);
        const auto b = renderPhrase (S, rev100, false, keys, 96000);
        check (clamped && ram != nullptr && maxDiff (a, b) <= 1.0e-6f && streamer.underruns() == under0 && b.maxChannels == 0 && allFinite (b),
               "A14 no residency: window clamped to the resident part; real-time render == RAM over it, no channel, no underrun",
               "windows " + windows + "| max diff " + juce::String (maxDiff (a, b), 9) + ", channels " + juce::String (b.maxChannels)
                   + ", underruns +" + juce::String ((int) (streamer.underruns() - under0)));
    }
    {   // Reverse-resident version (8 s).
        const auto& R = *stRev.instrument;
        bool okWindows = same (R.reverseResidentSeconds, 8.0);
        juce::String detail;
        for (auto& d : R.samples)
        {
            const auto seg = reverse::computeSegment (d, Params(), 1.0, kSr);
            const auto usefulAfterStart = (double) (reverse::usefulEndOf (d) - d.startFrame) / kSr;
            if (usefulAfterStart <= 7.99) okWindows = okWindows && ! seg.clampedByResidency && seg.windowHi == reverse::usefulEndOf (d);
            else okWindows = okWindows && seg.clampedByResidency && std::abs ((double) (seg.windowHi - seg.windowLo) / kSr - 8.0) < 0.01;
            detail << num (usefulAfterStart, 2) << " s useful -> " << num ((double) (seg.windowHi - seg.windowLo) / kSr, 2) << " s"
                   << (d.isStreamed() ? " (streamed)" : " (RAM)") << "; ";
        }
        check (okWindows && R.streamedSampleCount() == 1, "A14 reverseResidentSeconds = 8: full window for samples up to 8 s, 8 s for the longer one",
               detail + "RAM " + juce::File::descriptionOfSizeInBytes ((juce::int64) R.memoryBytes()) + " vs "
                   + juce::File::descriptionOfSizeInBytes ((juce::int64) S.memoryBytes()));
        auto ram = ramMatching (*e, R);
        const auto under0 = streamer.underruns();
        const auto rt = renderPhrase (R, rev100, false, keys, 200000);
        const auto off = renderPhrase (R, rev100, true, keys, 200000);
        const auto ramOut = renderPhrase (*ram, rev100, true, keys, 200000);
        check (same (maxDiff (rt, off), 0.0) && maxDiff (off, ramOut) <= 1.0e-6f && streamer.underruns() == under0,
               "A14 reverse-resident: offline == real-time render (== RAM), no underrun",
               "rt/offline diff " + juce::String (maxDiff (rt, off), 9) + ", vs RAM " + juce::String (maxDiff (off, ramOut), 9));
    }
    {   // Mix 50 %: the forward head streams (offline) and equals RAM.
        auto ram = ramMatching (*e, S);
        const auto mix50 = settingsFor (Mode::reverse, [] (Params& p) { p.mix = 0.5f; p.fadeInMs = 5.0f; });
        const auto pp50 = settingsFor (Mode::pingPong, [] (Params& p) { p.mix = 0.5f; p.loop = true; });
        const auto a = renderPhrase (*ram, mix50, true, keys, 150000);
        const auto b = renderPhrase (S, mix50, true, keys, 150000);
        const auto c = renderPhrase (*ram, pp50, true, keys, 150000);
        const auto d = renderPhrase (S, pp50, true, keys, 150000);
        check (maxDiff (a, b) <= 1.0e-6f && maxDiff (c, d) <= 1.0e-6f && b.maxChannels > 0 && allFinite (b),
               "A14 Mix 50 %: the forward head streams and equals the RAM render offline (Reverse, Ping-Pong + Loop)",
               "max diff " + juce::String (maxDiff (a, b), 9) + " / " + juce::String (maxDiff (c, d), 9) + ", " + juce::String (b.maxChannels) + " streams");
    }
    {   // Memory guard.
        auto o = streamOpts (StreamingMode::always, 8192, 8.0);
        o.reverseResidentBudgetBytes = 100000;
        const double tiny = reverseResidentSecondsFor (*e, o);
        o.reverseResidentBudgetBytes = reverseResidentExtraBytes (*e, o, 4.0);
        const double four = reverseResidentSecondsFor (*e, o);
        const auto guarded = loadEntry (*e, o);
        const auto extra = guarded.instrument != nullptr ? (juce::int64) guarded.instrument->memoryBytes() - (juce::int64) S.memoryBytes() : -1;
        check (same (tiny, kMinReverseResidentSeconds) && std::abs (four - 4.0) < 0.01 && guarded.instrument != nullptr
                   && same (guarded.instrument->reverseResidentSeconds, four) && extra <= o.reverseResidentBudgetBytes + 4096,
               "A14 memory guard: the seconds are scaled down to fit the budget (never below 1.5 s)",
               "tiny budget -> " + num (tiny, 3) + " s; budget " + juce::File::descriptionOfSizeInBytes (o.reverseResidentBudgetBytes) + " -> "
                   + num (four, 3) + " s, extra RAM " + juce::File::descriptionOfSizeInBytes (extra) + "; full 8 s would add "
                   + juce::File::descriptionOfSizeInBytes (reverseResidentExtraBytes (*e, o, 8.0)));
    }

    section ("Sample Reverse A15: useful end of an index written before phase 5");
    {
        // The index analyses as phase 3 stored them (no "uend").
        const auto ramLoad = loadEntry (*e, streamOpts (StreamingMode::off));
        std::map<juce::String, SampleAnalysis> fresh;
        for (auto& [path, a] : ramLoad.analyses) fresh[path] = a;
        InstrumentEntry old = *e;
        for (auto& s : old.samples)
        {
            auto a = LibraryIndex::analysisFromVar (LibraryIndex::analysisToVar ([&] { auto c = fresh[s.relativePath]; c.usefulEndFrame = 0; return c; }()));
            s.analysis = a;
        }
        const bool noUend = std::all_of (old.samples.begin(), old.samples.end(), [] (auto& s) { return s.analysis.done && s.analysis.usefulEndFrame == 0; });
        const auto res = loadEntry (old, streamOpts (StreamingMode::always));
        bool allMatch = res.instrument != nullptr && res.analyses.size() == old.samples.size();
        juce::String detail;
        for (auto& [path, a] : res.analyses)
        {
            const auto want = fresh[path].usefulEndFrame;
            allMatch = allMatch && std::abs (a.usefulEndFrame - want) <= 1;
            detail << juce::File (path).getFileNameWithoutExtension() << " " << juce::String (a.usefulEndFrame) << " (fresh " << juce::String (want) << "); ";
        }
        if (res.instrument != nullptr)
            for (size_t i = 0; i < res.instrument->samples.size(); ++i)
                allMatch = allMatch && res.instrument->samples[i].isStreamed()
                        && std::abs (res.instrument->samples[i].usefulEndFrame - fresh[res.instrument->samples[i].relativePath].usefulEndFrame) <= 1;
        check (noUend && allMatch, "A15 cached analyses without \"uend\": the loader computes it from the file end and returns it in 'analyses'", detail);

        // Only the tail is read.
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        juce::String chunks;
        bool tailOnly = true;
        for (auto& s : old.samples)
        {
            std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (e->libraryRoot.getChildFile (s.relativePath)));
            if (reader == nullptr) { tailOnly = false; continue; }
            int read = 0;
            const auto u = computeUsefulEndFromTail (*reader, s.analysis.peakDb, &read);
            const int whole = (int) ((reader->lengthInSamples + kUsefulEndChunkFrames - 1) / kUsefulEndChunkFrames);
            const int expected = (int) ((reader->lengthInSamples - (u - usefulEndPostRoll (kSr)) + kUsefulEndChunkFrames) / kUsefulEndChunkFrames);
            tailOnly = tailOnly && read <= expected && read <= whole && u > 0;
            chunks << juce::File (s.relativePath).getFileNameWithoutExtension() << ": " << juce::String (read) << " of " << juce::String (whole) << " chunks; ";
        }
        check (tailOnly, "A15 the reader decodes only the chunks after the useful end (backwards from the end)", chunks);

        SampleAnalysis a; a.done = true; a.usefulEndFrame = 987654;
        const auto back = LibraryIndex::analysisFromVar (LibraryIndex::analysisToVar (a));
        auto noKey = LibraryIndex::analysisToVar (a);
        noKey.getDynamicObject()->removeProperty ("uend");
        check (back.usefulEndFrame == 987654 && LibraryIndex::analysisFromVar (noKey).usefulEndFrame == 0 && LibraryIndex::formatVersion == 1,
               "A15 LibraryIndex round trip of \"uend\" (absent = 0, format version 1)");
    }
    juce::ignoreUnused (quick);
}

//==============================================================================
// A16: CPU.
void testA16 (bool quick)
{
    section ("Sample Reverse A16: CPU, 128 voices, 512-sample blocks at 48 kHz");
    std::vector<SampleSpec> specs;
    for (int k = 0; k < 128; ++k)
    {
        auto sp = spec2 (noise (96000, k + 1), noise (96000, k + 300), true);   // the cost does not depend on the content
        sp.root = k;
        specs.push_back (sp);
    }
    auto inst = makeInstrument (specs);
    auto measure = [&] (const VoiceManager::Settings& s)
    {
        double best = 1e30;
        for (int run = 0; run < (quick ? 3 : 5); ++run)
        {
            VoiceManager vm; vm.prepare (kSr); vm.setSettings (s);
            for (int k = 0; k < 128; ++k) vm.noteOn (inst.get(), 0, k, 100);
            std::vector<float> l (512), r (512);
            for (int b = 0; b < 8; ++b) vm.render (l.data(), r.data(), 512, 0.0f, 0.0f);
            std::vector<double> us;
            for (int b = 0; b < 50; ++b)
            {
                const auto t0 = juce::Time::getHighResolutionTicks();
                vm.render (l.data(), r.data(), 512, 0.0f, 0.0f);
                us.push_back (juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1.0e6);
            }
            if (vm.activeVoiceCount() != 128) return -1.0;
            std::nth_element (us.begin(), us.begin() + 25, us.end());
            best = juce::jmin (best, us[25]);
        }
        return best;
    };
    auto s = settingsFor (Mode::forward);
    s.polyphony = 128;
    const double fwd = measure (s);
    auto r100 = settingsFor (Mode::reverse); r100.polyphony = 128;
    auto r50 = settingsFor (Mode::reverse, [] (Params& p) { p.mix = 0.5f; }); r50.polyphony = 128;
    auto pp = settingsFor (Mode::pingPong, [] (Params& p) { p.loop = true; }); pp.polyphony = 128;
    const double rev = measure (r100), mix = measure (r50), ping = measure (pp);
    const double block = 512.0 / kSr * 1.0e6;
    // Under AddressSanitizer every memory access is instrumented: the ratios mean nothing there (reported only).
    const bool timed = ! SWELL_KEYS_ASAN_BUILD;
    check (fwd > 0 && rev > 0 && (! timed || rev <= 1.3 * fwd), juce::String ("A16 Reverse, Mix 100: at most 1.3 x Forward") + (timed ? "" : " (ASan build: reported, not checked)"),
           "Forward " + num (fwd, 1) + " us, Reverse " + num (rev, 1) + " us (x" + num (rev / fwd, 2) + "), Ping-Pong + Loop " + num (ping, 1)
               + " us per 512 samples (block = " + num (block, 0) + " us; Forward = " + num (100.0 * fwd / block, 1) + " % of it)");
    check (mix > 0 && (! timed || mix <= 2.3 * fwd), juce::String ("A16 Reverse, Mix 50: at most 2.3 x Forward") + (timed ? "" : " (ASan build: reported, not checked)"), num (mix, 1) + " us (x" + num (mix / fwd, 2) + ")");
}

// A17: the ADSR applies on top of the reverse.
void testA17()
{
    section ("Sample Reverse A17: ADSR on top of the reverse (attack 200 ms)");
    auto inst = makeInstrument ({ spec2 (dc (96000), dc (96000)) });
    auto s = settingsFor (Mode::reverse);
    s.env.attack = 0.2f;
    const auto out = renderNote (*inst, s, 60, 24000);
    Envelope env;
    env.setSampleRate (kSr);
    env.noteOn (s.env);
    double worst = 0;
    for (int k = 0; k < 24000; ++k)
    {
        const float e = env.next();
        if (k < kFade || e < 1.0e-3f) continue;
        worst = juce::jmax (worst, std::abs (20.0 * std::log10 ((double) out.l[(size_t) k] / (0.5 * e))));
    }
    check (worst <= 0.5, "A17 output / reversed reference follows the ADSR curve (+-0.5 dB)", "largest deviation " + num (worst, 5) + " dB");
}

// A18: the pure function and the voice agree.
void testA18()
{
    section ("Sample Reverse A18: computeSegment == what the voice reads");
    auto sp = spec2 (tone (120000, 220.0, 1.0, 101), tone (120000, 221.0, 1.0, 102));
    sp.sr = 44100.0;
    sp.startFrame = 300;
    sp.usefulEnd = 110000;
    auto inst = makeInstrument ({ sp });
    struct Case { const char* name; int key; std::function<void (Params&)> set; };
    std::vector<Case> cases {
        { "Full, root", 60, [] (Params&) {} },
        { "Start 20 / End 80, 0.5 s, +7", 67, [] (Params& p) { p.startPct = 20; p.endPct = 80; p.lengthSeconds = 0.5f; } },
        { "Start 50 / End 52 (min 5 %), -12", 48, [] (Params& p) { p.startPct = 50; p.endPct = 52; } },
        { "Sync 1/8 at 97 BPM, 6/8, -3", 57, [] (Params& p) { p.sync = true; p.division = 1; p.bpm = 97.0; p.timeSigNum = 6; p.timeSigDen = 8; } },
        { "Sync 1 Bar at 140 BPM, Ping-Pong, +2", 62, [] (Params& p) { p.mode = Mode::pingPong; p.sync = true; p.division = 4; p.bpm = 140.0; } } };
    for (auto& c : cases)
    {
        auto s = settingsFor (Mode::reverse, c.set);
        const auto want = segmentFor (*inst, c.key, s.reverse);
        VoiceManager vm; vm.prepare (kSr); vm.setSettings (s);
        vm.noteOn (inst.get(), 0, c.key, 127);
        const auto* v = vm.firstActiveVoice();
        std::vector<float> l (64), r (64);
        int guard = 0;
        while (v != nullptr && ! v->isFree() && guard++ < 200000) vm.render (l.data(), r.data(), 16, 0.0f, 0.0f);
        if (v == nullptr) { check (false, juce::String ("A18 ") + c.name); continue; }
        const auto& got = v->getReverseSegment();
        const double inc = reverse::playbackIncrement (inst->samples[0], inst->zones[0], c.key, 0.0f, kSr);
        const double endAt = s.reverse.mode == Mode::pingPong ? got.segHi : got.segLo;   // Ping-Pong ends at segHi
        const double lastErr = std::abs (v->getLastReverseRead() - endAt);
        check (want.valid && got.valid && same (got.segLo, want.segLo) && same (got.segHi, want.segHi) && same (v->getFirstReverseRead(), want.segHi)
                   && lastErr <= juce::jmax (1.0, inc),
               juce::String ("A18 ") + c.name + ": first read = segHi, last read at the end of the segment (within one increment)",
               "segment " + num (want.segLo, 1) + ".." + num (want.segHi, 1) + ", first read " + num (v->getFirstReverseRead(), 1) + ", last "
                   + num (v->getLastReverseRead(), 2) + " (inc " + num (inc, 3) + ")");
    }
    {   // Invalid segment (shorter than 64 frames): the voice plays Forward.
        auto tiny = makeInstrument ({ spec2 (tone (200, 440.0, 0.1, 5), tone (200, 440.0, 0.1, 6)) });
        VoiceManager vm; vm.prepare (kSr); vm.setSettings (settingsFor (Mode::reverse, [] (Params& p) { p.startPct = 80; }));
        vm.noteOn (tiny.get(), 0, 60, 127);
        const auto* v = vm.firstActiveVoice();
        check (v != nullptr && v->getReverseMode() == Mode::forward && ! v->getReverseSegment().valid,
               "A18 a segment shorter than 64 frames is invalid: the voice plays Forward");
    }
}

//==============================================================================
// Real library (read only).
void testRealLibrary (const juce::File& root, bool quick)
{
    section ("Sample Reverse with the real library (" + root.getFullPathName() + ")");
    DisplayNames names; names.loadBuiltIn(); names.loadOverrides (root);
    const auto model = LibraryScanner::scan (root, names);
    if (model.instruments.empty()) { check (false, "real library scanned"); return; }
    const auto order = model.browseOrder();
    std::vector<int> picks { order.front() };
    if (! quick && order.size() > 2) { picks.push_back (order[order.size() / 3]); picks.push_back (order[2 * order.size() / 3]); }
    for (auto index : picks)
    {
        const auto& e = model.instruments[(size_t) index];
        const auto res = loadEntry (e, LoadOptions());
        if (res.instrument == nullptr) { check (false, "load " + e.id, res.error); continue; }
        const auto& inst = *res.instrument;
        bool sane = true;
        double trimmed = 0, window = 0;
        for (auto& d : inst.samples)
        {
            sane = sane && d.usefulEndFrame > d.startFrame && d.usefulEndFrame <= d.endFrame;
            trimmed += (double) (d.endFrame - reverse::usefulEndOf (d)) / d.sampleRate;
            window += (double) (reverse::usefulEndOf (d) - d.startFrame) / d.sampleRate;
        }
        const auto ns = (double) juce::jmax<size_t> (1, inst.samples.size());
        check (sane, e.id + ": every sample has a useful end inside [start, end]",
               juce::String ((int) inst.samples.size()) + " samples, mean reversible window " + num (window / ns, 2) + " s, mean near-silent tail skipped "
                   + num (trimmed / ns, 2) + " s");

        std::vector<int> keys;
        for (int k = inst.lowestRoot; k <= inst.highestRoot; k += juce::jmax (1, (inst.highestRoot - inst.lowestRoot) / 6)) keys.push_back (k);
        for (auto mode : { Mode::reverse, Mode::pingPong })
        {
            Params defaults;   // the plug-in defaults: 3 s, fades 10 ms, Mix 100 %
            defaults.mode = mode;
            VoiceManager::Settings s;
            s.reverse = defaults;
            int latestOnset = 0, notes = 0;
            bool fine = true;
            for (auto k : keys)
            {
                VoiceManager vm; vm.prepare (kSr); vm.setSettings (s);
                const auto o = renderSeq (vm, &inst, { { 0, on, k, 100 }, { 48000 * 6, off, k, 0 } }, 48000 * 8);
                int first = -1;
                float pk = 0;
                for (size_t i = 0; i < o.l.size(); ++i) { pk = juce::jmax (pk, std::abs (o.l[i])); if (first < 0 && std::abs (o.l[i]) > 0.001f) first = (int) i; }
                fine = fine && allFinite (o) && pk > 0.001f && o.freeAt > 0;
                latestOnset = juce::jmax (latestOnset, first);
                ++notes;
            }
            check (fine, e.id + ": " + reverse::modeName (mode) + " (defaults) on " + juce::String (notes) + " keys: audible, finite, every voice ends",
                   "latest first sample above -60 dBFS " + num (1000.0 * latestOnset / kSr, 1) + " ms after note-on");
        }

        // Streamed with the reverse-resident version (the processor's request): RAM-equal reverse.
        const auto rev = loadEntry (e, streamOpts (StreamingMode::always, 8192, 8.0));
        const auto plain = loadEntry (e, streamOpts (StreamingMode::always, 8192));
        if (rev.instrument != nullptr && plain.instrument != nullptr)
        {
            auto ram = ramMatching (e, *rev.instrument);
            int clamped = 0;
            for (auto& d : rev.instrument->samples) clamped += reverse::computeSegment (d, Params(), 1.0, kSr).clampedByResidency;
            const auto s = settingsFor (Mode::reverse, [] (Params& p) { p.lengthSeconds = 3.0f; p.fadeInMs = 10.0f; p.fadeOutMs = 10.0f; });
            const auto a = renderPhrase (*ram, s, true, keys, 48000 * 6);
            const auto b = renderPhrase (*rev.instrument, s, false, keys, 48000 * 6);
            check (rev.instrument->reverseResidentSeconds > 0.0 && maxDiff (a, b) <= 1.0e-6f,
                   e.id + ": reverse-resident streamed version (always, 8 s): real-time reverse == RAM",
                   num (rev.instrument->reverseResidentSeconds, 2) + " s resident, " + juce::String (clamped) + "/" + juce::String ((int) rev.instrument->samples.size())
                       + " samples longer than that, RAM " + juce::File::descriptionOfSizeInBytes ((juce::int64) rev.instrument->memoryBytes()) + " vs "
                       + juce::File::descriptionOfSizeInBytes ((juce::int64) plain.instrument->memoryBytes()) + " plain streamed, "
                       + juce::File::descriptionOfSizeInBytes ((juce::int64) inst.memoryBytes()) + " in RAM; max diff " + juce::String (maxDiff (a, b), 9));
        }
    }
}
}

void runReverseSampleTests (const juce::File& libraryRoot, bool quick)
{
    auto tmp = testTempFolder().getChildFile ("swellkeys-reverse-sample-tests");
    tmp.deleteRecursively();
    tmp.createDirectory();

    testA1();
    testA2();
    testA3 (tmp);
    testA4();
    testA5();
    testA6();
    testA6CappedCrossfadeUnderBend();
    testA7();
    testA8();
    testA9();
    testA10();
    testA11();
    testA12A13();
    testNoClickEdges();
    testForwardUntouched();
    testStreamed (tmp, quick);
    testA16 (quick);
    testA17();
    testA18();
    tmp.deleteRecursively();

    if (libraryRoot.isDirectory())
        testRealLibrary (libraryRoot, quick);
}
