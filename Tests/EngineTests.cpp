// Swell Keys - offline engine tests.
// Usage: SwellKeysTests [library folder] [--quick] [--report file.md] [--screenshots folder] [--fx-only] [--reverse-only]
// Without a folder, the library tests use $SWELL_KEYS_LIBRARY, else they are skipped (synthetic tests still run).
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "UI/Components/Dialogs.h"
#include "Engine/SampleMapping/NoteNames.h"
#include "Engine/SampleEngine/InstrumentLoader.h"
#include "Engine/SampleEngine/SampleAnalysis.h"
#include "Utilities/AppPaths.h"
#include "TestCommon.h"
#include <thread>

#if JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
#endif
// Lets queued JUCE messages (async updates, change broadcasts) run, without a modal loop.
void pumpMessages (int ms)
{
   #if JUCE_MAC
    CFRunLoopRunInMode (kCFRunLoopDefaultMode, ms / 1000.0, false);
   #else
    juce::Thread::sleep (ms);
   #endif
}


using namespace swellkeys;

static int passed = 0, failed = 0;
static juce::StringArray failures;
static int expectingFailures = 0, expectedFailures = 0;

void check (bool ok, const juce::String& what, const juce::String& detail)
{
    const juce::String text = what + (detail.isNotEmpty() ? "  (" + detail + ")" : juce::String());
    if (expectingFailures > 0)
    {
        if (! ok) ++expectedFailures;
        std::cout << (ok ? "  [ok, not counted]   " : "  [expected failure] ") << text << std::endl;
        return;
    }
    if (ok) ++passed; else { ++failed; failures.add (what + (detail.isNotEmpty() ? " -> " + detail : juce::String())); }
    std::cout << (ok ? "  [ok]   " : "  [FAIL] ") << text << std::endl;
}

ExpectedFailures::ExpectedFailures() : before (expectedFailures) { ++expectingFailures; }
ExpectedFailures::~ExpectedFailures() { --expectingFailures; }
int ExpectedFailures::count() const { return expectedFailures - before; }

juce::File testTempFolder()
{
    static const juce::File folder = []
    {
        auto f = juce::File::getSpecialLocation (juce::File::tempDirectory)
                     .getChildFile ("swellkeys-tests-" + juce::String::toHexString (juce::Random().nextInt64()));
        f.deleteRecursively();
        f.createDirectory();
        return f;
    }();
    return folder;
}

void section (const juce::String& s) { std::cout << "\n== " << s << std::endl; }

//==============================================================================
// Synthetic material
static Instrument::Ptr makeSineInstrument (std::vector<int> roots, double seconds = 2.0, double sr = 48000.0,
                                           std::vector<int> vels = {}, std::vector<int> rrs = {}, std::vector<bool> rel = {},
                                           float level = 0.5f, bool withLoop = false)
{
    auto inst = Instrument::Ptr (new Instrument());
    inst->id = "synthetic/sine";
    std::vector<float> tunes;
    std::vector<SampleAnalysis> an;
    if (vels.empty()) vels.assign (roots.size(), -1);
    if (rrs.empty()) rrs.assign (roots.size(), -1);
    if (rel.empty()) rel.assign (roots.size(), false);
    for (size_t i = 0; i < roots.size(); ++i)
    {
        SampleData d;
        d.isInt16 = false;
        d.numChannels = 2;
        d.numFrames = (juce::int64) (seconds * sr);
        d.sampleRate = sr;
        d.f32.calloc ((size_t) d.stride() * 2);
        const double hz = 440.0 * std::pow (2.0, (roots[i] - 69) / 12.0);
        for (int c = 0; c < 2; ++c)
        {
            auto* p = d.f32.get() + (size_t) c * (size_t) d.stride() + SampleData::kPadBefore;
            for (juce::int64 n = 0; n < d.numFrames; ++n) p[n] = level * (float) std::sin (juce::MathConstants<double>::twoPi * hz * (double) n / sr);
        }
        d.startFrame = 0;
        d.endFrame = d.numFrames;
        if (withLoop)
        {
            // Loop of a whole number of cycles in the middle of the sample: seamless.
            const auto period = sr / hz;
            const auto cycles = std::floor ((double) d.numFrames * 0.25 / period);
            d.loopStart = (juce::int64) std::round (period * std::floor ((double) d.numFrames * 0.25 / period));
            d.loopEnd = d.loopStart + (juce::int64) std::round (period * cycles);
            d.hasLoop = d.loopEnd > d.loopStart + 16;
        }
        inst->samples.push_back (std::move (d));
        tunes.push_back (0.0f);
        SampleAnalysis a; a.done = false; an.push_back (a);
    }
    LoadOptions opt; opt.loudnessMatch = false;
    finaliseInstrument (*inst, roots, vels, rrs, rel, tunes, an, opt);
    return inst;
}

// Frequency of a steady signal from positive-going zero crossings (linear interpolation).
static double measureHz (const float* x, int n, double sr)
{
    double first = -1, last = -1; int count = 0;
    for (int i = 1; i < n; ++i)
        if (x[i - 1] < 0.0f && x[i] >= 0.0f)
        {
            const double t = (double) (i - 1) + (double) (-x[i - 1]) / (double) (x[i] - x[i - 1]);
            if (first < 0) first = t; else ++count;
            last = t;
        }
    return count > 0 ? sr * count / (last - first) : 0.0;
}

static float peakOf (const std::vector<float>& v, size_t from = 0, size_t to = SIZE_MAX)
{
    float p = 0; to = juce::jmin (to, v.size());
    for (size_t i = from; i < to; ++i) p = juce::jmax (p, std::abs (v[i]));
    return p;
}

static float maxStep (const std::vector<float>& v, size_t from, size_t to)
{
    float m = 0; to = juce::jmin (to, v.size());
    for (size_t i = juce::jmax<size_t> (1, from); i < to; ++i) m = juce::jmax (m, std::abs (v[i] - v[i - 1]));
    return m;
}

struct Render { std::vector<float> l, r; };

// Drives a VoiceManager directly: events are (sample, type, a, b). type 0 = note on, 1 = note off, 2 = pedal.
struct Ev { int at; int type; int a; int b; };
static Render renderVoices (VoiceManager& vm, const Instrument* inst, std::vector<Ev> evs, int total, double sr, float semis = 0.0f, int block = 256)
{
    Render out; out.l.assign ((size_t) total, 0.0f); out.r.assign ((size_t) total, 0.0f);
    std::sort (evs.begin(), evs.end(), [] (auto& x, auto& y) { return x.at < y.at; });
    size_t e = 0;
    for (int pos = 0; pos < total;)
    {
        while (e < evs.size() && evs[e].at <= pos)
        {
            auto& ev = evs[e++];
            if (ev.type == 0) vm.noteOn (inst, 0, ev.a, ev.b);
            else if (ev.type == 1) vm.noteOff (ev.a);
            else vm.setSustainPedal (ev.a != 0);
        }
        int n = juce::jmin (block, total - pos);
        if (e < evs.size()) n = juce::jmin (n, evs[e].at - pos);
        if (n <= 0) n = 1;
        vm.render (out.l.data() + pos, out.r.data() + pos, n, semis, semis);
        pos += n;
    }
    juce::ignoreUnused (sr);
    return out;
}

//==============================================================================
static void testNoteNames()
{
    section ("Note names and file-name parsing");
    auto p = parseSampleName ("Classic Rhodes_C#2_91", OctaveConvention::c5is60);
    check (p && p->midiNote == 25 && p->velocity == 91 && p->instrument == "Classic Rhodes", "Classic Rhodes_C#2_91 -> note 25, vel 91 (C5 = 60)");
    p = parseSampleName ("Piano_Db3_v64_rr2", OctaveConvention::c4is60);
    check (p && p->midiNote == 49 && p->velocity == 64 && p->roundRobin == 2, "Piano_Db3_v64_rr2 -> 49, v64, rr2 (C4 = 60)");
    p = parseSampleName ("Rel_Piano_C3", OctaveConvention::c4is60);
    check (p && p->isRelease && p->midiNote == 48, "Rel_Piano_C3 -> release trigger, 48");
    p = parseSampleName ("Undistingurshed_B7_91", OctaveConvention::c5is60);
    check (p && p->midiNote == 95, "B7 -> 95 (top of the Swell libraries)");
    check (! parseSampleName ("Ambience loop", OctaveConvention::c5is60).has_value(), "name without a note is rejected");
    check (midiNoteName (60) == "C4" && midiNoteName (60, OctaveConvention::c5is60) == "C5" && midiNoteName (21) == "A0", "note display names");
}

static void testKeyMapAndEnvelope()
{
    section ("Key map");
    std::vector<Zone> zones (3);
    zones[0].rootNote = 48; zones[1].rootNote = 52; zones[2].rootNote = 60;
    KeyMap::assignRanges (zones, { -1, -1, -1 }, 24);
    check (zones[0].loKey == 24 && zones[0].hiKey == 49, "lowest zone 24..49", juce::String (zones[0].loKey) + ".." + juce::String (zones[0].hiKey));
    check (zones[1].loKey == 50 && zones[1].hiKey == 55, "middle zone 50..55 (tie at 50 goes to the upper root)", juce::String (zones[1].loKey) + ".." + juce::String (zones[1].hiKey));
    check (zones[2].loKey == 56 && zones[2].hiKey == 84, "top zone 56..84 (24 semitones of stretch)", juce::String (zones[2].loKey) + ".." + juce::String (zones[2].hiKey));

    std::vector<Zone> layered (3);
    for (auto& z : layered) z.rootNote = 60;
    KeyMap::assignRanges (layered, { 40, 90, 127 }, 12);
    check (layered[0].loVel == 1 && layered[0].hiVel == 40 && layered[1].loVel == 41 && layered[1].hiVel == 90
           && layered[2].loVel == 91 && layered[2].hiVel == 127, "velocity layers split at 40 / 90 / 127");
    KeyMap km; km.build (layered);
    int out[KeyMap::kMaxCandidates];
    check (km.find (layered, 60, 30, false, out) == 1 && out[0] == 0 && km.find (layered, 60, 100, false, out) == 1 && out[0] == 2, "velocity selects its layer");
    check (km.find (layered, 90, 100, false, out) == 0, "keys beyond the stretch limit are silent");

    section ("Envelope");
    const double sr = 48000;
    Envelope env; env.setSampleRate (sr);
    Envelope::Params p; p.attack = 0.1f; p.sustain = 1.0f; p.release = 0.5f; p.exponential = false;
    env.noteOn (p);
    int n = 0; while (env.getStage() == Envelope::Stage::attack && n < 100000) { env.next(); ++n; }
    check (std::abs (n - 4800) <= 2, "linear attack reaches 1.0 in 100 ms", juce::String (n) + " samples");
    env.noteOff (0.5f); n = 0; while (env.isActive() && n < 200000) { env.next(); ++n; }
    check (std::abs (n - 24000) <= 3, "linear release reaches 0 in 500 ms", juce::String (n) + " samples");
    p.exponential = true; env.noteOn (p);
    n = 0; while (env.getStage() == Envelope::Stage::attack && n < 100000) { env.next(); ++n; }
    check (std::abs (n - 4800) <= 3, "exponential attack reaches 1.0 in 100 ms", juce::String (n) + " samples");
    env.noteOff (0.5f); n = 0; while (env.isActive() && n < 200000) { env.next(); ++n; }
    check (std::abs (n - 24000) <= 3, "exponential release reaches -80 dB in 500 ms", juce::String (n) + " samples");
    p.attack = 0; p.decay = 0.2f; p.sustain = 0.5f; env.noteOn (p);
    for (int i = 0; i < 48000; ++i) env.next();
    check (std::abs (env.getLevel() - 0.5f) < 1e-4f && env.getStage() == Envelope::Stage::sustain, "decay settles on the sustain level");
    env.kill (0.005f); n = 0; while (env.isActive() && n < 10000) { env.next(); ++n; }
    check (n <= 241, "kill fade lasts 5 ms", juce::String (n) + " samples");
}

