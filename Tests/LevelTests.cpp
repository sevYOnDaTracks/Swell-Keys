// Swell Keys - output level tests: loudness matching between instruments and headroom when a pianist plays loud
// (chords, clusters, pedalled arpeggios), dry and with the light default effects; the chord-peak estimator of the
// loader on synthetic instruments; the output safety limiter.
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

struct Peaks
{
    float chord = 0, cluster = 0, arpeggio = 0, single = 0;   // linear
    float worst() const { return std::max ({ chord, cluster, arpeggio }); }
};

struct InstrumentLevels
{
    juce::String id, error;
    float levelGainDb = 0;
    float loudnessDb = -150, estimatedPeakDb = -150;   // the loader's matched loudness and loud-playing peak estimate
    float headroomCutDb = 0;                          // what the loud-playing estimate took from the loudness match
    double estimateMs = 0;                            // estimateLoudPlayingPeakDb on the loaded instrument
    float attackRmsDb = -200;   // single C4 at velocity 127, 400 ms from its onset, after the level gain (dry)
    Peaks dry, fx;
    juce::int64 limitedSamples = -1;            // samples the output limiter reduced during the scenarios (0 expected)
    float extremeLimited = 0, extremeOpen = 0;   // 20 notes ff, master +6 dB, effects on: with / without the limiter
    float glissando = 0, cluster12 = 0;          // gestures outside the estimate, dry, limiter off (linear)
    // The estimated gestures (two-hand chord on C2, ten-key cluster on C4: exactly two of the estimator's gestures)
    // rendered dry, limiter off, at 48 kHz (the estimator's rate) and at other host rates (Hermite interpolation).
    struct AtRate { double rate; float chord, cluster; };
    std::vector<AtRate> rates;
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

// Plays the four scenarios one after the other, each followed by enough silence for the voices and the effect tails
// to die away (all sound off at the end of the scenario window).
Peaks playScenarios (SwellKeysProcessor& p, float* rmsDb)
{
    Peaks pk;
    const int window = 3 * kSr, gap = 4 * kSr;
    auto run = [&] (const Events& ev, float& peak, float* rms)
    {
        auto events = ev;
        events.push_back ({ window, juce::MidiMessage::controllerEvent (1, 64, 0) });
        events.push_back ({ window, juce::MidiMessage::allSoundOff (1) });
        const auto out = renderProc (p, events, window + gap);
        peak = allFinite (out) ? peakOf (out, 0, (size_t) window) : 1.0e9f;
        if (rms != nullptr)
        {
            size_t onset = 0;
            while (onset < out.size() && std::abs (out.l[onset]) + std::abs (out.r[onset]) < 1.0e-6f) ++onset;
            double e = 0;
            const size_t n = (size_t) (0.4 * kSr);
            for (size_t i = onset; i < std::min (out.size(), onset + n); ++i) e += (double) out.l[i] * out.l[i] + (double) out.r[i] * out.r[i];
            *rms = (float) (10.0 * std::log10 (e / (2.0 * (double) n) + 1e-30));
        }
    };
    run (twoHandChord(), pk.chord, nullptr);
    run (middleCluster(), pk.cluster, nullptr);
    run (pedalArpeggio(), pk.arpeggio, nullptr);
    run (singleNote(), pk.single, rmsDb);
    return pk;
}

// One processor on the instrument preset of 'id' (default parameters, its light effects): effects switched off before
// any audio (bit-exact dry), the dry scenarios, then the effects back to the preset's values and the same scenarios.
InstrumentLevels measureInstrument (const juce::String& id)
{
    InstrumentLevels L;
    L.id = id;
    SwellKeysProcessor p;
    p.setNonRealtime (true);   // offline: a streamed sample never fades out on late disk data
    p.setPlayConfigDetails (0, 2, kSr, 512);
    p.prepareToPlay (kSr, 512);
    waitUntil ([&] { return p.getLibrary().hasScanned(); }, 60000);
    p.loadPreset ("inst:" + id, false);
    if (! waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == id; }, 120000)) { L.error = "not loaded"; return L; }
    if (auto inst = p.getLoadedInstrument()) { L.levelGainDb = inst->levelGainDb; L.loudnessDb = inst->loudnessDb; L.estimatedPeakDb = inst->loudPlayingPeakDb; L.headroomCutDb = inst->headroomCutDb;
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
    const float revOn = param (p, params::id::revOn), dlyOn = param (p, params::id::dlyOn);
    if (revOn < 0.5f && dlyOn < 0.5f) L.error = "the instrument preset has no effect on";
    setParam (p, params::id::revOn, 0.0f);
    setParam (p, params::id::dlyOn, 0.0f);
    renderProc (p, {}, 512);   // the audio thread takes the instrument
    L.dry = playScenarios (p, &L.attackRmsDb);
    setParam (p, params::id::revOn, revOn);
    setParam (p, params::id::dlyOn, dlyOn);
    renderProc (p, {}, kSr / 2);   // the effects wake up (20 ms fade-in)
    L.fx = playScenarios (p, nullptr);
    L.limitedSamples = p.getLimitedSampleCount();

    // Dry, limiter off (raw instrument level): the gestures outside the estimate, then the estimated ones at several
    // host rates (the estimator always renders at 48 kHz with linear interpolation).
    setParam (p, params::id::revOn, 0.0f);
    setParam (p, params::id::dlyOn, 0.0f);
    p.setOutputLimiterEnabled (false);
    renderProc (p, {}, kSr / 2);
    auto rawPeak = [&] (const Events& ev, double rate)
    {
        auto events = ev;
        const int window = (int) (3 * rate);
        events.push_back ({ window, juce::MidiMessage::allSoundOff (1) });
        const auto out = renderProc (p, events, window + (int) rate);
        return allFinite (out) ? peakOf (out, 0, (size_t) window) : 1.0e9f;
    };
    L.glissando = rawPeak (glissando(), kSr);
    L.cluster12 = rawPeak (twelveKeyCluster(), kSr);
    for (double rate : { 48000.0, 44100.0, 96000.0 })
    {
        p.releaseResources();
        p.setPlayConfigDetails (0, 2, rate, 512);
        p.prepareToPlay (rate, 512);
        renderProc (p, {}, 512);
        L.rates.push_back ({ rate, rawPeak (atRate (twoHandChord(), rate), rate), rawPeak (atRate (middleCluster(), rate), rate) });
    }
    p.releaseResources();
    p.setPlayConfigDetails (0, 2, kSr, 512);
    p.prepareToPlay (kSr, 512);
    p.setOutputLimiterEnabled (true);
    setParam (p, params::id::revOn, revOn);
    setParam (p, params::id::dlyOn, dlyOn);
    renderProc (p, {}, kSr / 2);

    // Extreme case for the safety limiter: 20 notes fortissimo, master volume at its maximum (+6 dB).
    setParam (p, params::id::masterVolume, 6.0f);
    renderProc (p, {}, kSr / 2);   // master volume ramp
    const auto limited = renderProc (p, twentyNotes(), 7 * kSr);
    p.setOutputLimiterEnabled (false);
    const auto open = renderProc (p, twentyNotes(), 7 * kSr);
    p.setOutputLimiterEnabled (true);
    L.extremeLimited = allFinite (limited) ? peakOf (limited) : 1.0e9f;
    L.extremeOpen = allFinite (open) ? peakOf (open) : 1.0e9f;
    return L;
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
    check (worst < juce::Decibels::decibelsToGain (-1.5f) && std::abs (mallet->loudPlayingPeakDb - now.maxLoudPlayingPeakDb) < 0.01f,
           "impulsive instrument, new calibration: cluster / chord / pedalled arpeggio no longer clip",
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
void testOutputLimiter()
{
    section ("Output safety limiter");
    using fx::OutputLimiter;
    const float ceiling = juce::Decibels::decibelsToGain (OutputLimiter::kCeilingDb);
    juce::Random rnd (11);
    const int n = 4 * kSr;

    // Below the ceiling: bit-exact, whatever the block size (noise peaking at -0.31 dBFS, and quiet passages).
    {
        Stereo in ((size_t) n);
        const float amp = juce::Decibels::decibelsToGain (-0.31f);
        for (int i = 0; i < n; ++i) { in.l[(size_t) i] = amp * (rnd.nextFloat() * 2 - 1); in.r[(size_t) i] = amp * (rnd.nextFloat() * 2 - 1); }
        in.l[1000] = amp; in.r[2000] = -amp;
        auto out = in;
        OutputLimiter lim; lim.prepare (kSr);
        int limited = 0;
        for (int pos = 0; pos < n;)
        {
            const int b = juce::jmin (n - pos, 1 + rnd.nextInt (1024));
            limited += lim.process (out.l.data() + pos, out.r.data() + pos, b);
            pos += b;
        }
        check (limited == 0 && out.l == in.l && out.r == in.r, "below the ceiling: bit-exact (random block sizes)");
    }
    // Extreme: a sine at +8 dBFS for 1 s, then -10 dBFS: never above the ceiling, smooth release, then bit-exact again.
    {
        Stereo in ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const float a = i < kSr ? juce::Decibels::decibelsToGain (8.0f) : juce::Decibels::decibelsToGain (-10.0f);
            in.l[(size_t) i] = a * (float) std::sin (0.05 * i);
            in.r[(size_t) i] = a * (float) std::sin (0.05 * i + 1.0);
        }
        auto out = in;
        OutputLimiter lim; lim.prepare (kSr);
        std::vector<float> gains;
        for (int pos = 0; pos < n; pos += 100)
        {
            lim.process (out.l.data() + pos, out.r.data() + pos, juce::jmin (100, n - pos));
            gains.push_back (lim.getGain());
        }
        float maxRise = 0;   // release: largest gain increase per 100 samples
        for (size_t i = 1; i < gains.size(); ++i) maxRise = std::max (maxRise, gains[i] - gains[i - 1]);
        const float pk = peakOf (out);
        const bool exactAgain = std::equal (out.l.begin() + 3 * kSr, out.l.end(), in.l.begin() + 3 * kSr) && std::equal (out.r.begin() + 3 * kSr, out.r.end(), in.r.begin() + 3 * kSr);
        bool sameRatio = true;   // linked stereo: both channels get the same gain
        for (int i = 0; i < kSr; ++i)
            if (std::abs (in.l[(size_t) i]) > 0.1f && std::abs (in.r[(size_t) i]) > 0.1f)
                sameRatio &= std::abs (out.l[(size_t) i] / in.l[(size_t) i] - out.r[(size_t) i] / in.r[(size_t) i]) < 1.0e-5f;
        check (pk <= ceiling * (1.0f + 1.0e-6f) && peakOf (in) > 2.0f, "+8 dBFS sine: output never above the ceiling (-0.3 dBFS)",
               "in " + juce::String (db (peakOf (in)), 1) + " dBFS -> out " + juce::String (db (pk), 2) + " dBFS");
        check (sameRatio, "both channels share the gain (the stereo image does not move)");
        check (maxRise < 0.02f && exactAgain && same (lim.getGain(), 1.0f), "smooth release back to unity, then bit-exact again",
               "largest gain rise per 100 samples " + juce::String (maxRise, 4));
    }
    // Rounding: the gain applied must keep the rounded product at or below the ceiling. Computing it as 1 - (1 - c / a)
    // overshot by an ulp or two (0.96605104 for a ceiling of 0.96605086), and a sample less than 0.0001 dB above
    // the ceiling was not limited at all (its reduction snapped back to unity). Every float just above the ceiling,
    // then random levels up to +24 dBFS, from an idle limiter and in the middle of a release.
    {
        int over = 0, tested = 0;
        float worstOut = 0.0f;
        auto probe = [&] (OutputLimiter& lim, float a, float b)
        {
            float l = a, r = b;
            lim.process (&l, &r, 1);
            ++tested;
            const float out = std::max (std::abs (l), std::abs (r));
            worstOut = std::max (worstOut, out);
            over += out > ceiling;
        };
        float a = ceiling;
        for (int k = 0; k < 2000; ++k)
        {
            a = std::nextafter (a, 2.0f);
            OutputLimiter idle; idle.prepare (kSr);
            probe (idle, a, -a * 0.5f);
            OutputLimiter idleMono; idleMono.prepare (kSr);
            float m = -a;
            idleMono.process (&m, nullptr, 1);
            ++tested;
            over += std::abs (m) > ceiling;
        }
        juce::Random rr (5);
        OutputLimiter running; running.prepare (kSr);
        for (int k = 0; k < 200000; ++k)
        {
            OutputLimiter idle; idle.prepare (kSr);
            const float v = ceiling * juce::Decibels::decibelsToGain (rr.nextFloat() * 24.3f);
            probe (idle, v, rr.nextFloat() * v);
            probe (running, rr.nextBool() ? v : -v, rr.nextFloat() * v);   // release in progress, new overs
        }
        check (over == 0, "rounding: no finite sample ends above the ceiling, even by one ulp",
               juce::String (over) + " over of " + juce::String (tested) + "; highest output " + juce::String (worstOut, 8) + " for a ceiling of "
                   + juce::String (ceiling, 8));
        check (standaloneLimiterPeak (8.0f) <= ceiling, "OutputLimiter.h compiles on its own (first include of its translation unit)");
    }
    // Zero latency, mono, non-finite input never sticks.
    {
        std::vector<float> m (1000, 0.0f);
        m[100] = 3.0f;
        OutputLimiter lim; lim.prepare (kSr);
        lim.process (m.data(), nullptr, 1000);
        check (std::abs (m[100] - ceiling) < 1.0e-6f && m[99] == 0.0f, "mono, no latency: the over sample is held at the ceiling where it was");
        std::vector<float> l (512, 0.1f), r (512, 0.1f);
        l[10] = std::numeric_limits<float>::infinity(); r[20] = std::numeric_limits<float>::quiet_NaN();
        lim.reset();
        lim.process (l.data(), r.data(), 512);
        check (same (lim.getGain(), 1.0f) && same (l[100], 0.1f), "non-finite input does not leave the gain stuck (the processor clears such blocks)");
    }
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
    section ("Output level with the real library: loud chords, clusters and pedalled arpeggios (velocity 127)");
    paths::setLibraryRootOverride (libraryRoot);
    juce::StringArray ids;
    {
        SwellKeysProcessor p;
        waitUntil ([&] { return p.getLibrary().hasScanned(); }, 60000);
        auto m = p.getLibrary().model();
        const int step = quick ? 6 : 1;   // quick: one instrument in six
        for (size_t i = 0; i < m->instruments.size(); i += (size_t) step) ids.add (m->instruments[i].id);
    }
    check (! ids.isEmpty(), "real library: instruments found", juce::String (ids.size()));

    const float limit = juce::Decibels::decibelsToGain (-1.0f);
    std::vector<InstrumentLevels> all;
    juce::String table;
    table << "    " << juce::String ("instrument").paddedRight (' ', 30) << "  gain   cut   RMS  loud   est |  dry: chord cluster arpeg single |  fx: chord cluster arpeg single\n";
    for (auto& id : ids)
    {
        auto L = measureInstrument (id);
        table << "    " << id.paddedRight (' ', 30) << dbs (L.levelGainDb) << dbs (L.headroomCutDb) << dbs (L.attackRmsDb) << dbs (L.loudnessDb) << dbs (L.estimatedPeakDb) << "  |    "
              << dbs (db (L.dry.chord)) << dbs (db (L.dry.cluster), 8) << dbs (db (L.dry.arpeggio)) << dbs (db (L.dry.single), 7) << "  |    "
              << dbs (db (L.fx.chord)) << dbs (db (L.fx.cluster), 8) << dbs (db (L.fx.arpeggio)) << dbs (db (L.fx.single), 7)
              << (L.error.isNotEmpty() ? "   ERROR " + L.error : juce::String()) << "\n";
        all.push_back (L);
    }
    std::cout << table;
    double slowest = 0, totalMs = 0;
    for (auto& L : all) { slowest = std::max (slowest, L.estimateMs); totalMs += L.estimateMs; }
    check (slowest < 250.0, "loud-playing estimate: cheap and reproducible at load time",
           "slowest " + juce::String (slowest, 1) + " ms, mean " + juce::String (totalMs / (double) juce::jmax (1, (int) all.size()), 1) + " ms per instrument");

    int clipping = 0;
    juce::String worstId;
    float worst = 0;
    for (auto& L : all)
    {
        const float w = std::max (L.dry.worst(), L.fx.worst());
        if (L.error.isNotEmpty() || w >= limit) ++clipping;
        if (w > worst) { worst = w; worstId = L.id; }
        check (L.error.isEmpty() && L.dry.worst() < limit && L.fx.worst() < limit,
               "headroom: " + L.id + " - chord / cluster / pedalled arpeggio below -1 dBFS, dry and with its light effects",
               L.error.isNotEmpty() ? L.error
                                    : "dry " + juce::String (db (L.dry.chord), 1) + " / " + juce::String (db (L.dry.cluster), 1) + " / "
                                          + juce::String (db (L.dry.arpeggio), 1) + " dBFS, effects " + juce::String (db (L.fx.chord), 1) + " / "
                                          + juce::String (db (L.fx.cluster), 1) + " / " + juce::String (db (L.fx.arpeggio), 1) + " dBFS");
    }
    {
        juce::int64 limited = 0;
        float worstLimited = 0, quietestOpen = 1.0e9f, loudestOpen = 0;
        int helped = 0;
        for (auto& L : all)
        {
            limited += L.limitedSamples < 0 ? 1 : L.limitedSamples;
            worstLimited = std::max (worstLimited, L.extremeLimited);
            quietestOpen = std::min (quietestOpen, L.extremeOpen);
            loudestOpen = std::max (loudestOpen, L.extremeOpen);
            helped += L.extremeOpen > 1.0f;
        }
        const float ceiling = juce::Decibels::decibelsToGain (fx::OutputLimiter::kCeilingDb);
        check (limited == 0, "the output limiter never acts in the scenarios above (they are the instrument levels, not the limiter)",
               juce::String (limited) + " samples limited");
        check (worstLimited <= ceiling * (1.0f + 1.0e-6f), "extreme case (20 notes ff, master +6 dB, effects on): output never above -0.3 dBFS",
               "with the limiter " + juce::String (db (worstLimited), 2) + " dBFS at most; without it " + juce::String (db (quietestOpen), 1) + " .. "
                   + juce::String (db (loudestOpen), 1) + " dBFS, " + juce::String (helped) + " of " + juce::String ((int) all.size()) + " instruments above 0 dBFS");
    }
    // Gestures outside the estimate: no -2 dBFS promise there, but no clipping either (limiter off).
    {
        float worstOut = 0;
        juce::String worstOutId, over2;
        int above2 = 0;
        for (auto& L : all)
        {
            const float w = std::max (L.glissando, L.cluster12);
            if (w > worstOut) { worstOut = w; worstOutId = L.id; }
            if (db (w) > LoadOptions().maxLoudPlayingPeakDb) { ++above2; over2 << " " << L.id.fromLastOccurrenceOf ("/", false, false) << " " << juce::String (db (w), 2); }
        }
        check (worstOut < 1.0f, "gestures outside the estimate (20-key glissando at 30 ms, 12-key cluster), dry, limiter off: below 0 dBFS",
               "loudest " + worstOutId + " " + juce::String (db (worstOut), 2) + " dBFS; " + juce::String (above2) + " of " + juce::String ((int) all.size())
                   + " instrument(s) above " + juce::String (LoadOptions().maxLoudPlayingPeakDb, 1) + " dBFS:" + over2);
    }
    // The estimator against the engine on the same two gestures at 48 kHz (its rate), dry, limiter off.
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
    // The estimator renders at 48 kHz with linear interpolation; the engine plays at the host rate with Hermite
    // interpolation. Two of the estimated gestures (the chord on C2, the cluster on C4) rendered by the engine at
    // 44.1, 48 and 96 kHz: same peak within 0.15 dB of the 48 kHz render, and never above the headroom target + 0.15 dB.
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
        check (complete && ! all.empty() && worstShift <= 0.15f && loudest <= LoadOptions().maxLoudPlayingPeakDb + 0.15f,
               "host rate: the estimated chord and cluster peak the same at 44.1, 48 and 96 kHz (estimate at 48 kHz, linear; engine Hermite)",
               "largest shift from 48 kHz " + juce::String (worstShift, 2) + " dB (" + worstShiftId + "), loudest " + juce::String (loudest, 2) + " dBFS (" + loudestAt + ")");
    }
    {
        int capped = 0;
        float smallest = 1.0e9f;
        juce::String smallestId;
        for (auto& L : all)
            if (L.error.isEmpty() && L.headroomCutDb > 0.0f) { ++capped; if (L.headroomCutDb < smallest) { smallest = L.headroomCutDb; smallestId = L.id; } }
        std::cout << "    capped by the loud-playing estimate: " << capped << " of " << all.size() << " instrument(s)"
                  << (capped > 0 ? ", least " + smallestId + " " + juce::String (smallest, 2) + " dB" : juce::String()) << "\n";
    }
    // Loudness matching: the loader's matched loudness (median attack RMS of the middle notes after the level gain),
    // and without the headroom cap (what the loudness match alone would give); the single C4 measured in the render.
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
        if (L.error.isEmpty()) { matched.push_back (L.loudnessDb); uncapped.push_back (L.loudnessDb + L.headroomCutDb); single.push_back (L.attackRmsDb); }
    if (! matched.empty())
    {
        const auto m = spreadOf (matched), u = spreadOf (uncapped), sn = spreadOf (single);
        std::cout << "    matched loudness without the headroom cap: " << describe (u) << "\n"
                  << "    matched loudness with it:                  " << describe (m) << "\n"
                  << "    single C4 attack RMS (render):             " << describe (sn) << "\n";
        check (std::get<0> (m) < 12.0f, "loudness matching: matched loudness of every instrument within 12 dB (headroom first, then loudness)", describe (m));
        int atTargetOrCap = 0;
        for (auto& L : all)
            atTargetOrCap += L.error.isEmpty() && (L.headroomCutDb <= 0.0f || std::abs (L.estimatedPeakDb - LoadOptions().maxLoudPlayingPeakDb) < 0.05f);
        check (atTargetOrCap == (int) matched.size(), "every capped instrument is exactly at the headroom limit (as loud as it can be without clipping)",
               juce::String (atTargetOrCap) + " of " + juce::String ((int) matched.size()));
    }
    testRealLibraryStreamedEstimate (ids);
    std::cout << "    loudest scenario: " << worstId << " at " << juce::String (db (worst), 1) << " dBFS; " << clipping << " instrument(s) at or above -1 dBFS\n";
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
