// Swell Keys - disk streaming tests (phase 3, streaming work package).
// Synthetic WAV files are written to a temporary folder, scanned like a library, loaded fully in RAM and streamed,
// and rendered through VoiceManager: streamed playback must give the same samples as RAM playback.
#include "TestCommon.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include "Engine/SampleEngine/InstrumentLoader.h"
#include "Engine/VoiceManager/VoiceManager.h"
#include "Library/LibraryScanner/LibraryScanner.h"
#include "Library/LibraryService.h"
#include "Library/Metadata/DisplayNames.h"
#include <thread>

using namespace swellkeys;

namespace
{
//==============================================================================
// Synthetic material
struct WavSpec
{
    double sampleRate = 48000;
    int bits = 16;                 // 16, 24 or 32 (float)
    int channels = 2;
    double seconds = 3.0;
    int leadingSilence = 2000;     // frames of digital silence before the note (trimmed by the loader)
    int root = 60;
    bool loop = false;             // steady tone with a forward loop in a 'smpl' chunk
};

// Decaying harmonic tone with a little noise: every interpolation tap matters, so any difference shows.
bool writeWav (const juce::File& file, const WavSpec& spec, int seed)
{
    file.deleteFile();
    file.getParentDirectory().createDirectory();
    const int frames = (int) (spec.seconds * spec.sampleRate);
    juce::AudioBuffer<float> buf (spec.channels, frames);
    buf.clear();
    juce::Random rnd (seed);
    const double hz = 440.0 * std::pow (2.0, (spec.root - 69) / 12.0);
    const double period = spec.sampleRate / hz;
    for (int c = 0; c < spec.channels; ++c)
    {
        auto* d = buf.getWritePointer (c);
        for (int i = spec.leadingSilence; i < frames; ++i)
        {
            const double t = (double) (i - spec.leadingSilence) / spec.sampleRate;
            double v = 0;
            if (spec.loop)
                v = 0.4 * std::sin (juce::MathConstants<double>::twoPi * (double) (i - spec.leadingSilence) / period);
            else
            {
                for (int h = 1; h <= 6; ++h)
                    v += (0.45 / h) * std::sin (juce::MathConstants<double>::twoPi * hz * h * t + 0.3 * c * h);
                v *= std::exp (-t / (0.6 * spec.seconds)) * juce::jmin (1.0, t * 2000.0);
                v += 0.01 * (rnd.nextDouble() * 2.0 - 1.0);
            }
            d[i] = (float) v;
        }
    }
    auto opts = juce::AudioFormatWriterOptions().withSampleRate (spec.sampleRate).withNumChannels (spec.channels).withBitsPerSample (spec.bits);
    if (spec.loop)
    {
        const auto cycles = std::floor ((frames - spec.leadingSilence) * 0.4 / period);
        const auto loopStart = spec.leadingSilence + (juce::int64) std::round (period * 10);
        const auto loopEnd = loopStart + (juce::int64) std::round (period * cycles);
        opts = opts.withMetadata ("MidiUnityNote", juce::String (spec.root))
                   .withMetadata ("NumSampleLoops", "1")
                   .withMetadata ("Loop0Type", "0")
                   .withMetadata ("Loop0Start", juce::String (loopStart))
                   .withMetadata ("Loop0End", juce::String (loopEnd - 1));   // smpl end is inclusive
    }
    std::unique_ptr<juce::OutputStream> os (file.createOutputStream());
    if (os == nullptr) return false;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (os, opts);
    return writer != nullptr && writer->writeFromAudioSampleBuffer (buf, 0, frames);
}

juce::String noteName (int midi) { return midiNoteName (midi, OctaveConvention::c5is60); }

struct TestLibrary
{
    juce::File root;
    LibraryModel model;
    const InstrumentEntry* find (const juce::String& folderName) const
    {
        for (auto& i : model.instruments) if (i.folderName == folderName) return &i;
        return nullptr;
    }
};

void writeInstrument (const juce::File& folder, const juce::String& name, WavSpec spec, int firstRoot, int lastRoot, int step, int seed)
{
    for (int root = firstRoot; root <= lastRoot; root += step)
    {
        spec.root = root;
        spec.leadingSilence = 500 + (root * 37) % 2500;
        spec.seconds = 2.0 + (double) ((root * 13) % 10) * 0.1;
        writeWav (folder.getChildFile (name + "_" + noteName (root) + ".wav"), spec, seed + root);
    }
}

//==============================================================================
// Rendering
struct Ev { int at; int type; int a; int b; };   // type 0 note on (key, velocity), 1 note off, 2 pedal (down), 3 all sound off
enum { on = 0, off = 1, pedal = 2, soundOff = 3 };

struct Render
{
    std::vector<float> l, r;
    int maxChannels = 0;    // streaming channels held by the manager (peak)
    int maxVoices = 0;
};

using SemisFn = std::function<float (int)>;

// seed != 0: random block sizes. paceMs: sleep after each block (realtime tests: give the streamer time, like a real host).
Render renderSeq (VoiceManager& vm, const Instrument* inst, std::vector<Ev> evs, int total, SemisFn semis = {}, int seed = 0, int paceMs = 0)
{
    Render out;
    out.l.assign ((size_t) total, 0.0f);
    out.r.assign ((size_t) total, 0.0f);
    std::stable_sort (evs.begin(), evs.end(), [] (auto& x, auto& y) { return x.at < y.at; });
    juce::Random rnd (seed);
    size_t e = 0;
    for (int pos = 0; pos < total;)
    {
        while (e < evs.size() && evs[e].at <= pos)
        {
            auto& ev = evs[e++];
            if (ev.type == on) vm.noteOn (inst, 0, ev.a, ev.b);
            else if (ev.type == off) vm.noteOff (ev.a);
            else if (ev.type == pedal) vm.setSustainPedal (ev.a != 0);
            else vm.allSoundOff();
        }
        int n = seed != 0 ? 1 + rnd.nextInt (1024) : 512;
        n = juce::jmin (n, total - pos);
        if (e < evs.size()) n = juce::jmin (n, evs[e].at - pos);
        if (n <= 0) n = 1;
        const float s0 = semis ? semis (pos) : 0.0f, s1 = semis ? semis (pos + n) : 0.0f;
        vm.render (out.l.data() + pos, out.r.data() + pos, n, s0, s1);
        out.maxChannels = juce::jmax (out.maxChannels, vm.streamingChannelsHeld());
        out.maxVoices = juce::jmax (out.maxVoices, vm.activeVoiceCount());
        pos += n;
        if (paceMs > 0) juce::Thread::sleep (paceMs);
    }
    return out;
}

bool same (float a, float b) { return std::equal_to<float>() (a, b); }   // exact comparison, on purpose

float maxDiff (const Render& a, const Render& b)
{
    float m = 0;
    for (size_t i = 0; i < a.l.size(); ++i) m = juce::jmax (m, std::abs (a.l[i] - b.l[i]), std::abs (a.r[i] - b.r[i]));
    return m;
}

float peak (const std::vector<float>& v, size_t from = 0, size_t to = SIZE_MAX)
{
    float p = 0;
    for (size_t i = from; i < juce::jmin (to, v.size()); ++i) p = juce::jmax (p, std::abs (v[i]));
    return p;
}

float maxStep (const std::vector<float>& v, size_t from = 1, size_t to = SIZE_MAX)
{
    float m = 0;
    for (size_t i = juce::jmax<size_t> (1, from); i < juce::jmin (to, v.size()); ++i) m = juce::jmax (m, std::abs (v[i] - v[i - 1]));
    return m;
}

bool allFinite (const Render& r)
{
    for (size_t i = 0; i < r.l.size(); ++i) if (! std::isfinite (r.l[i]) || ! std::isfinite (r.r[i])) return false;
    return true;
}

VoiceManager::Settings defaultSettings (int polyphony = 128)
{
    VoiceManager::Settings s;
    s.polyphony = polyphony;
    s.env.release = 0.3f;
    return s;
}

// Same events rendered with the RAM instrument and the streamed one (non-realtime), compared sample by sample.
void compareRenders (const juce::String& what, const Instrument& ram, const Instrument& streamed, double hostRate,
                     const std::vector<Ev>& evs, int total, SemisFn semis = {}, int polyphony = 128, int blockSeed = 0)
{
    VoiceManager a, b;
    a.prepare (hostRate); b.prepare (hostRate);
    a.setSettings (defaultSettings (polyphony)); b.setSettings (defaultSettings (polyphony));
    a.setNonRealtime (true); b.setNonRealtime (true);
    const auto ra = renderSeq (a, &ram, evs, total, semis, blockSeed);
    const auto rb = renderSeq (b, &streamed, evs, total, semis, blockSeed);
    const float d = maxDiff (ra, rb);
    const float p = juce::jmax (peak (ra.l), peak (ra.r));
    check (d <= 1.0e-6f && p > 0.01f && rb.maxChannels > 0 && allFinite (rb),
           what + ": streamed == RAM",
           "max diff " + juce::String (d, 9) + ", peak " + juce::String (p, 3) + ", " + juce::String (rb.maxVoices) + " voices, "
           + juce::String (rb.maxChannels) + " streams");
}

LoadOptions streamingOptions (StreamingMode mode, int preload = 4096)
{
    LoadOptions o;
    o.streaming = mode;
    o.preloadFrames = preload;
    return o;
}

std::vector<int> sampledRoots (const Instrument& inst)
{
    std::vector<int> r;
    for (auto& z : inst.zones) if (! z.isRelease) r.push_back (z.rootNote);
    std::sort (r.begin(), r.end());
    r.erase (std::unique (r.begin(), r.end()), r.end());
    return r;
}

// The standard set of note sequences, each compared RAM vs streamed.
void compareAllSequences (const juce::String& name, const Instrument& ram, const Instrument& st, double hostRate, bool quick)
{
    const auto roots = sampledRoots (ram);
    const int sr = (int) hostRate;

    {   // Every sample to the end of its file (end-of-file fade), held with the pedal.
        std::vector<Ev> evs { { 0, pedal, 1, 0 } };
        int t = 0;
        for (auto root : roots) { evs.push_back ({ t, on, root, 100 }); evs.push_back ({ t + 100, off, root, 0 }); t += sr / 4; }
        compareRenders (name + ", every sample to its end", ram, st, hostRate, evs, t + sr * 3);
    }
    {   // +24 and -24 semitones (4x and 1/4 speed), and a bend sweeping across both.
        std::vector<Ev> evs;
        for (size_t i = 0; i < roots.size(); i += 2) evs.push_back ({ (int) i * sr / 10, on, roots[i], 110 });
        compareRenders (name + ", +24 semitones", ram, st, hostRate, evs, sr * 2, [] (int) { return 24.0f; });
        compareRenders (name + ", -24 semitones", ram, st, hostRate, evs, sr * 2, [] (int) { return -24.0f; });
        compareRenders (name + ", bend -24 -> +24", ram, st, hostRate, evs, sr * 3,
                        [sr] (int pos) { return -24.0f + 48.0f * juce::jlimit (0.0f, 1.0f, (float) pos / (float) (sr * 3)); });
    }
    {   // Chord of 88 voices (64+), held then released; also with random block sizes.
        std::vector<Ev> evs;
        for (int k = 21; k <= 108; ++k) { evs.push_back ({ k % 3, on, k, 40 + k % 80 }); evs.push_back ({ sr + k * 50, off, k, 0 }); }
        compareRenders (name + ", 88-voice chord", ram, st, hostRate, evs, sr * 3);
        if (! quick) compareRenders (name + ", 88-voice chord, random blocks", ram, st, hostRate, evs, sr * 3, {}, 128, 1234);
    }
    {   // Sustain pedal: a fast arpeggio under the pedal, released two seconds later.
        std::vector<Ev> evs { { 10, pedal, 1, 0 } };
        for (int i = 0; i < 48; ++i) { const int k = 36 + (i * 7) % 60; evs.push_back ({ 100 + i * 1500, on, k, 90 }); evs.push_back ({ 100 + i * 1500 + 700, off, k, 0 }); }
        evs.push_back ({ sr * 2, pedal, 0, 0 });
        compareRenders (name + ", sustain pedal", ram, st, hostRate, evs, sr * 3, {}, 128, quick ? 0 : 77);
    }
    {   // Very short notes (0..20 samples), and notes released at the sample they start.
        std::vector<Ev> evs;
        for (int i = 0; i < 40; ++i) { const int k = 40 + i; const int at = i * 997; evs.push_back ({ at, on, k, 127 }); evs.push_back ({ at + (i % 21), off, k, 0 }); }
        compareRenders (name + ", very short notes", ram, st, hostRate, evs, sr * 2);
    }
    {   // Retriggers of one key: each strike fades the previous one.
        std::vector<Ev> evs;
        for (int i = 0; i < 30; ++i) evs.push_back ({ i * 2900, on, roots[roots.size() / 2], 60 + i });
        evs.push_back ({ 30 * 2900, off, roots[roots.size() / 2], 0 });
        compareRenders (name + ", retriggers", ram, st, hostRate, evs, sr * 3);
    }
    {   // Voice stealing at polyphony 4.
        std::vector<Ev> evs;
        for (int i = 0; i < 40; ++i) { const int k = 30 + (i * 11) % 70; evs.push_back ({ i * 1200, on, k, 100 }); evs.push_back ({ i * 1200 + 20000, off, k, 0 }); }
        compareRenders (name + ", stealing at polyphony 4", ram, st, hostRate, evs, sr * 2, {}, 4);
    }
}

LoadResult load (const InstrumentEntry& e, const juce::File& root, const LoadOptions& o)
{
    return loadInstrument (e, root, o, {}, nullptr);
}

// RAM and streamed loads of one synthetic instrument. The files may have gone since the scan (e.g. deleted by another
// process): a test that needs both returns when 'ok' is false instead of using a null instrument or an empty streamer.
struct LoadedPair
{
    const InstrumentEntry* entry = nullptr;
    LoadResult ram, st;
    bool ok = false;
};

LoadedPair loadPair (const TestLibrary& lib, const juce::String& folder, const LoadOptions& streamed)
{
    LoadedPair p;
    p.entry = lib.find (folder);
    if (p.entry == nullptr) { check (false, folder + " scanned"); return p; }
    p.ram = load (*p.entry, lib.root, streamingOptions (StreamingMode::off));
    p.st = load (*p.entry, lib.root, streamed);
    p.ok = p.ram.instrument != nullptr && p.st.instrument != nullptr && p.st.instrument->streamer.has_value();
    if (! p.ok) check (false, folder + " loads in RAM and streamed", p.ram.error + " | " + p.st.error);
    return p;
}

juce::String mb (size_t bytes) { return juce::File::descriptionOfSizeInBytes ((juce::int64) bytes); }

//==============================================================================
void testLoaderDecisions (const TestLibrary& lib)
{
    section ("Streaming: what the loader keeps in RAM");
    const auto* entry = lib.find ("Synth A");
    if (entry == nullptr) { check (false, "synthetic instrument scanned"); return; }

    auto ram = load (*entry, lib.root, streamingOptions (StreamingMode::off));
    auto st = load (*entry, lib.root, streamingOptions (StreamingMode::always));
    check (ram.instrument != nullptr && st.instrument != nullptr, "loads in both modes", ram.error + st.error);
    if (ram.instrument == nullptr || st.instrument == nullptr) return;
    check (ram.instrument->streamedSampleCount() == 0 && ! ram.instrument->streamer.has_value(), "streaming off: every sample in RAM, no streamer held");

    int expected = 0, loopsInRam = 0, shortInRam = 0, residentOk = 0, dataOk = 0;
    for (size_t i = 0; i < st.instrument->samples.size(); ++i)
    {
        const auto& s = st.instrument->samples[i];
        const auto& r = ram.instrument->samples[i];
        const bool shouldStream = ! r.hasLoop && r.numFrames > r.startFrame + 4096 + 4096;
        expected += shouldStream;
        if (r.hasLoop) loopsInRam += ! s.isStreamed() && s.hasLoop && s.numFrames == r.numFrames;
        if (! r.hasLoop && ! shouldStream) shortInRam += ! s.isStreamed();
        if (s.isStreamed())
        {
            residentOk += s.numFrames == s.startFrame + 4096 && s.endFrame == r.numFrames && s.startFrame == r.startFrame
                          && s.stream->totalFrames == r.numFrames && s.stream->firstStreamedFrame == s.numFrames;
            bool identical = s.isInt16 == r.isInt16 && s.numChannels == r.numChannels;
            for (int c = 0; c < s.numChannels && identical; ++c)
                for (juce::int64 f = -SampleData::kPadBefore; f < s.numFrames + SampleData::kPadAfter && identical; ++f)
                {
                    const float a = s.isInt16 ? (float) s.channel16 (c)[f] : s.channel32 (c)[f];
                    const float b = f < s.numFrames ? (r.isInt16 ? (float) r.channel16 (c)[f] : r.channel32 (c)[f]) : 0.0f;
                    identical = same (a, b);
                }
            dataOk += identical;
        }
    }
    const int streamed = st.instrument->streamedSampleCount();
    check (streamed == expected && expected > 0, "streaming always: every long sample is streamed",
           juce::String (streamed) + " of " + juce::String ((int) st.instrument->samples.size()) + " samples");
    check (loopsInRam >= 1, "looped samples stay entirely in RAM", juce::String (loopsInRam) + " looped");
    check (shortInRam >= 1, "samples shorter than start + preload + margin are not streamed", juce::String (shortInRam) + " short");
    check (residentOk == streamed && dataOk == streamed, "resident part = [0, start + preload), same values and zero padding as the RAM decode");
    check (st.instrument->memoryBytes() * 4 < ram.instrument->memoryBytes(), "streamed instrument uses a fraction of the RAM",
           mb (st.instrument->memoryBytes()) + " vs " + mb (ram.instrument->memoryBytes()));
    check (st.instrument->streamer.has_value() && (*st.instrument->streamer)->isReady()
           && (*st.instrument->streamer)->ramBytes() == (size_t) DiskStreamer::kNumChannels * 2 * DiskStreamer::kRingFrames * sizeof (float),
           "the first streamed instrument allocates the channel pool", mb ((*st.instrument->streamer)->ramBytes()) + " for "
           + juce::String (DiskStreamer::kNumChannels) + " channels");
    check (st.analyses.size() == ram.analyses.size() && same (st.instrument->levelGainDb, ram.instrument->levelGainDb),
           "without a cache, streamed samples are still analysed on the whole file (same loudness match)");
    {
        // The estimate renders 1.25 s and more of each sample: far past the resident part (preload 4096 frames here),
        // which it reads from the files. Same value, so the level never depends on the streaming settings.
        const float estRam = estimateLoudPlayingPeakDb (*ram.instrument), estSt = estimateLoudPlayingPeakDb (*st.instrument);
        check (same (estSt, estRam) && same (st.instrument->loudPlayingPeakDb, ram.instrument->loudPlayingPeakDb) && estRam > -150.0f,
               "loud-playing peak estimate: same streamed (preload 4096, read past it from the files) as in RAM",
               juce::String (estSt, 3) + " / " + juce::String (estRam, 3) + " dBFS before the level gain");
    }

    // Automatic mode: decided on the decoded size of the instrument.
    const auto decoded = estimateDecodedBytes (*entry);
    juce::int64 fromFiles = 0;
    for (auto& s : entry->samples) fromFiles += s.info.numFrames * s.info.numChannels * (s.info.bitsPerSample > 16 ? 4 : 2);
    check (decoded == fromFiles && decoded > 0, "decoded size estimated from the scanned headers", mb ((size_t) decoded));
    auto autoBig = streamingOptions (StreamingMode::automatic); autoBig.streamAboveBytes = decoded + 1;
    auto autoSmall = streamingOptions (StreamingMode::automatic); autoSmall.streamAboveBytes = decoded - 1;
    auto a1 = load (*entry, lib.root, autoBig), a2 = load (*entry, lib.root, autoSmall);
    check (a1.instrument != nullptr && a1.instrument->streamedSampleCount() == 0, "automatic: an instrument below the threshold stays in RAM");
    check (a2.instrument != nullptr && a2.instrument->streamedSampleCount() == streamed, "automatic: an instrument above the threshold is streamed");
    LoadOptions defaults;
    check (defaults.streaming == StreamingMode::automatic && load (*entry, lib.root, defaults).instrument->streamedSampleCount() == 0,
           "default options: a normal instrument is not streamed");

    // Cached analysis: only the resident part is read; the result is the same instrument.
    auto cachedEntry = *entry;
    for (auto& s : cachedEntry.samples)
        for (auto& [path, a] : ram.analyses) if (path == s.relativePath) s.analysis = a;
    auto cached = load (cachedEntry, lib.root, streamingOptions (StreamingMode::always));
    check (cached.instrument != nullptr && cached.instrument->streamedSampleCount() == streamed
           && (int) cached.analyses.size() == (int) ram.analyses.size() - streamed
           && same (cached.instrument->levelGainDb, ram.instrument->levelGainDb)
           && same (cached.instrument->loudPlayingPeakDb, ram.instrument->loudPlayingPeakDb)
           && same (estimateLoudPlayingPeakDb (*cached.instrument), estimateLoudPlayingPeakDb (*ram.instrument)),
           "cached analysis: streamed samples are not decoded entirely (only fresh analyses returned)",
           juce::String ((int) cached.analyses.size()) + " fresh of " + juce::String ((int) ram.analyses.size()));
    if (cached.instrument != nullptr)
    {
        std::vector<Ev> evs;
        for (int k = 30; k <= 100; k += 5) evs.push_back ({ (k - 30) * 300, on, k, 100 });
        compareRenders ("cached analysis", *ram.instrument, *cached.instrument, 48000, evs, 48000 * 3);
    }
}

void testExactness (const TestLibrary& lib, bool quick)
{
    struct Case { const char* folder; double hostRate; };
    const Case cases[] = { { "Synth A", 48000.0 }, { "Synth B", 44100.0 }, { "Synth C", 48000.0 }, { "Synth C", 44100.0 } };
    for (auto& c : cases)
    {
        const auto* e = lib.find (c.folder);
        section (juce::String ("Streaming exactness: ") + c.folder + " at " + juce::String (c.hostRate / 1000.0, 1) + " kHz");
        if (e == nullptr) { check (false, juce::String (c.folder) + " scanned"); continue; }
        auto ram = load (*e, lib.root, streamingOptions (StreamingMode::off));
        auto st = load (*e, lib.root, streamingOptions (StreamingMode::always));
        if (ram.instrument == nullptr || st.instrument == nullptr) { check (false, juce::String (c.folder) + " loads"); continue; }
        const auto& s0 = st.instrument->samples.front();
        std::cout << "  (" << (s0.isInt16 ? "16-bit" : "float") << ", " << s0.numChannels << " ch, " << s0.sampleRate << " Hz, "
                  << st.instrument->streamedSampleCount() << " streamed samples)" << std::endl;
        compareAllSequences (c.folder, *ram.instrument, *st.instrument, c.hostRate, quick || juce::String (c.folder) == "Synth C");
    }
}

//==============================================================================
void testRealtimeUnderrun (const TestLibrary& lib)
{
    section ("Streaming: realtime underrun (streamer paused)");
    auto pair = loadPair (lib, "Synth A", streamingOptions (StreamingMode::always));
    if (! pair.ok) return;
    const auto* e = pair.entry;
    auto& ram = pair.ram;
    auto& st = pair.st;
    auto& streamer = (*st.instrument->streamer).getObject();
    check (streamer.waitUntilAllIdle (3000), "every channel idle before the test");
    streamer.resetStatistics();

    const int note = sampledRoots (*ram.instrument)[2];
    const std::vector<Ev> evs { { 0, on, note, 120 } };
    const int total = 48000;

    VoiceManager ref; ref.prepare (48000); ref.setSettings (defaultSettings());
    const auto rr = renderSeq (ref, ram.instrument.get(), evs, total);

    VoiceManager vm; vm.prepare (48000); vm.setSettings (defaultSettings());
    vm.setNonRealtime (false);
    streamer.setPausedForTesting (true);
    const auto rs = renderSeq (vm, st.instrument.get(), evs, total);

    // The resident part plays normally; then the data is missing: a short fade, then silence.
    size_t lastSound = 0;
    for (size_t i = 0; i < rs.l.size(); ++i) if (! same (rs.l[i], 0.0f) || ! same (rs.r[i], 0.0f)) lastSound = i;
    size_t firstDiff = rs.l.size();
    for (size_t i = 0; i < rs.l.size(); ++i) if (! same (rs.l[i], rr.l[i]) || ! same (rs.r[i], rr.r[i])) { firstDiff = i; break; }
    const float stepRam = maxStep (rr.l), stepStreamed = juce::jmax (maxStep (rs.l), maxStep (rs.r));
    check (streamer.underruns() >= 1, "underrun counted", juce::String (streamer.underruns()) + " underrun(s)");
    check (allFinite (rs) && vm.activeVoiceCount() == 0, "no crash, the voice stops");
    check (firstDiff > 4096 / 2 && lastSound < firstDiff + 200, "identical until the data runs out, then silent within 3 ms",
           "first difference at " + juce::String ((int) firstDiff) + ", last sound at " + juce::String ((int) lastSound));
    check (stepStreamed <= stepRam * 1.05f + 1.0e-4f, "the cut fades out (no click)",
           "max step " + juce::String (stepStreamed, 5) + " vs " + juce::String (stepRam, 5) + " in the RAM render");

    section ("Streaming: slot lifetime");
    vm.killSlot (0);   // the key is still down: forget its release trigger, so only the channel can keep the slot busy
    check (vm.countForSlot (0) == 0 && vm.streamingChannelsHeld() == 1 && vm.isSlotInUse (0),
           "voice gone but its channel not acknowledged: the slot stays in use",
           juce::String (streamer.countChannels (DiskStreamer::ChannelState::cancelling)) + " channel(s) cancelling");
    check (! vm.isSlotInUse (1), "another slot is free");
    {
        VoiceManager other; other.prepare (48000);
        check (! other.isSlotInUse (0), "another plug-in instance does not see this instance's channels");
    }
    streamer.setPausedForTesting (false);
    const bool idle = streamer.waitUntilAllIdle (3000);
    check (idle && ! vm.isSlotInUse (0) && vm.streamingChannelsHeld() == 0, "acknowledged by the streamer: the slot becomes free");

    // Instrument dropped while its channel is still being cancelled: the channel keeps the file description alive.
    {
        auto again = load (*e, lib.root, streamingOptions (StreamingMode::always));
        if (again.instrument == nullptr) { check (false, "Synth A reloads", again.error); return; }
        std::vector<StreamSource::Ptr> sources;
        for (auto& smp : again.instrument->samples) if (smp.stream != nullptr) sources.push_back (smp.stream);
        auto refs = [&] { int n = 0; for (auto& p : sources) n += p->getReferenceCount(); return n; };
        const int before = refs();
        streamer.setPausedForTesting (true);
        vm.noteOn (again.instrument.get(), 3, sampledRoots (*again.instrument)[0], 100);
        std::vector<float> l (256), r (256);
        vm.render (l.data(), r.data(), 256, 0, 0);
        const bool held = refs() == before + 1;   // the channel holds its own reference
        vm.resetImmediately();
        const bool stillBusy = vm.isSlotInUse (3);
        sources.clear();
        again.instrument = nullptr;   // instrument freed while the channel is not idle: the channel's reference is the last one
        streamer.setPausedForTesting (false);
        check (held && stillBusy && streamer.waitUntilAllIdle (3000) && ! vm.isSlotInUse (3),
               "instrument freed while a channel was cancelling: no use after free, channel back to idle");
    }
}

// Real time, large host buffers at high pitch: one block reads more frames than one ring holds. Paced like a host
// (the streamer runs while the "host" waits for the next block): must play without underrun, like the RAM render.
void testRealtimeLargeBlocks (const TestLibrary& lib)
{
    section ("Streaming: realtime, large host buffers at high pitch");
    // Default preload (65536 frames, 1.4 s at 48 kHz): the first block plays from RAM while the ring fills.
    auto pair = loadPair (lib, "Synth A", streamingOptions (StreamingMode::always, LibraryService::defaultPreloadFrames));
    if (! pair.ok) return;
    auto& ram = pair.ram;
    auto& st = pair.st;
    auto& streamer = (*st.instrument->streamer).getObject();
    const int note = sampledRoots (*ram.instrument)[2];
    check (st.instrument->streamedSampleCount() > 0, "instrument streamed with the default preload");
    struct Case { int block; float semis; };
    for (auto c : { Case { 8192, 24.0f }, Case { 8192, 25.0f }, Case { 4096, 36.0f }, Case { 4096, 37.0f } })
    {
        check (streamer.waitUntilAllIdle (3000), "every channel idle before the test");
        streamer.resetStatistics();
        const int total = c.block * 6;
        auto render = [&] (const Instrument& inst, bool paced)
        {
            VoiceManager vm; vm.prepare (48000); vm.setSettings (defaultSettings());
            vm.setNonRealtime (false);
            Render out;
            out.l.assign ((size_t) total, 0.0f); out.r.assign ((size_t) total, 0.0f);
            vm.noteOn (&inst, 0, note, 120);
            for (int pos = 0; pos < total; pos += c.block)
            {
                vm.render (out.l.data() + pos, out.r.data() + pos, c.block, c.semis, c.semis);
                out.maxChannels = juce::jmax (out.maxChannels, vm.streamingChannelsHeld());
                if (paced) juce::Thread::sleep (juce::roundToInt (1000.0 * c.block / 48000.0));   // the host's block period
            }
            vm.allSoundOff();
            for (int b = 0; b < 4; ++b) { std::vector<float> l ((size_t) c.block), r ((size_t) c.block); vm.render (l.data(), r.data(), c.block, 0, 0); }
            return out;
        };
        const auto rr = render (*ram.instrument, false);
        const auto rs = render (*st.instrument, true);
        const float d = maxDiff (rr, rs);
        const double inc = std::exp2 (c.semis / 12.0);
        check (streamer.underruns() == 0 && d <= 1.0e-6f && rs.maxChannels > 0 && peak (rr.l) > 0.01f,
               "block " + juce::String (c.block) + " at +" + juce::String (c.semis, 0) + " semitones (" + juce::String (c.block * inc, 0)
                   + " frames per block, ring " + juce::String (DiskStreamer::kRingFrames) + "): no underrun, streamed == RAM",
               juce::String (streamer.underruns()) + " underruns, max diff " + juce::String (d, 9));
    }
}

void testExhaustionAndLifecycle (const TestLibrary& lib, bool quick)
{
    section ("Streaming: channel exhaustion");
    auto pair = loadPair (lib, "Synth A", streamingOptions (StreamingMode::always));
    if (! pair.ok) return;
    auto& ram = pair.ram;
    auto& st = pair.st;
    auto& streamer = (*st.instrument->streamer).getObject();
    streamer.waitUntilAllIdle (3000);
    streamer.resetStatistics();
    const auto roots = sampledRoots (*ram.instrument);

    streamer.setChannelLimitForTesting (4);
    {
        VoiceManager vm; vm.prepare (48000); vm.setSettings (defaultSettings()); vm.setNonRealtime (true);
        std::vector<Ev> evs;
        for (int i = 0; i < 8; ++i) evs.push_back ({ 0, on, roots[(size_t) i], 100 });
        auto r = renderSeq (vm, st.instrument.get(), evs, 48000);
        vm.resetImmediately();
        streamer.waitUntilAllIdle (3000);
        int voicesAfterPreload = 0;
        {
            VoiceManager vm2; vm2.prepare (48000); vm2.setSettings (defaultSettings()); vm2.setNonRealtime (true);
            for (int i = 0; i < 8; ++i) vm2.noteOn (st.instrument.get(), 0, roots[(size_t) i], 100);
            std::vector<float> l (512), rr (512);
            for (int b = 0; b < 30; ++b) { std::fill (l.begin(), l.end(), 0.0f); std::fill (rr.begin(), rr.end(), 0.0f); vm2.render (l.data(), rr.data(), 512, 0, 0); }
            voicesAfterPreload = vm2.activeVoiceCount();
        }
        check (streamer.channelsExhausted() >= 4 && r.maxChannels == 4 && allFinite (r),
               "more streamed voices than channels: counted, no crash", juce::String (streamer.channelsExhausted()) + " without a channel");
        check (voicesAfterPreload == 4, "voices without a channel play the resident part and stop at its end",
               juce::String (voicesAfterPreload) + " voices left after 15k samples");
    }
    streamer.setChannelLimitForTesting (0);
    {
        // A voice without a channel fades smoothly at the end of the resident part.
        const std::vector<Ev> evs { { 0, on, roots[3], 120 } };
        VoiceManager a, b;
        for (auto* vm : { &a, &b }) { vm->prepare (48000); vm->setSettings (defaultSettings()); vm->setNonRealtime (true); }
        auto rr = renderSeq (a, ram.instrument.get(), evs, 24000);
        auto rs = renderSeq (b, st.instrument.get(), evs, 24000);
        size_t lastSound = 0;
        for (size_t i = 0; i < rs.l.size(); ++i) if (! same (rs.l[i], 0.0f)) lastSound = i;
        check (maxStep (rs.l) <= maxStep (rr.l) * 1.05f + 1.0e-4f && lastSound < 4096 + 100 && lastSound > 2000,
               "resident-only voice: faded out at the end of the preload, no click", "silent after " + juce::String ((int) lastSound));
    }
    streamer.setChannelLimitForTesting (DiskStreamer::kNumChannels);
    streamer.waitUntilAllIdle (3000);

    section ("Streaming: kill, all sound off, prepare and reset give channels back");
    {
        VoiceManager vm; vm.prepare (48000); vm.setSettings (defaultSettings()); vm.setNonRealtime (true);
        std::vector<float> l (4096), r (4096);
        auto play = [&] { for (auto k : roots) vm.noteOn (st.instrument.get(), 0, k, 100); vm.render (l.data(), r.data(), 1024, 0, 0); };
        play();
        const int held = vm.streamingChannelsHeld();
        vm.killSlot (0);
        vm.render (l.data(), r.data(), 4096, 0, 0);
        streamer.waitUntilAllIdle (3000);
        const bool killed = vm.streamingChannelsHeld() == 0 && vm.activeVoiceCount() == 0;
        play(); vm.allSoundOff(); vm.render (l.data(), r.data(), 4096, 0, 0); streamer.waitUntilAllIdle (3000);
        const bool soundOff = vm.streamingChannelsHeld() == 0;
        play(); vm.prepare (44100); streamer.waitUntilAllIdle (3000);
        const bool prepared = vm.streamingChannelsHeld() == 0;
        play(); vm.resetImmediately(); streamer.waitUntilAllIdle (3000);
        const bool reset = vm.streamingChannelsHeld() == 0;
        play();
        bool destroyed = false;
        {
            // A plug-in instance destroyed while streaming: its channels are given back.
            VoiceManager temp; temp.prepare (48000); temp.setNonRealtime (true);
            for (auto k : roots) temp.noteOn (st.instrument.get(), 0, k, 100);
            temp.render (l.data(), r.data(), 512, 0, 0);
            destroyed = temp.streamingChannelsHeld() > 0;
        }
        vm.resetImmediately();
        destroyed = destroyed && streamer.waitUntilAllIdle (3000);
        int streamedRoots = 0;
        for (auto k : roots)
            for (auto& z : st.instrument->zones)
                if (z.rootNote == k && ! z.isRelease) { streamedRoots += st.instrument->samples[(size_t) z.sampleIndex].isStreamed(); break; }
        check (held == streamedRoots && held > 0 && killed && soundOff && prepared && reset && destroyed,
               "killSlot / allSoundOff / prepare / resetImmediately / destruction release every channel",
               juce::String (held) + " channels held while playing");
    }

    section ("Streaming: many start / stop cycles (realtime, streamer running)");
    {
        streamer.resetStatistics();
        VoiceManager vm; vm.prepare (48000); vm.setSettings (defaultSettings (32));
        juce::Random rnd (99);
        std::vector<float> l (2048), r (2048);
        bool finite = true;
        int maxStreams = 0;
        const int cycles = quick ? 3000 : 12000;
        for (int i = 0; i < cycles; ++i)
        {
            const int what = rnd.nextInt (100);
            const int key = 24 + rnd.nextInt (90);
            if (what < 45) vm.noteOn (st.instrument.get(), rnd.nextInt (3), key, 1 + rnd.nextInt (127));
            else if (what < 85) vm.noteOff (key);
            else if (what < 90) vm.setSustainPedal (rnd.nextBool());
            else if (what < 92) vm.allSoundOff();
            else if (what < 94) vm.killSlot (rnd.nextInt (3));
            else if (what < 95) vm.resetImmediately();
            else if (what < 97) { auto s = vm.getSettings(); s.polyphony = 1 + rnd.nextInt (64); vm.setSettings (s); }
            else vm.setNonRealtime (rnd.nextBool());
            const int n = 1 + rnd.nextInt (2048);
            std::fill (l.begin(), l.begin() + n, 0.0f); std::fill (r.begin(), r.begin() + n, 0.0f);
            vm.render (l.data(), r.data(), n, 0, 0);
            for (int k = 0; k < n; ++k) finite &= std::isfinite (l[(size_t) k]) && std::isfinite (r[(size_t) k]);
            maxStreams = juce::jmax (maxStreams, vm.streamingChannelsHeld());
        }
        vm.allSoundOff();
        for (int b = 0; b < 20; ++b) vm.render (l.data(), r.data(), 2048, 0, 0);
        const bool idle = streamer.waitUntilAllIdle (3000);
        int refsOk = 0;
        for (auto& s : st.instrument->samples) refsOk += s.stream == nullptr || s.stream->getReferenceCount() == 1;
        check (finite && idle && vm.activeVoiceCount() == 0 && vm.streamingChannelsHeld() == 0 && streamer.activeStreams() == 0
               && refsOk == (int) st.instrument->samples.size() && maxStreams > 0,
               juce::String (cycles) + " random events: no leak, every channel idle at the end",
               "peak " + juce::String (maxStreams) + " streams, " + juce::String (streamer.underruns()) + " underruns (renders faster than real time)");
    }

    section ("Streaming: two plug-in instances rendering at the same time");
    {
        // Synth C has no release samples: 71 voices per instance, well within the shared pool of channels.
        auto pairC = loadPair (lib, "Synth C", streamingOptions (StreamingMode::always));
        if (! pairC.ok) return;
        auto& ramC = pairC.ram;
        auto& stC = pairC.st;
        streamer.waitUntilAllIdle (3000);
        streamer.resetStatistics();
        std::vector<Ev> evs;
        for (int k = 30; k <= 100; ++k) { evs.push_back ({ k * 40, on, k, 100 }); evs.push_back ({ 30000 + k * 60, off, k, 0 }); }
        VoiceManager ref; ref.prepare (48000); ref.setSettings (defaultSettings()); ref.setNonRealtime (true);
        const auto expected = renderSeq (ref, ramC.instrument.get(), evs, 96000);
        Render results[2];
        std::thread threads[2];
        for (int t = 0; t < 2; ++t)
            threads[t] = std::thread ([&, t]
            {
                VoiceManager vm; vm.prepare (48000); vm.setSettings (defaultSettings()); vm.setNonRealtime (true);
                results[t] = renderSeq (vm, stC.instrument.get(), evs, 96000, {}, 5 + t);
            });
        for (auto& t : threads) t.join();
        const float d = juce::jmax (maxDiff (results[0], expected), maxDiff (results[1], expected));
        check (d <= 1.0e-6f && results[0].maxChannels > 64 && results[1].maxChannels > 64 && streamer.channelsExhausted() == 0 && streamer.underruns() == 0,
               "concurrent streamed renders == RAM render", "max diff " + juce::String (d, 9) + ", " + juce::String (results[0].maxChannels) + " + "
               + juce::String (results[1].maxChannels) + " streams");
    }
}

void testDamagedFiles (const juce::File& tmp, const DisplayNames& names)
{
    section ("Streaming: files missing or changed after loading");
    auto lib = tmp.getChildFile ("Fragile Library");
    WavSpec spec; spec.sampleRate = 44100; spec.bits = 24; spec.channels = 1;
    writeInstrument (lib.getChildFile ("Cat").getChildFile ("Fragile"), "Fragile", spec, 48, 72, 12, 7);
    auto model = LibraryScanner::scan (lib, names);
    if (model.instruments.size() != 1) { check (false, "fragile instrument scanned"); return; }
    auto st = load (model.instruments[0], lib, streamingOptions (StreamingMode::always));
    if (st.instrument == nullptr || st.instrument->streamedSampleCount() != 3) { check (false, "fragile instrument streamed"); return; }
    auto& streamer = (*st.instrument->streamer).getObject();
    streamer.waitUntilAllIdle (3000);
    streamer.resetStatistics();

    lib.getChildFile (st.instrument->samples[0].relativePath).deleteFile();
    auto truncated = lib.getChildFile (st.instrument->samples[1].relativePath);
    {
        juce::MemoryBlock mbk; truncated.loadFileAsData (mbk);
        truncated.replaceWithData (mbk.getData(), mbk.getSize() / 2);
    }
    const int roots[] = { st.instrument->zones[0].rootNote, st.instrument->zones[1].rootNote, st.instrument->zones[2].rootNote };
    for (bool offline : { false, true })
    {
        VoiceManager vm; vm.prepare (44100); vm.setSettings (defaultSettings()); vm.setNonRealtime (offline);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const auto r = renderSeq (vm, st.instrument.get(), { { 0, on, roots[0], 100 }, { 0, on, roots[1], 100 }, { 0, on, roots[2], 100 } }, 44100 * 2,
                                  {}, 0, offline ? 0 : 3);
        const auto ms = juce::Time::getMillisecondCounterHiRes() - t0;
        // The intact file keeps playing to the end; the two damaged ones fade out after their resident part.
        // Offline, the intact file must also play to its end (realtime: it depends on the machine's timing, not checked).
        const bool othersPlay = ! offline || peak (r.l, 44100, 44100 * 2) > 0.001f;
        check (allFinite (r) && streamer.readErrors() >= 2 && streamer.underruns() >= 2 && othersPlay && ms < 2500 && vm.activeVoiceCount() == (offline ? 1 : juce::jmin (1, vm.activeVoiceCount())),
               juce::String (offline ? "offline: deleted and truncated files fade out, the intact one plays to its end"
                                     : "realtime: deleted and truncated files fade out, no crash"),
               juce::String (streamer.readErrors()) + " read errors, " + juce::String (streamer.underruns()) + " underruns, " + juce::String (ms, 0) + " ms");
        streamer.waitUntilAllIdle (3000);
        streamer.resetStatistics();
    }
}

// The library vanished after the scan (as when another test process deletes the temporary folder): every test that
// loads 'Synth A' / 'Synth C' must report a failure, not dereference a null instrument or an empty streamer (SEGV).
void testVanishedLibrary (const TestLibrary& lib, const juce::File& tmp)
{
    section ("Streaming tests: library deleted after the scan");
    TestLibrary gone = lib;
    gone.root = tmp.getChildFile ("Deleted Library");   // never written: every file of the scanned model is missing
    gone.root.deleteRecursively();
    int reported = 0;
    {
        ExpectedFailures expected;
        testRealtimeUnderrun (gone);
        testRealtimeLargeBlocks (gone);
        testExhaustionAndLifecycle (gone, true);
        reported = expected.count();
    }
    check (reported >= 3, "realtime underrun, large blocks and exhaustion tests report the missing files instead of crashing",
           juce::String (reported) + " failure(s) reported");
}

void testRealLibrary (const juce::File& root, bool quick)
{
    section ("Streaming with the real library (" + root.getFullPathName() + ")");
    DisplayNames names; names.loadBuiltIn(); names.loadOverrides (root);
    const auto model = LibraryScanner::scan (root, names);
    if (model.instruments.empty()) { check (false, "real library scanned"); return; }
    const auto order = model.browseOrder();
    std::vector<int> picks { order.front() };
    if (! quick && order.size() > 1) picks.push_back (order[order.size() / 2]);
    for (auto index : picks)
    {
        const auto& e = model.instruments[(size_t) index];
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        auto ram = load (e, root, streamingOptions (StreamingMode::off));
        const auto t1 = juce::Time::getMillisecondCounterHiRes();
        auto st = load (e, root, streamingOptions (StreamingMode::always));
        const auto t2 = juce::Time::getMillisecondCounterHiRes();
        if (ram.instrument == nullptr || st.instrument == nullptr) { check (false, "load " + e.id, ram.error + st.error); continue; }
        check (st.instrument->streamedSampleCount() > 0, e.id + ": RAM vs streamed (preload 4096 frames)",
               mb (ram.instrument->memoryBytes()) + " resident vs " + mb (st.instrument->memoryBytes()) + " streamed ("
               + juce::String (st.instrument->streamedSampleCount()) + "/" + juce::String ((int) st.instrument->samples.size()) + " samples streamed), load "
               + juce::String (t1 - t0, 0) + " / " + juce::String (t2 - t1, 0) + " ms");

        const auto roots = sampledRoots (*ram.instrument);
        std::vector<Ev> evs { { 0, pedal, 1, 0 } };
        for (size_t i = 0; i < roots.size(); i += juce::jmax<size_t> (1, roots.size() / 12)) evs.push_back ({ (int) i * 900, on, roots[i], 100 });
        for (int k = 36; k <= 96; k += 2) { evs.push_back ({ 48000 + k * 30, on, k, 70 + k % 50 }); evs.push_back ({ 60000 + k * 30, off, k, 0 }); }
        evs.push_back ({ 48000 * 4, pedal, 0, 0 });
        compareRenders (e.id + ": phrase, chord, pedal", *ram.instrument, *st.instrument, 48000, evs, 48000 * 6);
        compareRenders (e.id + ": bend 0 -> +24", *ram.instrument, *st.instrument, 44100, evs, 44100 * 3,
                        [] (int pos) { return juce::jlimit (0.0f, 24.0f, (float) pos / 44100.0f * 12.0f); }, 128, 42);
    }
}
}