static void testVoices()
{
    section ("Voices: pitch, interpolation, sample rates");
    for (double host : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        auto inst = makeSineInstrument ({ 60 }, 2.0, 48000.0);
        VoiceManager vm; vm.prepare (host);
        auto s = vm.getSettings(); s.env.release = 0.2f; s.velocitySensitivity = 0; vm.setSettings (s);
        auto r = renderVoices (vm, inst.get(), { { 0, 0, 60, 127 } }, (int) (host * 0.5), host);
        const auto hz = measureHz (r.l.data() + (int) (host * 0.1), (int) (host * 0.3), host);
        check (std::abs (1200.0 * std::log2 (hz / 261.6256)) < 1.0, "root note at host " + juce::String (host / 1000.0, 1) + " kHz plays 261.63 Hz", juce::String (hz, 3) + " Hz");
        vm.resetImmediately();
        r = renderVoices (vm, inst.get(), { { 0, 0, 67, 127 } }, (int) (host * 0.5), host);
        const auto hz2 = measureHz (r.l.data() + (int) (host * 0.1), (int) (host * 0.3), host);
        check (std::abs (1200.0 * std::log2 (hz2 / 391.9954)) < 1.0, "+7 semitones from one sample at " + juce::String (host / 1000.0, 1) + " kHz", juce::String (hz2, 3) + " Hz");
    }
    {
        auto inst = makeSineInstrument ({ 60 });
        VoiceManager vm; vm.prepare (48000);
        auto r = renderVoices (vm, inst.get(), { { 0, 0, 60, 127 } }, 24000, 48000, 0.5f);   // +50 cents (fine tune / bend path)
        const auto hz = measureHz (r.l.data() + 4800, 14400, 48000);
        check (std::abs (1200.0 * std::log2 (hz / 261.6256) - 50.0) < 1.0, "pitch offset +50 cents", juce::String (hz, 3) + " Hz");
        auto s = vm.getSettings(); s.transpose = 12; vm.setSettings (s);
        r = renderVoices (vm, inst.get(), { { 0, 0, 60, 127 } }, 24000, 48000);
        const auto hz3 = measureHz (r.l.data() + 4800, 14400, 48000);
        check (std::abs (hz3 / 523.2511 - 1.0) < 0.001, "transpose +12", juce::String (hz3, 3) + " Hz");
    }
    {
        // Interpolation quality: 7 semitones up from a 1 kHz-ish sine; residual vs ideal sine.
        auto inst = makeSineInstrument ({ 84 }, 1.0, 48000.0, {}, {}, {}, 0.5f);
        VoiceManager vm; vm.prepare (44100);
        auto s = vm.getSettings(); s.velocitySensitivity = 0; vm.setSettings (s);
        auto r = renderVoices (vm, inst.get(), { { 0, 0, 91, 127 } }, 22050, 44100);
        const double f = 440.0 * std::pow (2.0, (91 - 69) / 12.0);
        // Fit phase by least squares on sin/cos at f, measure residual.
        double sc = 0, cc = 0, ss = 0, xs = 0, xc = 0;
        for (int i = 4410; i < 17640; ++i)
        {
            const double t = i / 44100.0, a = std::sin (juce::MathConstants<double>::twoPi * f * t), b = std::cos (juce::MathConstants<double>::twoPi * f * t);
            ss += a * a; cc += b * b; sc += a * b; xs += r.l[(size_t) i] * a; xc += r.l[(size_t) i] * b;
        }
        const double det = ss * cc - sc * sc, A = (xs * cc - xc * sc) / det, B = (xc * ss - xs * sc) / det;
        double err = 0, sig = 0;
        for (int i = 4410; i < 17640; ++i)
        {
            const double t = i / 44100.0;
            const double ideal = A * std::sin (juce::MathConstants<double>::twoPi * f * t) + B * std::cos (juce::MathConstants<double>::twoPi * f * t);
            err += (r.l[(size_t) i] - ideal) * (r.l[(size_t) i] - ideal); sig += ideal * ideal;
        }
        const double snr = 10.0 * std::log10 (sig / juce::jmax (err, 1e-30));
        check (snr > 60.0, "Hermite interpolation: 2.6 kHz sine transposed +7 st and resampled 48 -> 44.1 kHz, SNR > 60 dB", juce::String (snr, 1) + " dB");
    }

    section ("Voices: release, sustain pedal, repeated notes, polyphony, stealing");
    {
        auto inst = makeSineInstrument ({ 60 }, 4.0);
        VoiceManager vm; vm.prepare (48000);
        auto s = vm.getSettings(); s.env.release = 0.3f; s.velocitySensitivity = 0; vm.setSettings (s);
        auto r = renderVoices (vm, inst.get(), { { 0, 0, 60, 127 }, { 24000, 1, 60, 0 } }, 48000, 48000);
        check (peakOf (r.l, 24000 + 14400 + 100) < 0.5f * 1e-4f * 1.01f, "note-off: silent 300 ms later (-80 dB)");
        const float steady = maxStep (r.l, 12000, 23990), atRelease = maxStep (r.l, 23990, 24100);
        check (atRelease <= steady * 1.01f, "note-off without click (no step larger than the waveform itself)");
        check (vm.activeVoiceCount() == 0, "voice freed after its release");

        r = renderVoices (vm, inst.get(), { { 0, 2, 1, 0 }, { 0, 0, 60, 127 }, { 4800, 1, 60, 0 }, { 72000, 2, 0, 0 } }, 120000, 48000);
        check (peakOf (r.l, 60000, 71000) > 0.4f, "sustain pedal holds a released note");
        check (peakOf (r.l, 72000 + 14400 + 200) < 1e-4f, "pedal up releases it");

        std::vector<Ev> rep;
        for (int i = 0; i < 40; ++i) rep.push_back ({ i * 600, 0, 60, 100 });
        renderVoices (vm, inst.get(), rep, 40 * 600 + 10, 48000);
        // Each previous strike fades in 120 ms: at one strike every 12.5 ms about 10 overlap, never 40.
        check (vm.activeVoiceCount() <= 12, "40 repeats of one key at 80 notes/s: earlier strikes fade (bounded overlap)", juce::String (vm.activeVoiceCount()) + " voices");
        vm.allSoundOff(); renderVoices (vm, inst.get(), {}, 2000, 48000);
        check (vm.activeVoiceCount() == 0, "all sound off clears every voice");
    }
    for (int poly : { 32, 64, 128, 256 })
    {
        std::vector<int> roots; for (int k = 24; k <= 95; ++k) roots.push_back (k);
        auto inst = makeSineInstrument (roots, 3.0, 48000.0, {}, {}, {}, 0.01f);
        VoiceManager vm; vm.prepare (48000);
        auto s = vm.getSettings(); s.polyphony = poly; s.env.release = 2.0f; vm.setSettings (s);
        std::vector<Ev> evs;
        for (int i = 0; i < 300; ++i) { evs.push_back ({ i * 16, 0, 24 + (i * 7) % 72, 90 }); }
        auto r = renderVoices (vm, inst.get(), evs, 300 * 16 + 4800, 48000);
        int counted = vm.activeVoiceCount();
        bool finite = true; for (auto v : r.l) finite &= std::isfinite (v);
        check (counted <= poly + VoiceManager::kSpareVoices && finite, "polyphony " + juce::String (poly) + ": 300 overlapping notes stay within the limit", juce::String (counted) + " voices incl. fading");
    }
    {
        // Stealing must not click: polyphony 4, steady chord, then a 5th note.
        auto inst = makeSineInstrument ({ 48, 55, 60, 64, 67 }, 3.0);
        VoiceManager vm; vm.prepare (48000);
        auto s = vm.getSettings(); s.polyphony = 4; s.velocitySensitivity = 0; vm.setSettings (s);
        auto r = renderVoices (vm, inst.get(), { { 0, 0, 48, 100 }, { 0, 0, 55, 100 }, { 0, 0, 60, 100 }, { 0, 0, 64, 100 }, { 24000, 0, 67, 100 } }, 36000, 48000);
        const float steady = maxStep (r.l, 12000, 23990), around = maxStep (r.l, 23990, 24400);
        check (around < steady * 1.6f, "voice stealing fades the stolen voice (no click)", "max step " + juce::String (around, 4) + " vs steady " + juce::String (steady, 4));
    }
    {
        // Round robin rotates, release triggers fire on note-off.
        auto inst = makeSineInstrument ({ 60, 60, 60, 60 }, 1.0, 48000.0, { -1, -1, -1, -1 }, { 1, 2, 3, -1 }, { false, false, false, true });
        VoiceManager vm; vm.prepare (48000);
        renderVoices (vm, inst.get(), { { 0, 0, 60, 100 } }, 10, 48000);
        check (vm.activeVoiceCount() == 1, "round-robin group plays one sample per strike");
        vm.resetImmediately();
        auto r = renderVoices (vm, inst.get(), { { 0, 0, 60, 100 }, { 4800, 1, 60, 0 } }, 4810, 48000);
        check (vm.activeVoiceCount() >= 2, "release trigger starts on note-off", juce::String (vm.activeVoiceCount()) + " voices");
    }
    {
        // A looped sample sustains past its end; a one-shot ends.
        auto inst = makeSineInstrument ({ 60 }, 0.5, 48000.0, {}, {}, {}, 0.5f, true);
        VoiceManager vm; vm.prepare (48000);
        auto r = renderVoices (vm, inst.get(), { { 0, 0, 60, 127 } }, 96000, 48000);
        check (peakOf (r.l, 80000) > 0.1f && maxStep (r.l, 40000, 96000) < 0.05f, "forward loop: sustains 2 s from a 0.5 s sample, seamless");
        auto one = makeSineInstrument ({ 60 }, 0.5);
        vm.resetImmediately();
        r = renderVoices (vm, one.get(), { { 0, 0, 60, 127 } }, 48000, 48000);
        check (peakOf (r.l, 24100) == 0.0f && vm.activeVoiceCount() == 0 && maxStep (r.l, 23500, 24100) < 0.05f, "one-shot ends with a short fade at the end of the file");
    }
}

//==============================================================================
// Regression tests for the defects found by the code review (each one failed or crashed before its fix).
static void putLE32 (juce::MemoryOutputStream& o, juce::uint32 v) { o.writeInt ((int) v); }
static void putChunk (juce::MemoryOutputStream& o, const char* id, juce::uint32 declaredSize, const void* data, size_t bytes)
{
    o.write (id, 4); putLE32 (o, declaredSize); if (bytes > 0) o.write (data, bytes);
    if (bytes & 1) o.writeByte (0);
}
static juce::MemoryBlock fmtChunkData()
{
    juce::MemoryOutputStream f;
    f.writeShort (1); f.writeShort (2); f.writeInt (48000); f.writeInt (48000 * 4); f.writeShort (4); f.writeShort (16);
    return f.getMemoryBlock();
}
static juce::MemoryBlock smplChunkData (int unity)
{
    juce::MemoryOutputStream s;
    for (int i = 0; i < 9; ++i) s.writeInt (i == 3 ? unity : 0);   // manufacturer, product, period, unity, fraction, smpte x2, loops, sampler data
    return s.getMemoryBlock();
}

static void testRegressions()
{
    section ("Regressions from the code review");
    {
        // Killing a slot on every block must not restart the fade: the voices reach zero and free their slot.
        auto inst = makeSineInstrument ({ 60 }, 0.5, 48000.0, {}, {}, {}, 0.5f, true);   // looped: never ends by itself
        VoiceManager vm; vm.prepare (48000);
        renderVoices (vm, inst.get(), { { 0, 0, 60, 127 }, { 0, 0, 64, 127 } }, 4800, 48000);
        std::vector<float> l (256), r (256);
        for (int b = 0; b < 40; ++b) { vm.killSlot (0); vm.render (l.data(), r.data(), 256, 0, 0); }
        check (vm.countForSlot (0) == 0 && ! vm.isSlotInUse (0), "killSlot called on every block still frees the slot", juce::String (vm.countForSlot (0)) + " voices left");
    }
    {
        // Tiny loop + extreme pitch: the increment is larger than the loop. Position must stay inside the loop.
        auto inst = makeSineInstrument ({ 60 }, 0.5, 48000.0, {}, {}, {}, 0.5f, true);
        auto& d = inst->samples[0];
        d.loopEnd = d.loopStart + 20;
        VoiceManager vm; vm.prepare (48000);
        auto rnd = renderVoices (vm, inst.get(), { { 0, 0, 60, 127 } }, 96000, 48000, 60.0f);   // +60 st = 32x speed
        bool finite = true; for (auto v : rnd.l) finite &= std::isfinite (v);
        check (finite && peakOf (rnd.l) < 1.0f && vm.activeVoiceCount() == 1, "loop shorter than one step: stays in the loop, finite, still sounding");
    }
    {
        // Release zones of unknown velocity next to velocity-layered note zones answer every velocity.
        std::vector<Zone> zones (3);
        zones[0].rootNote = 60; zones[1].rootNote = 60; zones[2].rootNote = 60; zones[2].isRelease = true;
        KeyMap::assignRanges (zones, { 40, 100, -1 }, 24);
        check (zones[2].loVel == 1 && zones[2].hiVel == 127, "release zone without velocity covers 1..127",
               juce::String (zones[2].loVel) + ".." + juce::String (zones[2].hiVel));
        std::vector<Zone> z2 (3);
        z2[0].rootNote = 60; z2[1].rootNote = 60; z2[2].rootNote = 60; z2[2].isRelease = true;
        KeyMap::assignRanges (z2, { 40, 100, 64 }, 24);
        check (z2[2].loVel == 1 && z2[2].hiVel == 127 && z2[0].hiVel == 40 && z2[1].loVel == 41,
               "release layers are independent of note layers", juce::String (z2[2].loVel) + ".." + juce::String (z2[2].hiVel));
    }
    {
        // Release trigger with the sustain pedal down: fires when the pedal comes up, not never.
        auto inst = makeSineInstrument ({ 60, 60 }, 1.0, 48000.0, {}, {}, { false, true });
        VoiceManager vm; vm.prepare (48000);
        renderVoices (vm, inst.get(), { { 0, 2, 1, 0 }, { 10, 0, 60, 100 }, { 2400, 1, 60, 0 } }, 4800, 48000);
        const int duringPedal = vm.activeVoiceCount();
        renderVoices (vm, inst.get(), { { 0, 2, 0, 0 } }, 10, 48000);
        check (duringPedal == 1 && vm.activeVoiceCount() == 2, "release trigger deferred to pedal-up",
               juce::String (duringPedal) + " voice(s) with pedal, " + juce::String (vm.activeVoiceCount()) + " after");
    }
    {
        // Lowering the polyphony below the number of sounding voices: the limit is enforced at the next note.
        auto inst = makeSineInstrument ({ 48, 60, 72 }, 2.0);
        VoiceManager vm; vm.prepare (48000);
        std::vector<Ev> ev;
        for (int i = 0; i < 40; ++i) ev.push_back ({ i, 0, 40 + i, 100 });
        renderVoices (vm, inst.get(), ev, 100, 48000);
        auto st = vm.getSettings(); st.polyphony = 8; vm.setSettings (st);
        renderVoices (vm, inst.get(), { { 0, 0, 90, 100 } }, 2400, 48000);   // 50 ms: stolen voices finish fading
        check (vm.activeVoiceCount() <= 8, "polyphony lowered from 40 sounding voices to 8", juce::String (vm.activeVoiceCount()) + " voices");
    }
    {
        // Negative octaves in file names.
        auto p = parseSampleName ("Pad-A-1", OctaveConvention::c3is60);
        check (p && p->midiNote == 21 && p->instrument == "Pad", "Pad-A-1 -> 21 with C3 = 60", p ? juce::String (p->midiNote) + " '" + p->instrument + "'" : juce::String ("no parse"));
        p = parseSampleName ("Bass_C#-1_64", OctaveConvention::c3is60);
        check (p && p->midiNote == 13 && p->velocity == 64, "Bass_C#-1_64 -> 13, vel 64", p ? juce::String (p->midiNote) : juce::String ("no parse"));
        p = parseSampleName ("Keys_C3-64", OctaveConvention::c5is60);
        check (p && p->midiNote == 36 && p->velocity == 64, "Keys_C3-64 keeps the dash as a separator (velocity 64)", p ? juce::String (p->midiNote) : juce::String ("no parse"));
    }
    {
        // Corrupted / hand-edited index: no crash, bad entries skipped.
        auto f = testTempFolder().getChildFile ("swellkeys-bad-index.json");
        f.replaceWithText (R"({"formatVersion":)" + juce::String (LibraryIndex::formatVersion)
                           + R"(,"root":"/x","manualRoots":{"a.wav":61},"samples":[5,"text",{"path":""},{"path":"a.wav","size":1,"info":{"keys":7,"vels":[1],"loop":[3]},"analysis":[1]},{"path":"b.wav","info":4}]})");
        LibraryIndex idx;
        const bool ok = idx.load (f);
        const auto* a = idx.findSample ("a.wav");
        check (ok && a != nullptr && idx.findSample ("b.wav") != nullptr && ! a->info.hasLoop && a->manualRoot == 61, "malformed index entries are ignored safely");
        f.deleteFile();
    }
    {
        // WAV with a smpl chunk declaring 2 GB, truncated: no huge allocation, no read of uninitialised memory.
        auto dir = testTempFolder().getChildFile ("swellkeys-wav-tests");
        dir.createDirectory();
        const auto fmt = fmtChunkData();
        juce::int16 frames[8] {};
        {
            juce::MemoryOutputStream body;
            body.write ("WAVE", 4);
            putChunk (body, "fmt ", (juce::uint32) fmt.getSize(), fmt.getData(), fmt.getSize());
            putChunk (body, "data", sizeof (frames), frames, sizeof (frames));
            const auto smpl = smplChunkData (72);
            putChunk (body, "smpl", 0x7FFFFFF0u, smpl.getData(), 20);   // declared huge, only 20 bytes present
            juce::MemoryOutputStream file; file.write ("RIFF", 4); putLE32 (file, (juce::uint32) body.getDataSize()); file << body.getMemoryBlock();
            dir.getChildFile ("huge_smpl.wav").replaceWithData (file.getData(), file.getDataSize());
        }
        auto info = readSampleFileInfo (dir.getChildFile ("huge_smpl.wav"));
        check (info.ok && info.numFrames == 4 && info.unityNote == -1, "truncated smpl chunk with an absurd size is skipped",
               "ok " + juce::String ((int) info.ok) + ", frames " + juce::String (info.numFrames) + ", unity " + juce::String (info.unityNote));
        {
            // RF64: data size from ds64, chunks after data still read.
            juce::MemoryOutputStream body;
            body.write ("WAVE", 4);
            juce::MemoryOutputStream ds; ds.writeInt64 (0); ds.writeInt64 ((juce::int64) sizeof (frames)); ds.writeInt64 (4); ds.writeInt (0);
            putChunk (body, "ds64", (juce::uint32) ds.getDataSize(), ds.getData(), ds.getDataSize());
            putChunk (body, "fmt ", (juce::uint32) fmt.getSize(), fmt.getData(), fmt.getSize());
            putChunk (body, "data", 0xFFFFFFFFu, frames, sizeof (frames));
            const auto smpl = smplChunkData (72);
            putChunk (body, "smpl", (juce::uint32) smpl.getSize(), smpl.getData(), smpl.getSize());
            juce::MemoryOutputStream file; file.write ("RF64", 4); putLE32 (file, 0xFFFFFFFFu); file << body.getMemoryBlock();
            dir.getChildFile ("rf64.wav").replaceWithData (file.getData(), file.getDataSize());
        }
        info = readSampleFileInfo (dir.getChildFile ("rf64.wav"));
        check (info.ok && info.numFrames == 4 && info.unityNote == 72, "RF64: size from ds64, smpl after data is read",
               "frames " + juce::String (info.numFrames) + ", unity " + juce::String (info.unityNote));
        {
            // AIFF with a MARK chunk declaring 2 GB: refused without allocating.
            juce::MemoryOutputStream body;
            body.write ("AIFF", 4);
            juce::uint8 comm[18] { 0, 2, 0, 0, 0, 4, 0, 16, 0x40, 0x0E, 0xBB, 0x80, 0, 0, 0, 0, 0, 0 };   // 2 ch, 4 frames, 16 bit, 48 kHz
            body.write ("COMM", 4); body.writeIntBigEndian (18); body.write (comm, 18);
            body.write ("MARK", 4); body.writeIntBigEndian (0x7FFFFFF0); body.writeShortBigEndian (1);
            juce::MemoryOutputStream file; file.write ("FORM", 4); file.writeIntBigEndian ((int) body.getDataSize()); file << body.getMemoryBlock();
            dir.getChildFile ("huge_mark.aif").replaceWithData (file.getData(), file.getDataSize());
        }
        info = readSampleFileInfo (dir.getChildFile ("huge_mark.aif"));
        check (info.ok && info.numFrames == 4 && ! info.hasLoop, "AIFF MARK chunk with an absurd size is refused", "rate " + juce::String (info.sampleRate));
        dir.deleteRecursively();
    }
    {
        // Instruments queued for retirement are released when the client goes away.
        Instrument::Ptr inst (new Instrument());
        inst->incReferenceCount();   // the reference an audio slot would hand back
        {
            auto c = std::make_shared<LibraryService::Client>();
            check (c->retire (inst.get()), "retire queue accepts an instrument");
        }
        check (inst->getReferenceCount() == 1, "client destruction releases its queued instruments", "refs " + juce::String (inst->getReferenceCount()));
    }
    {
        // Master volume at its minimum before prepareToPlay, then raised: no NaN from the multiplicative smoother.
        SwellKeysProcessor p;
        p.apvts.getParameter (params::id::masterVolume)->setValueNotifyingHost (0.0f);
        p.setPlayConfigDetails (0, 2, 48000, 256);
        p.prepareToPlay (48000, 256);
        p.apvts.getParameter (params::id::masterVolume)->setValueNotifyingHost (0.8f);
        juce::AudioBuffer<float> b (2, 256); juce::MidiBuffer m;
        bool finite = true;
        for (int i = 0; i < 20; ++i) { p.processBlock (b, m); for (int c = 0; c < 2; ++c) for (int n = 0; n < 256; ++n) finite &= std::isfinite (b.getSample (c, n)); }
        check (finite, "master volume from -inf dB: output stays finite");
    }
}

//==============================================================================
static bool waitFor (std::function<bool()> cond, int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (! cond())
    {
        if (juce::Time::getMillisecondCounter() > end) return false;
        pumpMessages (10);
    }
    return true;
}

static bool loadInto (SwellKeysProcessor& p, const juce::String& id, double sr, int block)
{
    p.selectInstrument (id);
    const bool ok = waitFor ([&] { return ! p.isLoading() && (p.getLoadedInstrumentId() == id || p.getLoadError().isNotEmpty()); }, 60000);
    juce::AudioBuffer<float> b (2, block); juce::MidiBuffer m;
    p.processBlock (b, m);   // moves the instrument to the audio side
    juce::ignoreUnused (sr);
    return ok && p.getLoadedInstrumentId() == id;
}

static std::vector<float> renderProcessor (SwellKeysProcessor& p, std::vector<std::pair<int, juce::MidiMessage>> events, int total, int block, std::vector<float>* right = nullptr)
{
    std::vector<float> out ((size_t) total);
    if (right) right->assign ((size_t) total, 0.0f);
    juce::AudioBuffer<float> buf (2, block);
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = juce::jmin (block, total - pos);
        buf.setSize (2, n, false, false, true);
        juce::MidiBuffer midi;
        for (auto& [t, m] : events) if (t >= pos && t < pos + n) midi.addEvent (m, t - pos);
        p.processBlock (buf, midi);
        std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + n, out.begin() + pos);
        if (right) std::copy (buf.getReadPointer (1), buf.getReadPointer (1) + n, right->begin() + pos);
    }
    return out;
}

static void testLibrary (const juce::File& root, bool quick)
{
    section ("Library scan (" + root.getFullPathName() + ")");
    DisplayNames names; names.loadBuiltIn(); names.loadOverrides (root);
    auto t0 = juce::Time::getMillisecondCounterHiRes();
    auto model = LibraryScanner::scan (root, names);
    auto t1 = juce::Time::getMillisecondCounterHiRes();
    check (! model.instruments.empty(), "instruments detected without any hard-coded list",
           juce::String ((int) model.instruments.size()) + " instruments, " + juce::String ((int) model.categories.size()) + " categories, "
           + juce::String (model.totalSamples) + " samples, " + juce::File::descriptionOfSizeInBytes (model.totalBytes) + ", " + juce::String (t1 - t0, 0) + " ms");
    bool percussive = false;
    for (auto& c : model.categories) percussive |= c.folder == "Percusive" && c.display == "Percussive";
    if (root.getChildFile ("Percusive").isDirectory()) check (percussive, "folder 'Percusive' displayed as 'Percussive' (folder untouched)");
    int conflicts = 0, unmapped = 0;
    for (auto& i : model.instruments) for (auto& s : i.samples) { conflicts += s.nameChunkConflict; unmapped += s.rootNote < 0; }
    check (unmapped == 0, "every sample has a root note", juce::String (unmapped) + " unmapped");
    check (conflicts == 0, "file names agree with the embedded smpl root notes", juce::String (conflicts) + " conflicts");
    check (model.problems.isEmpty(), "no unreadable file", model.problems.joinIntoString ("; ").substring (0, 300));

    LibraryIndex idx; idx.setFrom (model);
    auto tmp = testTempFolder().getChildFile ("swellkeys-index-test.json");
    check (idx.save (tmp), "index saved");
    LibraryIndex back; check (back.load (tmp) && back.findSample (model.instruments[0].samples[0].relativePath) != nullptr, "index reloaded (format v" + juce::String (LibraryIndex::formatVersion) + ")");
    auto t2 = juce::Time::getMillisecondCounterHiRes();
    auto again = LibraryScanner::scan (root, names, &back);
    auto t3 = juce::Time::getMillisecondCounterHiRes();
    check (again.totalSamples == model.totalSamples, "rescan with the cache gives the same library", juce::String (t3 - t2, 0) + " ms vs " + juce::String (t1 - t0, 0) + " ms cold");
    tmp.deleteFile();

    section ("Rescan picks up a new instrument, missing files, relocated library");
    auto lib = testTempFolder().getChildFile ("swellkeys-test-library");
    lib.deleteRecursively();
    const auto& first = model.instruments.front();
    auto dest = lib.getChildFile ("Test Category").getChildFile ("Mini");
    dest.createDirectory();
    for (int i = 0; i < 3 && i < (int) first.samples.size(); ++i)
        root.getChildFile (first.samples[(size_t) i * 12].relativePath).copyFileTo (dest.getChildFile ("Mini_" + midiNoteName (first.samples[(size_t) i * 12].rootNote, OctaveConvention::c5is60) + "_91.wav"));
    auto small = LibraryScanner::scan (lib, names);
    check (small.instruments.size() == 1 && small.instruments[0].samples.size() == 3 && small.categories[0].display == "Test Category", "new folder detected on rescan");
    dest.getChildFile ("._Mini_C2_91.wav").replaceWithText ("AppleDouble");
    dest.getSiblingFile ("Extra").createDirectory();
    first.samples.front().relativePath.isNotEmpty();
    root.getChildFile (first.samples[30].relativePath).copyFileTo (dest.getSiblingFile ("Extra").getChildFile ("Extra_F#4_91.wav"));
    small = LibraryScanner::scan (lib, names);
    check (small.instruments.size() == 2 && small.totalSamples == 4, "second instrument added without recompiling; ._ files ignored");

    auto entry = small.instruments[0];
    for (auto& i : small.instruments) if (i.folderName == "Mini") entry = i;
    lib.getChildFile (entry.samples[1].relativePath).deleteFile();
    auto res = loadInstrument (entry, lib, {}, {}, nullptr);
    check (res.instrument != nullptr && res.instrument->missingFiles.size() == 1 && res.instrument->samples.size() == 2, "missing file: instrument still loads, file listed as missing");
    auto moved = testTempFolder().getChildFile ("swellkeys-test-library-moved");
    moved.deleteRecursively();
    lib.moveFileTo (moved);
    auto relocated = LibraryScanner::scan (moved, names);
    check (relocated.find (entry.id) != nullptr, "relocated library: same instrument ids (relative paths)");
    moved.deleteRecursively();

    section ("Every instrument: load, level, onset");
    LoadOptions opt;
    juce::String table;
    std::vector<float> rmsAfter;
    int loaded = 0;
    size_t maxMem = 0;
    double maxLoadMs = 0;
    const int step = quick ? 6 : 1;
    for (size_t i = 0; i < model.instruments.size(); i += (size_t) step)
    {
        const auto& e = model.instruments[i];
        auto l0 = juce::Time::getMillisecondCounterHiRes();
        auto r = loadInstrument (e, root, opt, {}, nullptr);
        auto l1 = juce::Time::getMillisecondCounterHiRes();
        if (r.instrument == nullptr) { check (false, "load " + e.id, r.error); continue; }
        ++loaded;
        maxMem = juce::jmax (maxMem, r.instrument->memoryBytes());
        maxLoadMs = juce::jmax (maxLoadMs, l1 - l0);
        float onsetMax = 0; std::vector<float> rms;
        for (auto& [path, a] : r.analyses)
        {
            onsetMax = juce::jmax (onsetMax, (float) a.onsetFrame / 48.0f);
            rms.push_back (a.attackRmsDb);
        }
        std::sort (rms.begin(), rms.end());
        rmsAfter.push_back (rms[rms.size() / 2] + r.instrument->levelGainDb);
        table << "    " << e.id.paddedRight (' ', 28) << " gain " << juce::String (r.instrument->levelGainDb, 1).paddedLeft (' ', 6) << " dB   load "
              << juce::String (l1 - l0, 0).paddedLeft (' ', 5) << " ms   " << juce::File::descriptionOfSizeInBytes ((juce::int64) r.instrument->memoryBytes())
              << "   max onset skipped " << juce::String (onsetMax, 1) << " ms\n";
    }
    std::cout << table;
    check (loaded == (int) ((model.instruments.size() + (size_t) step - 1) / (size_t) step), "all instruments load", juce::String (loaded) + " loaded, max " + juce::File::descriptionOfSizeInBytes ((juce::int64) maxMem) + ", slowest " + juce::String (maxLoadMs, 0) + " ms");
    if (! rmsAfter.empty())
    {
        auto mm = std::minmax_element (rmsAfter.begin(), rmsAfter.end());
        check (*mm.second - *mm.first < 12.0f, "loudness matching keeps instruments within 12 dB of each other", juce::String (*mm.first, 1) + " .. " + juce::String (*mm.second, 1) + " dB RMS");
    }
}