void runStreamingTests (const juce::File& libraryRoot, bool quick)
{
    auto tmp = testTempFolder().getChildFile ("swellkeys-streaming-test");
    tmp.deleteRecursively();

    // A small library: 16-bit stereo 48 kHz with release samples, a looped and a short sample; 24-bit mono 44.1 kHz
    // in a unicode folder; 32-bit float stereo 44.1 kHz.
    TestLibrary lib;
    lib.root = tmp.getChildFile ("Library");
    {
        auto a = lib.root.getChildFile ("Synths").getChildFile ("Synth A");
        WavSpec s16; s16.sampleRate = 48000; s16.bits = 16; s16.channels = 2;
        writeInstrument (a, "Synth A", s16, 36, 96, 6, 1);
        WavSpec rel = s16; rel.seconds = 0.6;
        for (int root : { 48, 72 }) { rel.root = root; writeWav (a.getChildFile ("Synth A_" + noteName (root) + "_rel.wav"), rel, 500 + root); }
        WavSpec looped = s16; looped.root = 99; looped.loop = true; looped.seconds = 2.0;
        writeWav (a.getChildFile ("Synth A_" + noteName (99) + ".wav"), looped, 3);
        WavSpec shortOne = s16; shortOne.root = 102; shortOne.seconds = 0.1; shortOne.leadingSilence = 100;
        writeWav (a.getChildFile ("Synth A_" + noteName (102) + ".wav"), shortOne, 4);

        WavSpec s24; s24.sampleRate = 44100; s24.bits = 24; s24.channels = 1;
        writeInstrument (lib.root.getChildFile ("Électrique ✦ 音").getChildFile ("Synth B"), "Synth B ✦", s24, 40, 88, 8, 2);
        WavSpec f32; f32.sampleRate = 44100; f32.bits = 32; f32.channels = 2;
        writeInstrument (lib.root.getChildFile ("Synths").getChildFile ("Synth C"), "Synth C", f32, 38, 98, 10, 3);
    }
    DisplayNames names; names.loadBuiltIn();
    lib.model = LibraryScanner::scan (lib.root, names);
    int releases = 0, loops = 0;
    for (auto& i : lib.model.instruments) for (auto& s : i.samples) { releases += s.isRelease; loops += s.info.hasLoop; }
    section ("Streaming: synthetic library");
    check (lib.model.instruments.size() == 3 && releases == 2 && loops == 1 && lib.model.problems.isEmpty(),
           "synthetic WAV files scanned (16 / 24 / 32-bit float, mono / stereo, 44.1 / 48 kHz, unicode folder)",
           juce::String ((int) lib.model.instruments.size()) + " instruments, " + juce::String (lib.model.totalSamples) + " samples");

    if (lib.model.instruments.size() == 3)
    {
        testLoaderDecisions (lib);
        testExactness (lib, quick);
        testRealtimeUnderrun (lib);
        testRealtimeLargeBlocks (lib);
        testExhaustionAndLifecycle (lib, quick);
        testVanishedLibrary (lib, tmp);
    }
    testDamagedFiles (tmp, names);
    tmp.deleteRecursively();

    if (libraryRoot.isDirectory())
        testRealLibrary (libraryRoot, quick);
}