static void exerciseEditor (SwellKeysProcessor&, const juce::String& what);

static void testProcessor (const juce::File& root, bool quick)
{
    section ("Plugin processor with the real library (" + root.getFileName() + ")");
    SwellKeysProcessor p;
    p.setPlayConfigDetails (0, 2, 48000, 512);
    p.prepareToPlay (48000, 512);
    check (waitFor ([&] { return p.getLibrary().hasScanned(); }, 30000), "library scanned in the background");
    auto m = p.getLibrary().model();
    check (! m->instruments.empty() && waitFor ([&] { return p.getSelectedInstrumentId().isNotEmpty(); }, 2000), "first instrument selected by default", p.getSelectedInstrumentId());
    juce::String pianoId = m->instruments.front().id;
    for (auto& i : m->instruments) if (i.id.endsWith ("Cinematic")) pianoId = i.id;
    check (loadInto (p, pianoId, 48000, 512), "load " + pianoId, p.getLoadError());

    for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
        for (int block : { 32, 64, 128, 256, 512, 1024 })
        {
            if (quick && block != 64 && block != 512) continue;
            p.releaseResources();
            p.setPlayConfigDetails (0, 2, sr, block);
            p.prepareToPlay (sr, block);
            const int total = (int) (sr * 0.6);
            std::vector<std::pair<int, juce::MidiMessage>> ev;
            for (int k : { 48, 55, 60, 64, 67 }) ev.push_back ({ 7, juce::MidiMessage::noteOn (1, k, (juce::uint8) 110) });
            ev.push_back ({ (int) (sr * 0.3), juce::MidiMessage::allNotesOff (1) });
            auto out = renderProcessor (p, ev, total, block);
            const float pk = peakOf (out);
            bool finite = true; for (auto v : out) finite &= std::isfinite (v);
            check (finite && pk > 0.01f && pk < 1.0f, "chord at " + juce::String (sr / 1000.0, 1) + " kHz, " + juce::String (block) + "-sample blocks",
                   "peak " + juce::String (juce::Decibels::gainToDecibels (pk), 1) + " dBFS");
        }

    p.releaseResources(); p.setPlayConfigDetails (0, 2, 48000, 256); p.prepareToPlay (48000, 256);
    {
        // Latency of the attack: first audible output right after the note-on (leading silence skipped), measured as
        // a host plays it: minus the latency the plug-in reports (the output limiter's 1.5 ms look-ahead), which the
        // host compensates.
        auto out = renderProcessor (p, { { 1000, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 120) } }, 24000, 256);
        const float pk = peakOf (out);
        size_t first = 0; while (first < out.size() && std::abs (out[first]) < pk * 0.0316f) ++first;   // -30 dB of the peak
        const double ms = ((double) first - 1000.0 - p.getLatencySamples()) / 48.0;
        check (ms >= 0.0 && ms < 4.0, "attack starts within 4 ms of the note-on (leading silence skipped, reported latency compensated)",
               juce::String (ms, 2) + " ms to -30 dB of peak, + " + juce::String (p.getLatencySamples() / 48.0, 2) + " ms of reported latency");
        renderProcessor (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 4800, 256);
    }
    {
        // Ten-note fortissimo cluster: headroom.
        std::vector<std::pair<int, juce::MidiMessage>> ev;
        for (int k : { 36, 43, 48, 52, 55, 60, 64, 67, 72, 76 }) ev.push_back ({ 0, juce::MidiMessage::noteOn (1, k, (juce::uint8) 127) });
        auto out = renderProcessor (p, ev, 48000, 256);
        check (peakOf (out) < 1.0f, "10-note chord at velocity 127 stays below 0 dBFS", juce::String (juce::Decibels::gainToDecibels (peakOf (out)), 1) + " dBFS");
        renderProcessor (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 4800, 256);
    }
    {
        // Instrument switch while notes ring: old notes keep sounding, no click, the old instrument is released later.
        juce::String other = m->instruments.back().id;
        std::vector<float> outA = renderProcessor (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) } }, 9600, 256);
        auto before = p.getLoadedInstrument();
        p.selectInstrument (other);
        waitFor ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == other; }, 60000);
        auto outB = renderProcessor (p, { { 0, juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100) } }, 9600, 256);
        check (peakOf (outB, 0, 200) > 0.0005f && maxStep (outB, 0, 400) < 0.2f, "switching instrument keeps ringing notes, no click");
        renderProcessor (p, { { 0, juce::MidiMessage::noteOff (1, 60) }, { 0, juce::MidiMessage::noteOff (1, 64) } }, 48000 * 2, 256);
        waitFor ([&] { return before->getReferenceCount() <= 2; }, 3000);
        check (before->getReferenceCount() <= 2, "previous instrument released by the audio side once silent", "refs " + juce::String (before->getReferenceCount()));
        before = nullptr;
    }
    {
        // Rapid preset changes while playing.
        bool finite = true;
        for (int i = 0; i < (quick ? 6 : 20); ++i)
        {
            p.selectInstrument (m->instruments[(size_t) (i * 7) % m->instruments.size()].id);
            auto out = renderProcessor (p, { { 0, juce::MidiMessage::noteOn (1, 48 + i % 24, (juce::uint8) 90) } }, 2048, 256);
            for (auto v : out) finite &= std::isfinite (v);
            pumpMessages (5);
        }
        waitFor ([&] { return ! p.isLoading(); }, 60000);
        renderProcessor (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 48000, 256);
        check (finite, "rapid instrument changes while playing: no crash, finite audio");
    }
    {
        // Sustain pedal and pitch bend through MIDI.
        loadInto (p, pianoId, 48000, 256);
        auto out = renderProcessor (p, { { 0, juce::MidiMessage::controllerEvent (1, 64, 127) }, { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) },
                                         { 2400, juce::MidiMessage::noteOff (1, 60) } }, 48000, 256);
        check (p.isSustainDown() && p.getActiveVoices() >= 1, "CC64 sustains after note-off");
        renderProcessor (p, { { 0, juce::MidiMessage::controllerEvent (1, 64, 0) } }, 48000 * 2, 256);
        check (p.getActiveVoices() == 0, "CC64 release ends the note");
        renderProcessor (p, { { 0, juce::MidiMessage::pitchWheel (1, 16383) } }, 512, 256);
        check (std::abs (p.getPitchBendSemis() - 2.0f) < 0.01f, "pitch wheel up = +2 semitones (default range)");
        renderProcessor (p, { { 0, juce::MidiMessage::pitchWheel (1, 8192) } }, 512, 256);
    }
    {
        // Parameter automation in the middle of notes.
        bool finite = true;
        auto* rel = p.apvts.getParameter (params::id::release);
        auto* vol = p.apvts.getParameter (params::id::masterVolume);
        for (int i = 0; i < 40; ++i)
        {
            rel->setValueNotifyingHost ((float) (i % 10) / 10.0f);
            vol->setValueNotifyingHost ((float) (i % 7) / 7.0f);
            auto out = renderProcessor (p, { { 3, juce::MidiMessage::noteOn (1, 50 + i % 20, (juce::uint8) 100) }, { 100, juce::MidiMessage::noteOff (1, 50 + (i + 5) % 20) } }, 512, 128);
            for (auto v : out) finite &= std::isfinite (v);
        }
        vol->setValueNotifyingHost (vol->getDefaultValue()); rel->setValueNotifyingHost (rel->getDefaultValue());
        check (finite, "fast automation of release and volume during playback");
    }

    section ("State save / restore");
    {
        p.apvts.getParameter (params::id::attack)->setValueNotifyingHost (0.3f);
        p.apvts.getParameter (params::id::transpose)->setValueNotifyingHost (0.75f);
        p.apvts.getParameter (params::id::polyphony)->setValueNotifyingHost (0.0f);
        juce::MemoryBlock state;
        p.getStateInformation (state);
        SwellKeysProcessor q;
        q.setStateInformation (state.getData(), (int) state.getSize());
        check (q.getSelectedInstrumentId() == p.getSelectedInstrumentId(), "instrument restored", q.getSelectedInstrumentId());
        bool same = true;
        for (auto* prm : p.getParameters())
            if (auto* wp = dynamic_cast<juce::AudioProcessorParameterWithID*> (prm))
                same &= std::abs (wp->getValue() - q.apvts.getParameter (wp->paramID)->getValue()) < 1e-6f;
        check (same, "every parameter restored");
        check (state.getSize() < 8192, "state does not embed audio", juce::String ((int) state.getSize()) + " bytes");
        check (waitFor ([&] { return ! q.isLoading() && q.getLoadedInstrumentId() == p.getSelectedInstrumentId(); }, 60000), "restored instrument loads");
        juce::MemoryBlock missing;
        {
            auto st = p.apvts.copyState(); st.setProperty ("instrumentId", "Nowhere/Gone", nullptr);
            auto xml = st.createXml(); juce::AudioProcessor::copyXmlToBinary (*xml, missing);
        }
        SwellKeysProcessor r2;
        r2.setStateInformation (missing.getData(), (int) missing.getSize());
        waitFor ([&] { return ! r2.isLoading(); }, 10000);
        r2.prepareToPlay (48000, 256);
        auto out = renderProcessor (r2, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) } }, 4800, 256);
        check (r2.getSelectedInstrumentId() == "Nowhere/Gone" && r2.getLoadError().isNotEmpty() && peakOf (out) == 0.0f,
               "unknown instrument in a project: id kept, error shown, silence, no crash", r2.getLoadError());
    }
    {
        // Switching from a playing instrument to a missing one: new notes are silent (not the old instrument).
        loadInto (p, pianoId, 48000, 256);
        renderProcessor (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 4800, 256);
        // The instrument's silence is checked: the effects (on by default) are switched off and left to sleep, so the
        // reverb / delay tail of the earlier notes is not mistaken for the previous instrument playing.
        p.apvts.getParameter (params::id::revOn)->setValueNotifyingHost (0.0f);
        p.apvts.getParameter (params::id::dlyOn)->setValueNotifyingHost (0.0f);
        for (int i = 0; i < 100 && (p.isReverbRunning() || p.isDelayRunning()); ++i) renderProcessor (p, {}, 48000, 256);
        p.selectInstrument ("Nowhere/Gone");
        waitFor ([&] { return ! p.isLoading(); }, 10000);
        auto out = renderProcessor (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) } }, 4800, 256);
        check (p.getLoadError().isNotEmpty() && peakOf (out) == 0.0f, "missing instrument after a loaded one: silence, not the previous sound");
        renderProcessor (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 4800, 256);
        loadInto (p, pianoId, 48000, 256);
    }
    {
        // Offline bounce of a just-opened project: the restored instrument plays, not the default one.
        const auto target = m->instruments.back().id;
        juce::MemoryBlock st;
        {
            auto vt = p.apvts.copyState(); vt.setProperty ("instrumentId", target, nullptr);
            auto xml = vt.createXml(); juce::AudioProcessor::copyXmlToBinary (*xml, st);
        }
        SwellKeysProcessor q2;                                  // library already scanned: a default would be picked
        q2.setStateInformation (st.getData(), (int) st.getSize());   // host restores before any message is processed
        q2.setNonRealtime (true);
        q2.setPlayConfigDetails (0, 2, 48000, 512);
        q2.prepareToPlay (48000, 512);
        juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer mb;
        mb.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        q2.processBlock (b, mb);
        pumpMessages (300);   // a late default selection must not override the restored instrument
        check (q2.getLoadedInstrumentId() == target && q2.getSelectedInstrumentId() == target && b.getMagnitude (0, 0, 512) > 0.0f,
               "offline render right after restore plays the restored instrument", q2.getLoadedInstrumentId());
    }

    section ("Presets with the real library");
    {
        auto& pm = p.getPresets();
        check (pm.count() >= (int) m->instruments.size(), "one preset per instrument at least", juce::String (pm.count()) + " presets, "
               + juce::String ((int) m->instruments.size()) + " instruments, " + juce::String (pm.categories().size()) + " categories");
        int ok = 0;
        const int step = quick ? 6 : 1;
        for (size_t i = 0; i < m->instruments.size(); i += (size_t) step)
            ok += p.loadPreset ("inst:" + m->instruments[i].id) && p.getSelectedInstrumentId() == m->instruments[i].id && ! p.isPresetModified();
        check (ok == (int) ((m->instruments.size() + (size_t) step - 1) / (size_t) step), "every instrument preset loads (instrument selected, not modified)");
        check (loadInto (p, pianoId, 48000, 256) && p.loadPreset ("inst:" + pianoId) && p.getCurrentPresetName() == m->find (pianoId)->displayName,
               "instrument preset name = instrument display name", p.getCurrentPresetName());
        renderProcessor (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 4800, 256);
        exerciseEditor (p, "real library");
    }
}

//==============================================================================
// Phase 3 integration: presets in the processor, state v2, streaming offline, editor. Synthetic library (temp folder).
static bool writeSineWav (const juce::File& f, int midiNote, double seconds)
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
        const auto v = 0.4f * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / 48000.0) * (float) std::exp (-0.4 * i / 48000.0);
        b.setSample (0, i, v); b.setSample (1, i, v * 0.9f);
    }
    return writer->writeFromAudioSampleBuffer (b, 0, n);
}

static float realValue (SwellKeysProcessor& p, const char* id) { return p.apvts.getRawParameterValue (id)->load(); }
static void setReal (SwellKeysProcessor& p, const char* id, float v)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

static juce::MemoryBlock stateWith (const juce::ValueTree& tree)
{
    juce::MemoryBlock mb;
    if (auto xml = tree.createXml()) juce::AudioProcessor::copyXmlToBinary (*xml, mb);
    return mb;
}

static int countView (PresetManager& pm, PresetManager::View v)
{
    PresetManager::Filter f; f.view = v;
    return (int) pm.query (f).size();
}

static void exerciseEditor (SwellKeysProcessor& p, const juce::String& what)
{
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto* se = dynamic_cast<SwellKeysEditor*> (ed.get());
    check (se != nullptr, "editor created (" + what + ")");
    if (se == nullptr) return;
    se->setSize (SwellKeysEditor::designWidth, SwellKeysEditor::designHeight);
    pumpMessages (100);
    auto& pm = p.getPresets();
    auto& b = se->getBrowser();
    bool counts = true;
    for (auto v : { PresetManager::View::library, PresetManager::View::favourites, PresetManager::View::recent, PresetManager::View::user })
    {
        b.setView (v);
        counts &= b.getResultCount() == countView (pm, v);
    }
    b.setView (PresetManager::View::library);
    const auto shown = b.getVisibleKeys();
    counts &= shown.size() == b.getResultCount();
    check (counts, "browser counts match the queries in every view (" + what + ")", juce::String (b.getResultCount()) + " presets in Library");
    if (shown.size() > 1)
        check (b.relativeKey (shown[0], 1) == shown[1] && b.relativeKey (shown[0], -1) == shown[shown.size() - 1],
               "previous / next follow the order shown, wrapping (" + what + ")");
    // Search, category, tags: whatever they show matches the preset manager's query.
    bool filters = true;
    const auto cats = pm.categories();
    for (auto& text : { juce::String ("a"), juce::String ("zzzz-no-match"), juce::String() })
    {
        b.setSearchText (text);
        for (auto& c : juce::StringArray { juce::String(), cats.isEmpty() ? juce::String() : cats[0] })
        {
            b.setCategory (c);
            PresetManager::Filter f = b.getFilter();
            filters &= b.getResultCount() == (int) pm.query (f).size() && f.category == c && f.text == text;
        }
    }
    const auto tags = pm.allTags();
    b.setTagFilter (tags.isEmpty() ? juce::StringArray { "no-such-tag" } : juce::StringArray { tags[0] });
    filters &= b.getResultCount() == (int) pm.query (b.getFilter()).size();
    b.setTagFilter ({});
    b.setCategory ({});
    b.setSearchText ({});
    check (filters, "search, category and tag filters show the query results (" + what + ")");
    se->showLibraryPage (true);
    pumpMessages (250);
    check (se->isLibraryPageShown(), "Library & Settings page opens (" + what + ")");
    se->showLibraryPage (false);
    p.editorBeingDeleted (ed.get());
    ed.reset();
    check (true, "editor destroyed without crash (" + what + ")");
}

//==============================================================================
// Regressions from the phase 3 review: presets and state in the processor (synthetic library, 'p' has a preset).
static void testPresetRegressions (SwellKeysProcessor& p, const juce::String& idB, const juce::String& idC)
{
    auto& pm = p.getPresets();
    auto m = p.getLibrary().model();

    section ("Regressions: a copied preset file (shared id) never takes the place of the current preset");
    {
        PresetData d;
        d.name = "Warm";
        d.instrumentId = idB;
        d.parameters = { { params::id::attack, 0.7f } };
        const auto warmKey = pm.saveNew (d);
        const auto warmFile = pm.find (warmKey)->file;
        juce::Thread::sleep (20);
        const auto copyFile = warmFile.getSiblingFile ("Warm copy.skpreset");
        copyFile.replaceWithText (warmFile.loadFileAsString());   // a copy made in the Finder: same id, newer file
        pm.rescanUserPresets();
        const auto copyKey = pm.keyForFile (copyFile);
        check (copyKey.isNotEmpty() && copyKey != warmKey && pm.keyForFile (warmFile) == warmKey, "the copy has its own (suffixed) key", copyKey);

        p.loadPreset (warmKey);
        SwellKeysProcessor other;   // a second instance of the plug-in with the same preset loaded
        other.loadPreset (warmKey, false);
        ui::BrowserPanel browser (pm);
        juce::String renamedTo;
        browser.onRenamed = [&] (const juce::String& o, const juce::String& n, const juce::String& name)   // as the editor does
        {
            renamedTo = n;
            p.presetRenamed (o, n, name);
        };
        check (browser.renamePreset (warmKey, "Warm Pad"), "rename from the browser", pm.lastError());
        const auto padFile = warmFile.getSiblingFile ("Warm Pad.skpreset");
        const auto padKey = pm.keyForFile (padFile);
        check (padFile.existsAsFile() && padKey.isNotEmpty() && renamedTo == padKey && pm.find (warmKey) != nullptr && pm.find (warmKey)->file == copyFile,
               "the renamed original gets a new id, its copy takes the old key; the browser reports the renamed file's key", renamedTo);
        check (p.getCurrentPresetKey() == padKey && p.getCurrentPresetName() == "Warm Pad",
               "the current preset follows the renamed file, not its old key", p.getCurrentPresetKey());
        pumpMessages (50);   // the preset manager's change message
        check (other.getCurrentPresetKey() == padKey && other.getCurrentPresetName() == "Warm Pad", "another instance holding it follows the file too",
               other.getCurrentPresetKey());
        const auto copyText = copyFile.loadFileAsString();
        setReal (p, params::id::attack, 2.5f);
        const auto saved = p.saveUserPreset (p.getCurrentPresetName(), {}, false);
        PresetData back;
        juce::String err;
        check (saved == padKey && pm.load (padKey, back, err) && std::abs (back.parameters[params::id::attack] - 2.5f) < 1e-3f
               && copyFile.existsAsFile() && copyFile.loadFileAsString() == copyText,
               "Save overwrites the renamed preset; the copy is untouched", saved);

        // Deleting the original while it is loaded: its copy inherits the key.
        PresetData deep;
        deep.name = "Deep";
        deep.instrumentId = idB;
        const auto deepKey = pm.saveNew (deep);
        const auto deepFile = pm.find (deepKey)->file;
        juce::Thread::sleep (20);
        const auto deepCopy = deepFile.getSiblingFile ("Deep copy.skpreset");
        deepCopy.replaceWithText (deepFile.loadFileAsString());
        pm.rescanUserPresets();
        p.loadPreset (deepKey);
        other.loadPreset (deepKey, false);
        check (pm.remove (deepKey) && pm.find (deepKey) != nullptr && pm.find (deepKey)->file == deepCopy, "deleting the original hands its key to the copy");
        pumpMessages (50);
        check (p.getCurrentPresetKey().isEmpty() && other.getCurrentPresetKey().isEmpty(), "no instance points at the deleted preset any more",
               p.getCurrentPresetKey());
        const auto deepCopyText = deepCopy.loadFileAsString();
        const auto savedAfterDelete = p.saveUserPreset (p.getCurrentPresetName(), {}, false);
        check (savedAfterDelete.isNotEmpty() && savedAfterDelete != deepKey && deepCopy.loadFileAsString() == deepCopyText,
               "Save then writes a new preset; the copy is untouched", savedAfterDelete);

        // A project saved with the original, which was then rewritten elsewhere (new id, same file): the file wins.
        PresetData song;
        song.name = "Song";
        song.instrumentId = idB;
        const auto songKey = pm.saveNew (song);
        const auto songFile = pm.find (songKey)->file;
        juce::Thread::sleep (20);
        const auto songCopy = songFile.getSiblingFile ("Song copy.skpreset");
        songCopy.replaceWithText (songFile.loadFileAsString());
        pm.rescanUserPresets();
        p.loadPreset (songKey);
        juce::MemoryBlock project;
        p.getStateInformation (project);
        PresetData rewrite;
        pm.load (songKey, rewrite, err);
        const auto newSongKey = pm.overwrite (songKey, rewrite);   // e.g. Save in another host
        check (newSongKey.isNotEmpty() && newSongKey != songKey && pm.find (songKey)->file == songCopy, "rewriting the original moves its key to the copy");
        SwellKeysProcessor reopened;
        reopened.setStateInformation (project.getData(), (int) project.getSize());
        reopened.refreshCurrentPreset();
        check (reopened.getCurrentPresetKey() == newSongKey, "a reopened project follows the preset's file", reopened.getCurrentPresetKey());
    }

    section ("Regressions: a preset renamed elsewhere keeps its new name on Save");
    {
        PresetData d;
        d.name = "Plain";
        d.instrumentId = idB;
        const auto plainKey = pm.saveNew (d);
        p.loadPreset (plainKey);
        juce::MemoryBlock project;
        p.getStateInformation (project);   // saved with the name "Plain"
        check (pm.rename (plainKey, "Plain Renamed") && pm.find (plainKey) != nullptr, "renamed by another instance (same key: the file has its own id)");
        pumpMessages (50);
        check (p.getCurrentPresetName() == "Plain Renamed", "the new name is shown", p.getCurrentPresetName());
        check (p.saveUserPreset (p.getCurrentPresetName(), {}, false) == plainKey && pm.find (plainKey)->name == "Plain Renamed"
               && pm.find (plainKey)->file.getFileName() == "Plain Renamed.skpreset", "Save keeps the new name and file", pm.find (plainKey)->file.getFileName());
        SwellKeysProcessor reopened;
        reopened.setStateInformation (project.getData(), (int) project.getSize());
        pumpMessages (100);
        check (reopened.getCurrentPresetKey() == plainKey && reopened.getCurrentPresetName() == "Plain Renamed",
               "a project saved before the rename shows the new name", reopened.getCurrentPresetName());
        check (reopened.saveUserPreset (reopened.getCurrentPresetName(), {}, false) == plainKey
               && pm.find (plainKey)->file.getFileName() == "Plain Renamed.skpreset", "and its Save does not rename the file back");
    }

    section ("Regressions: a restored state without instrument");
    {
        setReal (p, params::id::masterVolume, -12.0f);
        setReal (p, params::id::attack, 1.0f);
        auto tree = p.apvts.copyState();
        tree.setProperty ("stateFormatVersion", SwellKeysProcessor::kStateFormatVersion, nullptr);
        tree.setProperty ("instrumentId", "", nullptr);
        tree.setProperty ("presetKey", "", nullptr);
        tree.setProperty ("presetName", "", nullptr);
        tree.setProperty ("presetSnapshot", "{}", nullptr);
        const auto mb = stateWith (tree);
        {
            SwellKeysProcessor fresh;   // the library is scanned: the constructor schedules the first-run default
            fresh.setStateInformation (mb.getData(), (int) mb.getSize());
            pumpMessages (300);
            check (std::abs (realValue (fresh, params::id::attack) - 1.0f) < 1e-3f && std::abs (realValue (fresh, params::id::masterVolume) + 12.0f) < 1e-3f
                   && fresh.getCurrentPresetKey().isEmpty() && fresh.getSelectedInstrumentId().isEmpty(),
                   "its parameters are kept: no first-run default preset over a restored project",
                   fresh.getCurrentPresetKey() + ", attack " + juce::String (realValue (fresh, params::id::attack)));
        }
        p.setPlayConfigDetails (0, 2, 48000, 256);
        p.prepareToPlay (48000, 256);
        check (p.loadPreset (pm.find ("inst:" + idB) != nullptr ? "inst:" + idB : juce::String()) && loadInto (p, idB, 48000, 256), "an instrument is playing");
        p.setStateInformation (mb.getData(), (int) mb.getSize());
        auto out = renderProcessor (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) } }, 9600, 256);
        juce::MemoryBlock again;
        p.getStateInformation (again);
        auto xml = juce::AudioProcessor::getXmlFromBinary (again.getData(), (int) again.getSize());
        check (p.getSelectedInstrumentId().isEmpty() && p.getLoadedInstrumentId().isEmpty() && peakOf (out) == 0.0f
               && xml != nullptr && xml->getStringAttribute ("instrumentId").isEmpty(),
               "restored into a running instance: the previous instrument stops, the state saves no instrument",
               p.getSelectedInstrumentId() + " / peak " + juce::String (peakOf (out), 3));
        renderProcessor (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 2400, 256);
    }

    section ("Regressions: a migrated state saved again before the first scan");
    {
        auto tree = p.apvts.copyState();
        tree.setProperty ("stateFormatVersion", 2, nullptr);
        tree.setProperty ("instrumentId", idC, nullptr);
        tree.setProperty ("presetKey", "inst:" + idC, nullptr);
        tree.setProperty ("presetName", idC, nullptr);   // the raw id: what a v1 state restored before the scan saved
        tree.setProperty ("presetSnapshot", "{}", nullptr);
        const auto mb = stateWith (tree);
        SwellKeysProcessor q;
        q.setStateInformation (mb.getData(), (int) mb.getSize());
        check (m->find (idC) != nullptr && m->find (idC)->displayName != idC && q.getCurrentPresetName() == m->find (idC)->displayName,
               "the instrument's display name replaces the raw id", q.getCurrentPresetName());
    }
}

// Next / Previous in the Recent view must walk the list, not reorder it at each step.
static void testRecentStepping (SwellKeysProcessor& p)
{
    section ("Regressions: Next in the Recent view walks the whole list");
    auto& pm = p.getPresets();
    juce::StringArray keys;
    for (auto& info : pm.all())
        if (info.instrumentAvailable && keys.size() < 4) keys.add (info.key);
    for (int i = keys.size(); --i >= 0;) p.loadPreset (keys[i]);   // the recents start with keys[0], keys[1]...
    const auto recentsBefore = pm.recents();
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto* se = dynamic_cast<SwellKeysEditor*> (ed.get());
    check (se != nullptr && keys.size() == 4 && recentsBefore.size() >= 4 && recentsBefore[0] == keys[0], "four presets loaded, most recent first");
    if (se == nullptr || keys.size() < 4) return;
    se->getBrowser().setView (PresetManager::View::recent);
    juce::StringArray visited;
    for (int i = 0; i < 3; ++i) { se->stepPreset (1); visited.add (p.getCurrentPresetKey()); }
    check (visited == juce::StringArray { keys[1], keys[2], keys[3] } && pm.recents() == recentsBefore,
           "Next goes down the Recent list without reordering it", visited.joinIntoString (", "));
    se->stepPreset (-1);
    check (p.getCurrentPresetKey() == keys[2] && pm.recents() == recentsBefore, "Previous goes back up");
    check (se->getBrowser().isLibraryScanning != nullptr && ! se->getBrowser().isLibraryScanning(),
           "the editor tells its browser about the library scan (finished here)");
    se->getBrowser().setView (PresetManager::View::library);
    se->stepPreset (1);
    check (pm.recents()[0] == p.getCurrentPresetKey(), "outside the Recent view, a preset reached by Next is added to the recents");
    p.editorBeingDeleted (ed.get());
}

// A dialog of one editor must not freeze the other Swell Keys editors of the process (JUCE's modal stack is global).
static void testDialogsAcrossEditors()
{
    section ("Regressions: a dialog blocks its own editor only");
    SwellKeysProcessor pa, pb;
    std::unique_ptr<juce::AudioProcessorEditor> ea (pa.createEditor()), eb (pb.createEditor());
    auto* sa = dynamic_cast<SwellKeysEditor*> (ea.get());
    auto* sb = dynamic_cast<SwellKeysEditor*> (eb.get());
    check (sa != nullptr && sb != nullptr, "two editors open");
    if (sa == nullptr || sb == nullptr) return;
    bool confirmed = false;
    ui::dialogs::confirm (*sa, "Delete Preset", "Move it to the Trash?", "Delete", [&] { confirmed = true; });
    check (juce::Component::getNumCurrentlyModalComponents() == 1 && sa->getBrowser().isCurrentlyBlockedByAnotherModalComponent()
           && ! sb->getBrowser().isCurrentlyBlockedByAnotherModalComponent() && ! sb->isCurrentlyBlockedByAnotherModalComponent(),
           "a dialog in editor A blocks A, not editor B (its clicks and key presses stay its own)");
    juce::AlertWindow* dialogA = nullptr;
    for (auto* c : sa->getChildren()) if (auto* a = dynamic_cast<juce::AlertWindow*> (c)) dialogA = a;
    ui::dialogs::inform (*sb, "Information", "Something");
    bool dialogAUsable = dialogA != nullptr;
    if (dialogA != nullptr)
        for (auto* c : dialogA->getChildren())
            if (auto* b = dynamic_cast<juce::Button*> (c)) dialogAUsable &= ! b->isCurrentlyBlockedByAnotherModalComponent();
    check (juce::Component::getNumCurrentlyModalComponents() == 2 && sa->getBrowser().isCurrentlyBlockedByAnotherModalComponent()
           && sb->getBrowser().isCurrentlyBlockedByAnotherModalComponent() && dialogAUsable,
           "a dialog in each editor: each editor is blocked by its own, A's dialog stays usable under B's");
    ui::dialogs::closeAll (*sb);
    ui::dialogs::closeAll (*sa);
    pumpMessages (50);
    check (juce::Component::getNumCurrentlyModalComponents() == 0 && ! confirmed && ! sb->getBrowser().isCurrentlyBlockedByAnotherModalComponent(),
           "closed without running the action");
    pa.editorBeingDeleted (ea.get());
    pb.editorBeingDeleted (eb.get());
}

// The browser must not tell the user to relocate a library that is only being scanned.
static void testBrowserScanningMessage()
{
    section ("Regressions: the empty browser while the library is scanned");
    auto folder = testTempFolder().getChildFile ("swellkeys-empty-browser");
    folder.deleteRecursively();
    PresetManager pm;
    pm.userData().setFile (folder.getChildFile ("UserData.json"));
    pm.setUserPresetFolderOverride (folder.getChildFile ("User Presets"));
    pm.setLibraryModel (std::make_shared<LibraryModel>());   // what LibraryService serves before its first scan
    ui::BrowserPanel b (pm);
    bool scanning = true;
    b.isLibraryScanning = [&] { return scanning; };
    b.refresh();
    check (b.getResultCount() == 0 && b.emptyMessage().startsWith ("Scanning the library"), "while scanning: \"Scanning the library...\"", b.emptyMessage());
    scanning = false;
    check (b.emptyMessage().startsWith ("No instrument found") && b.emptyMessage().contains ("relocate or import"),
           "after a scan that found nothing: the relocate / import advice", b.emptyMessage());
    folder.deleteRecursively();
}

// getTailLengthSeconds: release-trigger samples play to their end after note-off, whatever the Release setting.
static void testReleaseTriggerTail()
{
    section ("Regressions: the tail length covers release-trigger samples");
    auto base = testTempFolder().getChildFile ("swellkeys-tail");
    base.deleteRecursively();
    auto lib = base.getChildFile ("Library");
    const bool written = writeSineWav (lib.getChildFile ("Keys/Damper/Damper C5.wav"), 60, 1.0)
                         && writeSineWav (lib.getChildFile ("Keys/Damper/Damper C5 rel.wav"), 60, 2.0)
                         && writeSineWav (lib.getChildFile ("Keys/Plain/Plain C5.wav"), 60, 1.0);
    check (written, "library written (one instrument with a 2 s release sample, one without)");
    const auto savedSupport = paths::supportFolder();
    paths::setSupportFolderOverride (base.getChildFile ("Support"));
    paths::setLibraryRootOverride (lib);
    {
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 256);
        p.prepareToPlay (48000, 256);
        waitFor ([&] { return p.getLibrary().hasScanned() && ! p.getLibrary().isScanning(); }, 30000);
        // The instrument's own tail: the effects (on by default) are switched off here (their tail: FxTests).
        setReal (p, params::id::revOn, 0.0f);
        setReal (p, params::id::dlyOn, 0.0f);
        const double release = realValue (p, params::id::release);
        const double lookAhead = swellkeys::fx::OutputLimiter::kMaxLatencyMs * 0.001;   // the output limiter delays the tail too
        check (loadInto (p, "Keys/Plain", 48000, 256) && std::abs (p.getTailLengthSeconds() - (release + 0.05 + lookAhead)) < 1e-6,
               "no release samples: Release + 50 ms + the limiter's 1.5 ms look-ahead", juce::String (p.getTailLengthSeconds(), 4));
        const bool loaded = loadInto (p, "Keys/Damper", 48000, 256);
        const auto inst = p.getLoadedInstrument();
        const double longest = inst != nullptr ? inst->longestReleaseTriggerSeconds() : 0.0;
        // What a bounce has to keep after the last note-off: measured.
        auto out = renderProcessor (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110) }, { 4800, juce::MidiMessage::noteOff (1, 60) } },
                                    48000 * 4, 256);
        size_t last = 0;
        for (size_t i = 0; i < out.size(); ++i) if (std::abs (out[i]) > 1.0e-5f) last = i;
        const double soundAfterOff = (double) ((int) last - 4800) / 48000.0;
        check (loaded && longest >= 1.95 && soundAfterOff > 1.5 && p.getTailLengthSeconds() >= soundAfterOff && p.getTailLengthSeconds() >= longest,
               "release-trigger instrument: the tail covers the release sample",
               "tail " + juce::String (p.getTailLengthSeconds(), 2) + " s, sound " + juce::String (soundAfterOff, 2) + " s after note-off, longest "
                   + juce::String (longest, 2) + " s (Release " + juce::String (release, 2) + " s)");
    }
    paths::setSupportFolderOverride (savedSupport);
    paths::setLibraryRootOverride ({});
    base.deleteRecursively();
}

static void testPresetsInProcessor()
{
    section ("Presets in the processor (synthetic library)");
    auto base = testTempFolder().getChildFile ("swellkeys-presets-processor");
    base.deleteRecursively();
    auto lib = base.getChildFile ("Library");
    const juce::String idA = "Alpha/Sine A", idB = "Alpha/Sine B", idC = "Beta/Sine C";
    bool written = true;
    for (auto& id : { idA, idB, idC })
    {
        const auto name = id.fromFirstOccurrenceOf ("/", false, false);
        int k = 0;
        for (auto note : { "C4", "C5", "C6" })
            written &= writeSineWav (lib.getChildFile (id).getChildFile (name + " " + note + ".wav"), 48 + 12 * k++, 2.0);
    }
    lib.getChildFile (idA).getChildFile ("Soft.skpreset").replaceWithText (
        R"({ "format": "swellkeys.preset", "formatVersion": 1, "name": "Soft Sine", "tags": ["soft"], "instrument": { "id": "Alpha/Sine A" }, "parameters": { "release": 1.2 } })");
    check (written, "synthetic library written (3 instruments, 2 categories, 1 library preset)");

    const auto savedSupport = paths::supportFolder();
    paths::setSupportFolderOverride (base.getChildFile ("Support"));   // fresh Settings.json and UserData.json
    paths::setLibraryRootOverride (lib);
    juce::SharedResourcePointer<PresetManager> shared;
    shared->userData().reload();

    {
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 256);
        p.prepareToPlay (48000, 256);
        check (waitFor ([&] { return p.getLibrary().hasScanned() && p.getCurrentPresetKey().isNotEmpty(); }, 30000), "library scanned, a preset loaded at first launch");
        auto& pm = p.getPresets();
        auto m = p.getLibrary().model();
        juce::String firstKey;
        for (auto& info : pm.all()) if (info.source != PresetSource::user) { firstKey = info.key; break; }
        check (pm.count() == (int) m->instruments.size() + (int) m->presetFiles.size() && pm.count() == 4, "preset count from the library (3 instruments + 1 preset file)", juce::String (pm.count()));
        check (p.getCurrentPresetKey() == firstKey && p.getCurrentPresetName() == pm.find (firstKey)->name && ! p.isPresetModified(),
               "first launch: first preset of the library view in browse order", p.getCurrentPresetKey());
        check (pm.recents().isEmpty(), "the automatic first preset is not added to the recents");
        check (loadInto (p, p.getSelectedInstrumentId(), 48000, 256), "its instrument loads", p.getLoadError());

        // loadPreset: stored values + defaults for the parameters the preset does not store.
        PresetData d;
        d.name = "Bright Sine";
        d.instrumentId = idB;
        d.parameters = { { params::id::attack, 1.5f }, { params::id::transpose, 5.0f }, { params::id::envCurve, 1.0f } };
        const auto brightKey = pm.saveNew (d);
        setReal (p, params::id::release, 3.0f);
        setReal (p, params::id::velocitySens, 40.0f);
        check (brightKey.isNotEmpty() && p.loadPreset (brightKey), "loadPreset (user preset)", p.getPresetError());
        check (std::abs (realValue (p, params::id::attack) - 1.5f) < 1e-3f && realValue (p, params::id::transpose) == 5.0f
               && realValue (p, params::id::envCurve) == 1.0f, "preset values applied (attack 1.5 s, transpose +5, exponential curve)");
        check (std::abs (realValue (p, params::id::release) - 0.45f) < 1e-3f && std::abs (realValue (p, params::id::velocitySens) - 85.0f) < 1e-3f,
               "parameters absent from the preset go back to their defaults", juce::String (realValue (p, params::id::release)));
        check (p.getSelectedInstrumentId() == idB && p.getCurrentPresetKey() == brightKey && p.getCurrentPresetName() == "Bright Sine",
               "preset instrument selected, key and name exposed");
        check (pm.recents().size() == 1 && pm.recents()[0] == brightKey, "loaded preset added to the recents");
        check (! p.isPresetModified(), "not modified right after loading");
        setReal (p, params::id::decay, 7.0f);
        check (p.isPresetModified(), "modified after a parameter change");
        p.resetPreset();
        check (! p.isPresetModified() && std::abs (realValue (p, params::id::decay) - 2.0f) < 1e-3f, "Reset Preset restores the preset's values");

        // Library preset (read only file in the library).
        juce::String libKey;
        for (auto& info : pm.all()) if (info.source == PresetSource::library) libKey = info.key;
        check (libKey.startsWith ("lib:") && p.loadPreset (libKey) && std::abs (realValue (p, params::id::release) - 1.2f) < 1e-3f
               && realValue (p, params::id::transpose) == 0.0f && p.getSelectedInstrumentId() == idA, "library preset loads (its value + defaults)", libKey);

        // Save As, Save (overwrite), Save of a non-user preset (= Save As), reload in a fresh processor.
        p.loadPreset (brightKey);
        setReal (p, params::id::sustain, 50.0f);
        const auto mine = p.saveUserPreset ("My Sine", { "warm", "soft" }, true);
        const auto* mineInfo = pm.find (mine);
        check (mine.startsWith ("user:") && mineInfo != nullptr && mineInfo->file.isAChildOf (pm.userPresetFolder()) && p.getCurrentPresetKey() == mine
               && p.getCurrentPresetName() == "My Sine" && ! p.isPresetModified(), "Save As writes a user preset and makes it current", p.getPresetError());
        setReal (p, params::id::sustain, 25.0f);
        check (p.isPresetModified(), "modified after Save As + change");
        const auto again = p.saveUserPreset ("My Sine", { "warm", "soft" }, false);
        PresetData back;
        juce::String err;
        check (again == mine && countView (pm, PresetManager::View::user) == 2 && pm.load (mine, back, err)
               && std::abs (back.parameters[params::id::sustain] - 25.0f) < 1e-3f && back.instrumentId == idB && back.mapping.size() == 3
               && back.tags.contains ("warm") && back.category == "Alpha" && ! p.isPresetModified(),
               "Save overwrites the current user preset (same key, new values, mapping snapshot, tags, category)", err);
        p.loadPreset (firstKey);
        const auto fromInst = p.saveUserPreset ("From Instrument", {}, false);
        check (fromInst.isNotEmpty() && fromInst != mine && countView (pm, PresetManager::View::user) == 3, "Save on an instrument preset creates a new user preset");
        {
            SwellKeysProcessor q;
            check (q.loadPreset (mine) && std::abs (realValue (q, params::id::sustain) - 25.0f) < 1e-3f && q.getSelectedInstrumentId() == idB
                   && std::abs (realValue (q, params::id::attack) - 1.5f) < 1e-3f, "saved preset reloads in a fresh processor");
        }

        // State v2: parameters come from the project, not from the preset.
        p.loadPreset (mine);
        setReal (p, params::id::attack, 3.0f);
        juce::MemoryBlock st;
        p.getStateInformation (st);
        {
            auto xml = juce::AudioProcessor::getXmlFromBinary (st.getData(), (int) st.getSize());
            check (xml != nullptr && xml->getIntAttribute ("stateFormatVersion") == SwellKeysProcessor::kStateFormatVersion && SwellKeysProcessor::kStateFormatVersion == 2,
                   "state format version 2");
            SwellKeysProcessor q;
            q.setStateInformation (st.getData(), (int) st.getSize());
            check (std::abs (realValue (q, params::id::attack) - 3.0f) < 1e-3f && std::abs (realValue (q, params::id::sustain) - 25.0f) < 1e-3f,
                   "state v2 keeps the changed parameters (not reset to the preset's)", juce::String (realValue (q, params::id::attack)));
            check (q.getCurrentPresetKey() == mine && q.getCurrentPresetName() == "My Sine" && q.getSelectedInstrumentId() == idB && q.isPresetModified(),
                   "state v2 restores the preset key, name and its values (still shown as modified)");
            q.resetPreset();
            check (std::abs (realValue (q, params::id::attack) - 1.5f) < 1e-3f && ! q.isPresetModified(), "Reset after restore goes back to the saved preset");
        }
        // Migration of a phase 2 state (version 1: only the instrument and the parameters).
        p.loadPreset (firstKey);
        setReal (p, params::id::attack, 0.25f);
        {
            auto v1 = p.apvts.copyState();
            v1.setProperty ("stateFormatVersion", 1, nullptr);
            v1.setProperty ("instrumentId", idC, nullptr);
            for (auto prop : { "presetKey", "presetName", "presetSnapshot" }) v1.removeProperty (prop, nullptr);
            const auto mb = stateWith (v1);
            SwellKeysProcessor q;
            q.setStateInformation (mb.getData(), (int) mb.getSize());
            check (q.getCurrentPresetKey() == "inst:" + idC && q.getCurrentPresetName() == m->find (idC)->displayName && q.getSelectedInstrumentId() == idC,
                   "v1 state: instrument preset of its instrument, display name", q.getCurrentPresetName());
            check (std::abs (realValue (q, params::id::attack) - 0.25f) < 1e-3f && q.isPresetModified(), "v1 state: parameters kept, modified vs the defaults");
            p.resetPreset();
            auto v1Default = p.apvts.copyState();
            v1Default.setProperty ("stateFormatVersion", 1, nullptr);
            v1Default.setProperty ("instrumentId", idC, nullptr);
            // Saved by 0.1 / 0.2 at their defaults: the curve was Exponential then (params::legacyDefaults).
            v1Default.getChildWithProperty ("id", juce::String (params::id::envCurve)).setProperty ("value", 1.0f, nullptr);
            const auto mb2 = stateWith (v1Default);
            SwellKeysProcessor q2;
            q2.setStateInformation (mb2.getData(), (int) mb2.getSize());
            check (! q2.isPresetModified() && realValue (q2, params::id::envCurve) == 1.0f,
                   "v1 state with default parameters: not modified, keeps its Exponential curve");
            q2.resetPreset();
            check (! q2.isPresetModified() && realValue (q2, params::id::envCurve) == 1.0f, "v1 state: Reset Preset keeps the Exponential curve of that time");
            auto v1Unknown = v1Default;
            v1Unknown.setProperty ("instrumentId", "Nowhere/Gone", nullptr);
            const auto mb3 = stateWith (v1Unknown);
            SwellKeysProcessor q3;
            q3.setStateInformation (mb3.getData(), (int) mb3.getSize());
            check (q3.getCurrentPresetKey() == "inst:Nowhere/Gone" && q3.getCurrentPresetName() == "Nowhere/Gone", "v1 state of an unknown instrument: name = id");
            auto future = v1Default;
            future.setProperty ("stateFormatVersion", 99, nullptr);
            future.setProperty ("presetKey", mine, nullptr);
            future.setProperty ("presetName", "My Sine", nullptr);
            future.setProperty ("presetSnapshot", "{\"attack\": 1.5}", nullptr);
            future.setProperty ("somethingNew", "x", nullptr);
            const auto mb4 = stateWith (future);
            SwellKeysProcessor q4;
            q4.setStateInformation (mb4.getData(), (int) mb4.getSize());
            check (q4.getCurrentPresetKey() == mine && q4.getCurrentPresetName() == "My Sine" && q4.isPresetModified(), "future state version: known fields read");
        }

        // Preset whose instrument is missing: parameters applied, silence, clear error.
        PresetData ghost;
        ghost.name = "Ghost";
        ghost.instrumentId = "Nowhere/Gone";
        ghost.parameters = { { params::id::release, 2.0f } };
        const auto ghostKey = pm.saveNew (ghost);
        check (ghostKey.isNotEmpty() && pm.find (ghostKey) != nullptr && ! pm.find (ghostKey)->instrumentAvailable, "preset of a missing instrument listed as unavailable");
        check (p.loadPreset (ghostKey) && std::abs (realValue (p, params::id::release) - 2.0f) < 1e-3f, "it still loads its parameters");
        waitFor ([&] { return ! p.isLoading(); }, 10000);
        auto out = renderProcessor (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) } }, 4800, 256);
        const auto err2 = p.getLoadError();
        check (peakOf (out) == 0.0f && err2.startsWith ("Instrument not found: Nowhere/Gone") && err2.contains ("Relocate or import"),
               "missing instrument: silence and a clear error", err2);
        renderProcessor (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 2400, 256);
        check (p.loadPreset (mine) && loadInto (p, idB, 48000, 256), "back to a preset whose instrument exists");
        out = renderProcessor (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) } }, 96000, 256);   // 1.5 s attack
        check (peakOf (out) > 0.01f && p.getLoadError().isEmpty(), "it plays again, error cleared", "peak " + juce::String (peakOf (out), 3));
        renderProcessor (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 9600, 256);

        // Offline render with streaming 'always' (streamer paused at first: only the non-realtime wait makes it exact).
        {
            auto& library = p.getLibrary();
            const auto savedOptions = library.loadOptions();
            p.loadPreset (firstKey);
            // Streaming is compared here: the effects (on by default) would carry the previous notes' tails from one
            // render to the next. Switched off, then silence until both sleep (cleared).
            setReal (p, params::id::revOn, 0.0f);
            setReal (p, params::id::dlyOn, 0.0f);
            for (int i = 0; i < 100 && (p.isReverbRunning() || p.isDelayRunning()); ++i)
                renderProcessor (p, {}, 48000, 256);
            check (! p.isReverbRunning() && ! p.isDelayRunning(), "effects switched off and asleep before the streaming comparison");
            auto renderNote = [&]
            {
                std::vector<float> r;
                auto l = renderProcessor (p, { { 0, juce::MidiMessage::noteOn (1, 62, (juce::uint8) 110) }, { 48000, juce::MidiMessage::noteOff (1, 62) } }, 72000, 256, &r);
                l.insert (l.end(), r.begin(), r.end());
                renderProcessor (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 4800, 256);
                return l;
            };
            auto reload = [&]
            {
                p.selectInstrument (idA);
                const bool ok = waitFor ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == idA; }, 30000);
                juce::AudioBuffer<float> b (2, 256); juce::MidiBuffer mb;
                p.processBlock (b, mb);
                return ok;
            };
            p.setNonRealtime (true);
            LoadOptions ram = savedOptions; ram.streaming = StreamingMode::off;
            library.setLoadOptions (ram);
            check (reload() && p.getLoadedInstrument()->streamedSampleCount() == 0, "instrument loaded in RAM (streaming off)");
            const auto inRam = renderNote();
            LoadOptions disk = savedOptions; disk.streaming = StreamingMode::always; disk.preloadFrames = 4096;
            library.setLoadOptions (disk);
            const bool streamed = reload() && p.getLoadedInstrument()->streamedSampleCount() == 3;
            check (streamed, "same instrument loaded with streaming 'always' (4096 preload frames)");
            juce::SharedResourcePointer<DiskStreamer> streamer;
            streamer->resetStatistics();
            streamer->setPausedForTesting (true);
            std::thread resume ([&] { juce::Thread::sleep (300); streamer->setPausedForTesting (false); });
            const auto fromDisk = renderNote();
            resume.join();
            float maxDiff = 0.0f;
            for (size_t i = 0; i < juce::jmin (inRam.size(), fromDisk.size()); ++i) maxDiff = juce::jmax (maxDiff, std::abs (inRam[i] - fromDisk[i]));
            check (streamed && inRam.size() == fromDisk.size() && peakOf (inRam) > 0.01f && maxDiff <= 1.0e-6f && streamer->underruns() == 0,
                   "offline render streamed from disk = render from RAM (processBlock passes isNonRealtime to the voices)",
                   "max diff " + juce::String (maxDiff, 9) + ", underruns " + juce::String (streamer->underruns()));
            p.setNonRealtime (false);
            library.setLoadOptions (savedOptions);
            reload();
        }

        testPresetRegressions (p, idB, idC);
        testRecentStepping (p);
        p.loadPreset (mine);

        // Favourites + editor.
        pm.setFavourite (brightKey, true);
        pm.setFavourite (libKey, true);
        exerciseEditor (p, "synthetic library");
    }
    // Clean up: user presets, temporary support folder.
    for (auto& f : shared->userPresetFolder().findChildFiles (juce::File::findFiles, true, "*.skpreset")) f.deleteFile();
    shared->rescanUserPresets();
    paths::setSupportFolderOverride (savedSupport);
    paths::setLibraryRootOverride ({});
    shared->userData().reload();
    base.deleteRecursively();
}

//==============================================================================
// UI captures: SwellKeysTests <library> --screenshots <folder>
static void snapshot (juce::Component& c, const juce::File& file)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
    file.deleteFile();
    juce::FileOutputStream os (file);
    const bool ok = os.openedOk() && juce::PNGImageFormat().writeImageToStream (img, os);
    check (ok, "screenshot " + file.getFullPathName(), juce::String (img.getWidth()) + " x " + juce::String (img.getHeight()));
}

static void takeScreenshots (const juce::File& root, const juce::File& outDir)
{
    section ("UI screenshots");
    outDir.createDirectory();
    paths::setLibraryRootOverride (root);
    SwellKeysProcessor p;
    p.setPlayConfigDetails (0, 2, 48000, 512);
    p.prepareToPlay (48000, 512);
    check (waitFor ([&] { return p.getLibrary().hasScanned() && p.getCurrentPresetKey().isNotEmpty(); }, 60000), "library scanned, preset loaded");
    waitFor ([&] { return ! p.isLoading(); }, 60000);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto* se = dynamic_cast<SwellKeysEditor*> (ed.get());
    if (se == nullptr) { check (false, "editor"); return; }
    se->setSize (SwellKeysEditor::designWidth, SwellKeysEditor::designHeight);
    se->refreshNow();
    pumpMessages (300);
    snapshot (*ed, outDir.getChildFile ("main-library.png"));   // preset as loaded: the owner's default reverb + delay + envelope
    {
        // Header wordmark at 2x (logo, divider, "Swell Keys" and its tagline) to judge the typography up close.
        auto img = ed->createComponentSnapshot ({ 0, 0, 560, 76 }, true, 2.0f);
        auto file = outDir.getChildFile ("header-wordmark@2x.png");
        file.deleteFile();
        juce::FileOutputStream os (file);
        check (os.openedOk() && juce::PNGImageFormat().writeImageToStream (img, os), "screenshot " + file.getFullPathName());
    }
    snapshot (*ed, outDir.getChildFile ("fx-main-on.png"));     // effects on: delay synced 1/4 (division + ms), reverb Ambient

    // Effects area, both effects switched off.
    setReal (p, params::id::dlyOn, 0.0f);
    setReal (p, params::id::revOn, 0.0f);
    se->getFxRack().refresh();
    pumpMessages (200);
    snapshot (*ed, outDir.getChildFile ("fx-main-off.png"));
    // Delay free time, Stereo; reverb Plate, HQ, reverb only.
    setReal (p, params::id::dlySync, 0.0f);
    setReal (p, params::id::dlyMode, 1.0f);
    setReal (p, params::id::revAlgo, 2.0f);
    setReal (p, params::id::revHQ, 1.0f);
    setReal (p, params::id::revOn, 1.0f);
    setReal (p, params::id::dlyOn, 0.0f);
    se->getFxRack().refresh();
    pumpMessages (200);
    snapshot (*ed, outDir.getChildFile ("fx-main-free-time.png"));
    for (auto* fxId : params::effectIds) { auto* prm = p.apvts.getParameter (fxId); prm->setValueNotifyingHost (prm->getDefaultValue()); }
    se->getFxRack().refresh();
    pumpMessages (100);

    // Phase 5 (Reverse), through the editor API: the FX rack, the Reverse page (Reverse, then Ping-Pong) and the Delay
    // detail editor. Until package D implements them, these show the current main page.
    snapshot (*ed, outDir.getChildFile ("main-rack.png"));
    se->showPage (SwellKeysEditor::Page::reverse);
    setReal (p, params::id::rvsMode, (float) reverse::Mode::reverse);
    se->refreshNow();
    pumpMessages (300);
    snapshot (*ed, outDir.getChildFile ("reverse-page.png"));
    setReal (p, params::id::rvsMode, (float) reverse::Mode::pingPong);
    se->refreshNow();
    pumpMessages (300);
    snapshot (*ed, outDir.getChildFile ("reverse-page-pingpong.png"));
    for (auto* rid : params::reverseIds) { auto* prm = p.apvts.getParameter (rid); prm->setValueNotifyingHost (prm->getDefaultValue()); }
    se->showPage (SwellKeysEditor::Page::instrument);
    se->openModuleEditor ("delay");
    se->refreshNow();
    pumpMessages (300);
    snapshot (*ed, outDir.getChildFile ("rack-detail-delay.png"));
    se->openModuleEditor ("delay");   // a second click closes it
    se->refreshNow();
    pumpMessages (100);

    auto& pm = p.getPresets();
    std::vector<juce::String> keys;
    for (auto& info : pm.all()) if (info.source == PresetSource::instrument) keys.push_back (info.key);
    if (keys.size() > 5) { pm.setFavourite (keys[1], true); pm.setFavourite (keys[5], true); }
    pumpMessages (100);
    se->getBrowser().setView (PresetManager::View::favourites);
    se->refreshNow();
    pumpMessages (200);
    snapshot (*ed, outDir.getChildFile ("browser-favourites.png"));

    se->getBrowser().setView (PresetManager::View::library);
    se->getBrowser().setSearchText ("piano");
    se->refreshNow();
    pumpMessages (200);
    snapshot (*ed, outDir.getChildFile ("browser-search.png"));
    se->getBrowser().setSearchText ({});

    // Artwork: every illustration in the banner (each instrument with its own image, then one instrument per category
    // that only has the category's image), and the browser's category thumbnails. Names come from the library.
    {
        ui::Illustrations art;
        auto model = p.getLibrary().model();
        std::vector<std::pair<juce::String, juce::String>> shots;   // preset key, file name
        juce::StringArray categoriesDone;
        for (auto idx : model->browseOrder())
        {
            const auto& inst = model->instruments[(size_t) idx];
            ui::Illustrations::Subject subject;
            subject.categoryFolder = inst.categoryFolder; subject.categoryDisplay = inst.categoryDisplay;
            subject.instrumentName = inst.displayName; subject.instrumentFolder = inst.folderName;
            const auto key = art.find (subject);
            const auto* entry = art.entry (key);
            if (entry == nullptr) continue;
            if (! entry->isCategory)
                shots.push_back ({ "inst:" + inst.id, "art-" + juce::File::createLegalFileName (inst.categoryFolder + " - " + inst.displayName) + ".png" });
            else if (! categoriesDone.contains (inst.categoryFolder))
            {
                categoriesDone.add (inst.categoryFolder);
                shots.push_back ({ "inst:" + inst.id, "art-category-" + juce::File::createLegalFileName (inst.categoryFolder) + ".png" });
            }
        }
        se->getBrowser().setView (PresetManager::View::library);
        for (auto& [key, file] : shots)
        {
            p.loadPreset (key);
            se->refreshNow();
            waitFor ([&] { return ! p.isLoading(); }, 60000);
            pumpMessages (300);
            snapshot (*ed, outDir.getChildFile (file));
        }
        se->getBrowser().collapseAllGroups (true);
        pumpMessages (100);
        snapshot (*ed, outDir.getChildFile ("art-browser.png"));
        se->getBrowser().collapseAllGroups (false);
    }

    se->showLibraryPage (true);
    pumpMessages (500);
    snapshot (*ed, outDir.getChildFile ("library-settings.png"));
    se->showLibraryPage (false);

    // A changed setting ("edited" mark) and the Save As dialog (an AlertWindow inside the editor).
    setReal (p, params::id::attack, 0.2f);
    se->saveAs();
    pumpMessages (300);
    snapshot (*ed, outDir.getChildFile ("save-as-dialog.png"));
    swellkeys::ui::dialogs::closeAll (*se);
    p.editorBeingDeleted (ed.get());
}

static void writeMappingReport (const juce::File& root, const juce::File& outFile)
{
    section ("Mapping report with full analysis");
    DisplayNames names; names.loadBuiltIn(); names.loadOverrides (root);
    auto model = LibraryScanner::scan (root, names);
    for (auto& inst : model.instruments)
    {
        auto r = loadInstrument (inst, root, {}, {}, nullptr);
        for (auto& s : inst.samples)
            for (auto& [path, a] : r.analyses) if (path == s.relativePath) s.analysis = a;
    }
    outFile.replaceWithText (LibraryIndex::mappingReport (model));
    int analysed = 0, ok = 0, low = 0;
    for (auto& inst : model.instruments) for (auto& s : inst.samples)
        if (s.analysis.done) { ++analysed; if (s.analysis.pitchConfidence < 0.5f) ++low; else if (std::abs (s.analysis.centsFromRoot) <= 35.0f) ++ok; }
    check (analysed == model.totalSamples, "report written: " + outFile.getFullPathName(),
           juce::String (ok) + "/" + juce::String (analysed) + " samples within 35 cents of their root, " + juce::String (low) + " low-confidence");
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;
    swell::Licence::unlockForTesting();
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (argv[i]);
    const bool quick = args.contains ("--quick");
    args.removeString ("--quick");
    const bool fxOnly = args.contains ("--fx-only");   // only the effect tests (e.g. under a sanitizer)
    args.removeString ("--fx-only");
    const bool reverseOnly = args.contains ("--reverse-only");   // only the phase 5 Reverse tests
    args.removeString ("--reverse-only");
    const bool levelOnly = args.contains ("--level-only");   // only the output level tests (Tests/LevelTests.cpp)
    args.removeString ("--level-only");
    juce::String reportPath;
    for (int i = 0; i < args.size(); ++i) if (args[i] == "--report") { reportPath = args[i + 1]; args.removeRange (i, 2); break; }
    juce::String screenshotPath;
    for (int i = 0; i < args.size(); ++i) if (args[i] == "--screenshots") { screenshotPath = args[i + 1]; args.removeRange (i, 2); break; }

    auto support = testTempFolder().getChildFile ("swellkeys-test-support");
    support.deleteRecursively();
    paths::setSupportFolderOverride (support);
    // Every processor shares one preset manager: its user presets go to a temporary folder for the whole run
    // (the real ~/Music/Swell Audio/Swell Keys/User Presets is never read or written by the tests).
    auto userPresets = testTempFolder().getChildFile ("swellkeys-test-user-presets");
    userPresets.deleteRecursively();
    juce::SharedResourcePointer<PresetManager> sharedPresets;
    sharedPresets->setUserPresetFolderOverride (userPresets);
    sharedPresets->setMoveToTrash (false);
    // Illustrations: the user's folder (~/Music/Swell Audio/Swell Keys/Illustrations) is never read by the tests.
    auto userArt = testTempFolder().getChildFile ("swellkeys-test-illustrations");
    userArt.deleteRecursively();
    ui::Illustrations::setUserFolderOverride (userArt);

    if (screenshotPath.isNotEmpty())
    {
        juce::File root (args.isEmpty() ? juce::SystemStats::getEnvironmentVariable ("SWELL_KEYS_LIBRARY", {}) : args[0]);
        if (! root.isDirectory()) { std::cout << "--screenshots needs the library folder\n"; return 2; }
        takeScreenshots (root, juce::File::getCurrentWorkingDirectory().getChildFile (screenshotPath));
        support.deleteRecursively();
        userPresets.deleteRecursively();
        testTempFolder().deleteRecursively();
        std::cout << "\n" << passed << " passed, " << failed << " failed\n";
        return failed == 0 ? 0 : 1;
    }

    if (reverseOnly)
    {
        juce::File root (args.isEmpty() ? juce::SystemStats::getEnvironmentVariable ("SWELL_KEYS_LIBRARY", {}) : args[0]);
        const auto libraryOrNone = root.isDirectory() ? root : juce::File();
        runReverseTests (libraryOrNone, quick);
        runReverseSampleTests (libraryOrNone, quick);
        runReverseFxTests (libraryOrNone, quick);
        runReverseReverbTests (libraryOrNone, quick);
        runReversePageTests (libraryOrNone, quick);
        paths::setLibraryRootOverride ({});
        support.deleteRecursively();
        userPresets.deleteRecursively();
        testTempFolder().deleteRecursively();
        std::cout << "\n" << passed << " passed, " << failed << " failed\n";
        for (auto& f : failures) std::cout << "  FAILED: " << f << "\n";
        return failed == 0 ? 0 : 1;
    }

    if (levelOnly)
    {
        juce::File root (args.isEmpty() ? juce::SystemStats::getEnvironmentVariable ("SWELL_KEYS_LIBRARY", {}) : args[0]);
        runLevelTests (root.isDirectory() ? root : juce::File(), quick);
        support.deleteRecursively();
        userPresets.deleteRecursively();
        testTempFolder().deleteRecursively();
        std::cout << "\n" << passed << " passed, " << failed << " failed\n";
        for (auto& f : failures) std::cout << "  FAILED: " << f << "\n";
        return failed == 0 ? 0 : 1;
    }

    if (fxOnly)
    {
        juce::File root (args.isEmpty() ? juce::SystemStats::getEnvironmentVariable ("SWELL_KEYS_LIBRARY", {}) : args[0]);
        runFxTests (root.isDirectory() ? root : juce::File(), quick);
        support.deleteRecursively();
        userPresets.deleteRecursively();
        testTempFolder().deleteRecursively();
        std::cout << "\n" << passed << " passed, " << failed << " failed\n";
        for (auto& f : failures) std::cout << "  FAILED: " << f << "\n";
        return failed == 0 ? 0 : 1;
    }

    testNoteNames();
    testKeyMapAndEnvelope();
    testVoices();
    testRegressions();

    juce::File root (args.isEmpty() ? juce::SystemStats::getEnvironmentVariable ("SWELL_KEYS_LIBRARY", {}) : args[0]);
    // Phase 3 work packages: synthetic tests always run, library tests only when 'root' is a folder.
    {
        const auto libraryOrNone = root.isDirectory() ? root : juce::File();
        runPresetTests (libraryOrNone, quick);
        runLibraryTests (libraryOrNone, quick);
        runStreamingTests (libraryOrNone, quick);
        runFxTests (libraryOrNone, quick);
        runIllustrationTests (libraryOrNone, quick);
        runLevelTests (libraryOrNone, quick);
        // Phase 5, Reverse (after the output level tests).
        runReverseTests (libraryOrNone, quick);
        runReverseSampleTests (libraryOrNone, quick);
        runReverseFxTests (libraryOrNone, quick);
        runReverseReverbTests (libraryOrNone, quick);
        runReversePageTests (libraryOrNone, quick);
        paths::setLibraryRootOverride ({});
    }
    testPresetsInProcessor();
    testDialogsAcrossEditors();
    testBrowserScanningMessage();
    testReleaseTriggerTail();
    if (root.isDirectory())
    {
        paths::setLibraryRootOverride (root);
        testLibrary (root, quick);
        testProcessor (root, quick);
        if (reportPath.isNotEmpty()) writeMappingReport (root, juce::File (reportPath));
    }
    else
        std::cout << "\n(library tests skipped: pass the library folder or set SWELL_KEYS_LIBRARY)\n";

    support.deleteRecursively();
    userPresets.deleteRecursively();
    testTempFolder().deleteRecursively();
    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    for (auto& f : failures) std::cout << "  FAILED: " << f << "\n";
    return failed == 0 ? 0 : 1;
}
