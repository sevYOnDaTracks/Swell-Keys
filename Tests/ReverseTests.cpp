// Swell Keys - phase 5 (Reverse) integration tests, owned by the scaffold. Documentation/PHASE5_DESIGN.md §8, R1-R6:
// the reverse parameters (ids, version hint, defaults), old projects and presets coming back with every reverse feature
// off, the effect chain order and its bit-exact bypass, latency and tail unchanged by default, and the request of a
// reverse-resident version of a streamed instrument. The owner's Delay / Reverb defaults must stay what they are.
// Synthetic WAV files are written to a temporary folder; the real library is never written.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "Engine/Effects/EffectsChain.h"
#include "Engine/Effects/OutputLimiter.h"
#include "Engine/ReverseEngine/ReverseTypes.h"
#include "Library/LibraryIndexer/LibraryIndex.h"
#include "Utilities/AppPaths.h"
#include "TestCommon.h"
#include <cstring>

using namespace swellkeys;

namespace
{
// Package A (Sample Reverse) makes the loader honour LoadOptions::reverseResidentSeconds (set to true by package A).
constexpr bool kLoaderHonoursReverseResidency = true;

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

// Steady sine (constant level: continuity across an instrument swap is measurable).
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
        const auto v = 0.3f * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / 48000.0);
        b.setSample (0, i, v); b.setSample (1, i, v);
    }
    return writer->writeFromAudioSampleBuffer (b, 0, n);
}

void setParam (SwellKeysProcessor& p, const char* id, float realValue)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (realValue));
}

float param (SwellKeysProcessor& p, const char* id) { return p.apvts.getRawParameterValue (id)->load(); }

juce::RangedAudioParameter* ranged (SwellKeysProcessor& p, const char* id)
{
    return dynamic_cast<juce::RangedAudioParameter*> (p.apvts.getParameter (id));
}

bool allReverseAtDefault (SwellKeysProcessor& p, juce::String* firstDifferent = nullptr)
{
    for (auto* id : params::reverseIds)
    {
        auto* prm = ranged (p, id);
        if (prm == nullptr || std::abs (prm->getValue() - prm->getDefaultValue()) > 1.0e-6f)
        {
            if (firstDifferent != nullptr) *firstDifferent = id;
            return false;
        }
    }
    return true;
}

void changeEveryReverseParameter (SwellKeysProcessor& p)
{
    setParam (p, params::id::rvsMode, (float) reverse::Mode::pingPong);
    setParam (p, params::id::rvsStart, 20.0f);
    setParam (p, params::id::rvsEnd, 70.0f);
    setParam (p, params::id::rvsLength, 1.0f);
    setParam (p, params::id::rvsSync, 1.0f);
    setParam (p, params::id::rvsDivision, 1.0f);
    setParam (p, params::id::rvsFadeIn, 300.0f);
    setParam (p, params::id::rvsFadeOut, 300.0f);
    setParam (p, params::id::rvsLoop, 1.0f);
    setParam (p, params::id::rvsXfade, 100.0f);
    setParam (p, params::id::rvsMix, 40.0f);
    setParam (p, params::id::rfxOn, 1.0f);
    setParam (p, params::id::rfxDivision, 5.0f);
    setParam (p, params::id::rfxSync, 0.0f);
    setParam (p, params::id::rfxFreeMs, 1200.0f);
    setParam (p, params::id::rfxContinuous, 1.0f);
    setParam (p, params::id::rfxFadeIn, 0.0f);
    setParam (p, params::id::rfxFadeOut, 1.0f);
    setParam (p, params::id::rfxXfade, 30.0f);
    setParam (p, params::id::rfxMix, 90.0f);
    setParam (p, params::id::rfxAlign, 1.0f);
    setParam (p, params::id::rrvOn, 1.0f);
    setParam (p, params::id::rrvMix, 80.0f);
    setParam (p, params::id::rrvLength, 5.0f);
    setParam (p, params::id::rrvSync, 1.0f);
    setParam (p, params::id::rrvDivision, 4.0f);
    setParam (p, params::id::rrvPredelay, 200.0f);
    setParam (p, params::id::rrvTone, 10.0f);
    setParam (p, params::id::rrvFade, 90.0f);
}

bool isReverseId (const juce::String& id)
{
    for (auto* r : params::reverseIds) if (id == r) return true;
    return false;
}

// A project state as an older build wrote it: without the reverse parameters (and optionally without the effect
// switches, as before the effects existed), its preset snapshot without them too.
juce::MemoryBlock stripState (const juce::MemoryBlock& state, bool alsoEffectSwitches)
{
    auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
    juce::MemoryBlock out;
    if (xml == nullptr) return out;
    auto tree = juce::ValueTree::fromXml (*xml);
    for (int i = tree.getNumChildren(); --i >= 0;)
    {
        const auto id = tree.getChild (i).getProperty ("id").toString();
        if (isReverseId (id) || (alsoEffectSwitches && (id == params::id::revOn || id == params::id::dlyOn)))
            tree.removeChild (i, nullptr);
    }
    auto snapshot = juce::JSON::parse (tree.getProperty ("presetSnapshot").toString());
    if (auto* o = snapshot.getDynamicObject())
    {
        for (auto* r : params::reverseIds) o->removeProperty (r);
        tree.setProperty ("presetSnapshot", juce::JSON::toString (snapshot, true), nullptr);
    }
    if (auto x = tree.createXml()) juce::AudioProcessor::copyXmlToBinary (*x, out);
    return out;
}

struct Stereo
{
    std::vector<float> l, r;
};

Stereo render (SwellKeysProcessor& p, std::vector<std::pair<int, juce::MidiMessage>> events, int total, int block = 512)
{
    Stereo out;
    out.l.resize ((size_t) total);
    out.r.resize ((size_t) total);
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

double rms (const std::vector<float>& v, size_t from, size_t to)
{
    double e = 0.0;
    to = juce::jmin (to, v.size());
    for (size_t i = from; i < to; ++i) e += (double) v[i] * v[i];
    return to > from ? std::sqrt (e / (double) (to - from)) : 0.0;
}

float maxStep (const std::vector<float>& v)
{
    float m = 0.0f;
    for (size_t i = 1; i < v.size(); ++i) m = juce::jmax (m, std::abs (v[i] - v[i - 1]));
    return m;
}

//==============================================================================
// R1: ids, version hint, names, ranges, defaults; the owner's Delay / Reverb / envelope defaults unchanged.
void testParameters (SwellKeysProcessor& p)
{
    section ("Reverse R1: parameters");
    struct Expect { const char* id; const char* name; float lo, hi, def; };
    const Expect table[] = {
        { params::id::rvsMode, "Sample Reverse Mode", 0, 2, 0 },               { params::id::rvsStart, "Sample Reverse Start", 0, 95, 0 },
        { params::id::rvsEnd, "Sample Reverse End", 5, 100, 100 },             { params::id::rvsLength, "Sample Reverse Length", 0.05f, 20, 3 },
        { params::id::rvsSync, "Sample Reverse Sync", 0, 1, 0 },               { params::id::rvsDivision, "Sample Reverse Division", 0, 6, 3 },
        { params::id::rvsFadeIn, "Sample Reverse Fade In", 0, 2000, 10 },      { params::id::rvsFadeOut, "Sample Reverse Fade Out", 0, 2000, 10 },
        { params::id::rvsLoop, "Sample Reverse Loop", 0, 1, 0 },               { params::id::rvsXfade, "Sample Reverse Crossfade", 0, 500, 30 },
        { params::id::rvsMix, "Sample Reverse Mix", 0, 100, 100 },
        { params::id::rfxOn, "Reverse FX On", 0, 1, 0 },                       { params::id::rfxDivision, "Reverse FX Division", 0, 8, 3 },
        { params::id::rfxSync, "Reverse FX Sync", 0, 1, 1 },                   { params::id::rfxFreeMs, "Reverse FX Free Length", 10, 16000, 500 },
        { params::id::rfxContinuous, "Reverse FX Continuous", 0, 1, 0 },       { params::id::rfxFadeIn, "Reverse FX Fade In", 0, 1, 1 },
        { params::id::rfxFadeOut, "Reverse FX Fade Out", 0, 1, 0 },            { params::id::rfxXfade, "Reverse FX Crossfade", 1, 50, 8 },
        { params::id::rfxMix, "Reverse FX Mix", 0, 100, 50 },                  { params::id::rfxAlign, "Reverse FX Grid Align", 0, 1, 0 },
        { params::id::rrvOn, "Reverse Reverb On", 0, 1, 0 },                   { params::id::rrvMix, "Reverse Reverb Mix", 0, 100, 50 },
        { params::id::rrvLength, "Reverse Reverb Length", 0.2f, 8, 2 },        { params::id::rrvSync, "Reverse Reverb Sync", 0, 1, 0 },
        { params::id::rrvDivision, "Reverse Reverb Division", 0, 4, 2 },       { params::id::rrvPredelay, "Reverse Reverb Pre-delay", 0, 500, 0 },
        { params::id::rrvTone, "Reverse Reverb Tone", 0, 100, 60 },            { params::id::rrvFade, "Reverse Reverb Fade", 0, 100, 20 },
    };
    const int numIds = (int) std::size (params::reverseIds);
    check (numIds == (int) std::size (table) && numIds == 29, "29 reverse parameter ids", juce::String (numIds));

    juce::StringArray seen, problems;
    for (auto* id : params::reverseIds)
    {
        const juce::String s (id);
        if (seen.contains (s)) problems.add (s + " duplicated");
        seen.add (s);
        if (! (s.startsWith ("rvs") || s.startsWith ("rfx") || s.startsWith ("rrv"))) problems.add (s + " prefix");
        auto* prm = ranged (p, id);
        if (prm == nullptr) { problems.add (s + " missing"); continue; }
        if (prm->getVersionHint() != params::kVersionHintReverse) problems.add (s + " hint " + juce::String (prm->getVersionHint()));
    }
    for (auto& e : table)
    {
        auto* prm = ranged (p, e.id);
        if (prm == nullptr) continue;
        const auto& range = prm->getNormalisableRange();
        const float def = prm->convertFrom0to1 (prm->getDefaultValue());
        if (prm->getName (100) != e.name) problems.add (juce::String (e.id) + " name '" + prm->getName (100) + "'");
        if (std::abs (range.start - e.lo) > 1e-4f || std::abs (range.end - e.hi) > 1e-4f)
            problems.add (juce::String (e.id) + " range " + juce::String (range.start) + ".." + juce::String (range.end));
        if (std::abs (def - e.def) > 1e-3f) problems.add (juce::String (e.id) + " default " + juce::String (def));
        if (std::abs (param (p, e.id) - e.def) > 1e-3f) problems.add (juce::String (e.id) + " not at its default in a new instance");
    }
    // No new id shares a 3-letter prefix with the reverb / delay ids (host parameter lists, migration).
    for (auto* fxId : params::effectIds)
        for (auto* id : params::reverseIds)
            if (juce::String (fxId).substring (0, 3) == juce::String (id).substring (0, 3)) problems.add (juce::String (id) + " prefix clash");
    check (problems.isEmpty(), "reverse ids unique, prefixes rvs/rfx/rrv, version hint 3, names / ranges / defaults as designed",
           problems.isEmpty() ? juce::String ("kVersionHint ") + juce::String (params::kVersionHint) : problems.joinIntoString (", "));
    check (params::kVersionHint == 3 && params::kVersionHintReverse == 3 && (int) std::size (params::effectIds) == 20,
           "latest version hint 3; effectIds still lists only the 20 reverb / delay ids");

    // Choice lists, from ReverseTypes.h (stable order).
    auto choices = [&] (const char* id) { auto* c = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter (id)); return c != nullptr ? c->choices : juce::StringArray(); };
    check (choices (params::id::rvsMode) == juce::StringArray { "Forward", "Reverse", "Ping-Pong" }, "mode choices Forward / Reverse / Ping-Pong");
    check (choices (params::id::rfxDivision) == juce::StringArray { "1/32", "1/16", "1/8", "1/4", "1/2", "1 Bar", "2 Bars", "4 Bars", "Free" }
               && reverse::kFxDivisionFree == 8,
           "Tempo Reverse divisions 1/32 .. 4 Bars + Free (index 8)");
    check (choices (params::id::rvsDivision) == juce::StringArray { "1/16", "1/8", "1/4", "1/2", "1 Bar", "2 Bars", "4 Bars" }
               && choices (params::id::rrvDivision) == juce::StringArray { "1/8", "1/4", "1/2", "1 Bar", "2 Bars" },
           "Sample Reverse and Reverse Reverb divisions");
    check (p.apvts.getParameter (params::id::rfxDivision)->getCurrentValueAsText() == "1/4"
               && p.apvts.getParameter (params::id::rvsMode)->getCurrentValueAsText() == "Forward",
           "defaults (brief section 12): Forward, Tempo Reverse 1/4, Continuous off, Fade In on, both reverse effects off at mix 50 %");
    auto* length = ranged (p, params::id::rvsLength);
    check (length->getText (length->convertTo0to1 (20.0f), 20) == "Full" && length->getText (length->convertTo0to1 (3.0f), 20) == "3.00 s"
               && std::abs (length->getValueForText ("Full") - 1.0f) < 1e-6f,
           "Sample Reverse Length: 3 s by default, the maximum reads \"Full\"");

    // Tempo maths shared by the packages.
    check (std::abs (reverse::secondsFor (reverse::kSampleDivisions[3], 120.0) - 1.0) < 1e-12
               && std::abs (reverse::secondsFor (reverse::kFxDivisions[5], 90.0, 6, 8) - 2.0) < 1e-12
               && std::abs (reverse::secondsFor (reverse::kFxDivisions[3], 1000.0) - 0.2) < 1e-12
               && std::abs (reverse::secondsFor (reverse::kFxDivisions[3], std::nan ("")) - 0.5) < 1e-12
               && reverse::beatsFor (reverse::kFxDivisions[8]) < 1e-12,
           "beatsFor / secondsFor: 1/2 at 120 = 1 s, a 6/8 bar at 90 = 2 s, BPM limited to 30..300 (120 if invalid), Free = 0");

    // What the audio thread gets at the defaults: everything reverse off / Forward.
    const auto fx = p.currentFxSettings (120.0);
    const auto rs = p.currentSampleReverseParams();
    check (! fx.tempoReverse.on && ! fx.reverseReverbOn && std::abs (fx.tempoReverse.mix - 0.5f) < 1e-6f && std::abs (fx.reverseReverbMix - 0.5f) < 1e-6f
               && fx.tempoReverse.division == 3 && fx.tempoReverse.sync && ! fx.tempoReverse.continuous && fx.tempoReverse.fadeIn
               && ! fx.tempoReverse.align && rs.mode == reverse::Mode::forward && std::abs (rs.mix - 1.0f) < 1e-6f && ! rs.isFull(),
           "processor settings at the defaults: Tempo Reverse and Reverse Reverb off (mix 50 %), Sample Reverse Forward");

    // The owner's Delay / Reverb / envelope defaults (main, 63d335b) are untouched by the reverse parameters.
    struct Owner { const char* id; float value; int hint; };
    const int fxHint = params::kVersionHintEffects, v1 = params::kVersionHintOriginal;
    const Owner owner[] = { { params::id::revOn, 1, fxHint }, { params::id::revAlgo, 4, fxHint }, { params::id::revMix, 25, fxHint },
                            { params::id::revLength, 3.27f, fxHint }, { params::id::revTone, 60, fxHint }, { params::id::revPredelay, 15, fxHint },
                            { params::id::revSize, 70, fxHint }, { params::id::revDamping, 50, fxHint }, { params::id::revWidth, 100, fxHint },
                            { params::id::revHQ, 1, fxHint }, { params::id::dlyOn, 1, fxHint }, { params::id::dlySync, 1, fxHint },
                            { params::id::dlyTimeMs, 375, fxHint }, { params::id::dlyFeedback, 20, fxHint }, { params::id::dlyMix, 10, fxHint },
                            { params::id::dlyLowCut, 250, fxHint }, { params::id::dlyHighCut, 4500, fxHint }, { params::id::dlyMode, 2, fxHint },
                            { params::id::dlyWidth, 80, fxHint }, { params::id::attack, 0, v1 }, { params::id::decay, 2, v1 },
                            { params::id::sustain, 100, v1 }, { params::id::release, 0.45f, v1 }, { params::id::envCurve, 0, v1 } };
    juce::StringArray changed;
    for (auto& o : owner)
    {
        auto* prm = ranged (p, o.id);
        if (prm == nullptr || std::abs (prm->convertFrom0to1 (prm->getDefaultValue()) - o.value) > 1e-3f || prm->getVersionHint() != o.hint)
            changed.add (o.id);
    }
    check (changed.isEmpty() && p.apvts.getParameter (params::id::dlyDivision)->getCurrentValueAsText() == "1/4",
           "owner's defaults unchanged (reverb Ambient 25 %, 3.27 s, size 70, HQ; delay on, Ping-Pong, 1/4, 10 %, feedback 20 %; "
           "envelope Linear, A 0, D 2 s, S 100 %, R 0.45 s)",
           changed.joinIntoString (", "));
}

//==============================================================================
// R2: an old project comes back with every reverse feature off, whatever this instance had.
void testOldProject (SwellKeysProcessor& source, const juce::String& instrumentId)
{
    section ("Reverse R2: old projects restore with reverse off");
    juce::MemoryBlock saved;
    source.getStateInformation (saved);
    const auto oldState = stripState (saved, false);
    const auto olderState = stripState (saved, true);
    check (oldState.getSize() > 0 && olderState.getSize() > 0, "old project states built (without rvs / rfx / rrv)");

    SwellKeysProcessor p;
    p.setPlayConfigDetails (0, 2, 48000, 512);
    p.prepareToPlay (48000, 512);
    changeEveryReverseParameter (p);
    juce::String diff;
    check (! allReverseAtDefault (p), "the instance's reverse parameters were changed before the restore");
    p.setStateInformation (oldState.getData(), (int) oldState.getSize());
    const bool atDefault = allReverseAtDefault (p, &diff);
    check (atDefault && param (p, params::id::revOn) >= 0.5f && param (p, params::id::dlyOn) >= 0.5f,
           "project without reverse parameters, restored over changed ones: every reverse parameter back to its default (off / Forward), "
           "stored effect switches kept",
           atDefault ? juce::String() : "still changed: " + diff);
    waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == instrumentId; }, 10000);
    check (! p.isPresetModified(), "that old project is not shown as edited (absent snapshot values resolve to the defaults)");

    changeEveryReverseParameter (p);
    p.setStateInformation (olderState.getData(), (int) olderState.getSize());
    check (allReverseAtDefault (p) && param (p, params::id::revOn) < 0.5f && param (p, params::id::dlyOn) < 0.5f,
           "project from before the effects: reverse at defaults, Reverb and Delay restore OFF as before");

    // Merged with main's legacy defaults: a state that also lacks envCurve (what main's params::legacyDefaults guards)
    // gets the old Exponential curve, not the new Linear default, and the reverse parameters still come back off. The
    // two rules of setStateInformation do not overwrite each other (legacy defaults first, then every other absent id).
    {
        auto xml = juce::AudioProcessor::getXmlFromBinary (olderState.getData(), (int) olderState.getSize());
        bool removed = false;
        if (xml != nullptr)
            for (auto* c = xml->getFirstChildElement(); c != nullptr; c = c->getNextElement())
                if (c->getStringAttribute ("id") == params::id::envCurve) { xml->removeChildElement (c, true); removed = true; break; }
        juce::MemoryBlock noCurve;
        if (xml != nullptr) juce::AudioProcessor::copyXmlToBinary (*xml, noCurve);
        changeEveryReverseParameter (p);
        setParam (p, params::id::envCurve, 0.0f);   // this instance: Linear (the new default)
        p.setStateInformation (noCurve.getData(), (int) noCurve.getSize());
        check (removed && allReverseAtDefault (p) && param (p, params::id::envCurve) == 1.0f,
               "state without envCurve nor reverse parameters: Exponential curve (legacy default) and every reverse parameter off");
    }

    // A phase 5 project keeps its reverse values.
    changeEveryReverseParameter (p);
    juce::MemoryBlock now;
    p.getStateInformation (now);
    SwellKeysProcessor q;
    q.setStateInformation (now.getData(), (int) now.getSize());
    bool kept = true;
    for (auto* id : params::reverseIds) kept &= std::abs (ranged (q, id)->getValue() - ranged (p, id)->getValue()) < 1e-6f;
    check (kept && std::abs (param (q, params::id::rvsMode) - (float) reverse::Mode::pingPong) < 0.5f && param (q, params::id::rrvMix) > 79.0f,
           "state round trip keeps every reverse parameter");
    waitUntil ([&] { return ! q.isLoading(); }, 10000);
}

//==============================================================================
// R3: presets store the reverse values; a preset without them loads the defaults.
void testPresets (SwellKeysProcessor& p, const juce::String& instrumentId)
{
    section ("Reverse R3: presets");
    changeEveryReverseParameter (p);
    const auto key = p.saveUserPreset ("Reverse Round Trip", {}, true);
    check (key.isNotEmpty(), "user preset saved with reverse settings", p.getPresetError());
    for (auto* id : params::reverseIds) { auto* prm = ranged (p, id); prm->setValueNotifyingHost (prm->getDefaultValue()); }
    p.loadPreset (key, false);
    check (std::abs (param (p, params::id::rvsMode) - (float) reverse::Mode::pingPong) < 0.5f && param (p, params::id::rfxOn) >= 0.5f
               && std::abs (param (p, params::id::rrvMix) - 80.0f) < 0.05f && std::abs (param (p, params::id::rvsMix) - 40.0f) < 0.05f
               && ! p.isPresetModified(),
           "user preset round trip keeps the reverse values (not edited after loading)");

    // A preset written before phase 5: no reverse values.
    PresetData old;
    old.name = "Before Reverse";
    old.instrumentId = instrumentId;
    old.parameters[params::id::attack] = 0.25f;
    const auto oldKey = p.getPresets().saveNew (old);
    check (oldKey.isNotEmpty(), "preset without reverse values written");
    changeEveryReverseParameter (p);
    p.loadPreset (oldKey, false);
    check (allReverseAtDefault (p) && std::abs (param (p, params::id::attack) - 0.25f) < 1e-3f && ! p.isPresetModified(),
           "preset without reverse values: every reverse parameter at its default, not shown as edited");
    p.getPresets().remove (key);   // the shared user preset folder is used by later tests
    p.getPresets().remove (oldKey);
}

//==============================================================================
// R4: chain order and bit-exact bypass with everything off.
void testChainBypass()
{
    section ("Reverse R4: effect chain order, bypass");
    check (fx::EffectsChain::kStageOrder.size() == 4 && juce::String (fx::EffectsChain::kStageOrder[0]) == "tempoReverse"
               && juce::String (fx::EffectsChain::kStageOrder[1]) == "delay" && juce::String (fx::EffectsChain::kStageOrder[2]) == "reverseReverb"
               && juce::String (fx::EffectsChain::kStageOrder[3]) == "reverb",
           "stage order: Tempo Reverse -> Delay -> Reverse Reverb -> Reverb");

    const double sr = 48000.0;
    const int total = (int) (10.0 * sr);
    juce::Random rnd (11);
    std::vector<float> inL ((size_t) total), inR ((size_t) total);
    for (int i = 0; i < total; ++i) { inL[(size_t) i] = rnd.nextFloat() * 2.0f - 1.0f; inR[(size_t) i] = rnd.nextFloat() * 2.0f - 1.0f; }
    const int noteOns[] = { 0, 17, 300 };
    for (int block : { 32, 77, 512, 1024 })
    {
        fx::EffectsChain chain;
        chain.prepare (sr);
        auto l = inL, r = inR;
        fx::FxSettings off;   // every effect off (the DSP defaults)
        double ppq = 0.37;
        bool running = false;
        for (int pos = 0; pos < total; pos += block)
        {
            const int n = juce::jmin (block, total - pos);
            fx::FxContext ctx;
            ctx.transport.playing = true;
            ctx.transport.hasPpq = true;
            ctx.transport.ppqAtBlockStart = ppq;
            ctx.transport.hostBpm = true;
            ctx.noteOnOffsets = noteOns;
            ctx.numNoteOns = n > 300 ? 3 : 2;
            chain.process (l.data() + pos, r.data() + pos, n, off, ctx);
            ppq += n * 120.0 / (60.0 * sr);
            running |= chain.isTempoReverseRunning() || chain.isReverseReverbRunning() || chain.isDelayRunning() || chain.isReverbRunning();
        }
        const bool same = std::memcmp (l.data(), inL.data(), sizeof (float) * (size_t) total) == 0
                       && std::memcmp (r.data(), inR.data(), sizeof (float) * (size_t) total) == 0;
        check (same && ! running, "every effect off, 10 s of noise, blocks of " + juce::String (block) + ": output byte-identical (memcmp), nothing running");
    }
}

//==============================================================================
// R5: no reverse latency and the tail of before phase 5 with the defaults.
void testLatencyAndTail (SwellKeysProcessor& p)
{
    section ("Reverse R5: latency and tail at the defaults");
    p.updateReverseServices();
    check (p.getGridAlignLatencySamples() == 0 && p.getLatencySamples() == p.getOutputLimiterLatencySamples() && p.getOutputLimiterLatencySamples() > 0,
           "no reverse latency with the defaults (only the output limiter's look-ahead is reported)",
           juce::String (p.getLatencySamples()) + " samples");
    const auto fx = p.currentFxSettings (p.getHostBpm());
    const double expected = (double) param (p, params::id::release) + 0.05   // the synthetic instrument has no release-trigger samples
                          + (fx.delayOn ? fx::EffectsChain::delayTailSeconds (fx.delay) : 0.0)
                          + (fx.reverbOn ? fx::EffectsChain::reverbTailSeconds (fx.reverb) : 0.0)
                          + fx::OutputLimiter::kMaxLatencyMs * 0.001;   // the output limiter's look-ahead (main, output levels)
    check (std::abs (p.getTailLengthSeconds() - expected) < 1e-9, "tail = the pre-phase-5 formula (release + echoes + reverb + limiter look-ahead)",
           juce::String (p.getTailLengthSeconds(), 3) + " s");
    // Rendering with the defaults leaves the reverse stages asleep.
    render (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) }, { 12000, juce::MidiMessage::noteOff (1, 60) } }, 24000);
    check (! p.isTempoReverseRunning() && ! p.isReverseReverbRunning() && p.isReverseReverbReady(),
           "reverse stages asleep after playing with the defaults");
}

//==============================================================================
// R6: Sample Reverse on a streamed instrument asks for its reverse-resident version.
void testReverseResidency (const juce::String& instrumentId)
{
    section ("Reverse R6: reverse-resident version of a streamed instrument");
    check (LibraryService::wouldStream (InstrumentEntry(), [] { LoadOptions o; o.streaming = StreamingMode::always; return o; }())
               && ! LibraryService::wouldStream (InstrumentEntry(), [] { LoadOptions o; o.streaming = StreamingMode::off; return o; }())
               && ! LibraryService::wouldStream (InstrumentEntry(), LoadOptions()),
           "wouldStream: always streams, off never, automatic only above the size limit");

    SwellKeysProcessor p;
    p.setPlayConfigDetails (0, 2, 48000, 512);
    p.prepareToPlay (48000, 512);
    p.setNonRealtime (true);   // renders run faster than real time: streamed voices wait for the disk instead of fading out
    auto& library = p.getLibrary();
    const auto savedOptions = library.loadOptions();
    {
        // Automatic streaming (the real library: nothing streams): Reverse asks for nothing.
        p.selectInstrument (instrumentId);
        waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == instrumentId; }, 10000);
        auto ram = p.getLoadedInstrument();
        setParam (p, params::id::rvsMode, (float) reverse::Mode::reverse);
        pumpMessages (400);
        check (ram != nullptr && ram->streamedSampleCount() == 0 && p.getLoadedInstrument() == ram && ! p.isReverseResidencyPending() && ! p.isLoading(),
               "instrument entirely in RAM: Reverse requests no other version");
        setParam (p, params::id::rvsMode, (float) reverse::Mode::forward);
    }

    auto streamed = savedOptions;
    streamed.streaming = StreamingMode::always;
    streamed.preloadFrames = 8192;
    library.setLoadOptions (streamed);   // not persisted; clears the cache
    p.selectInstrument ({});
    p.selectInstrument (instrumentId);
    waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == instrumentId && p.getLoadedInstrument() != nullptr; }, 10000);
    auto plain = p.getLoadedInstrument();
    check (plain != nullptr && plain->streamedSampleCount() > 0 && plain->reverseResidentSeconds <= 0.0,
           "streaming 'always': the plain version streams", plain != nullptr ? juce::String (plain->streamedSampleCount()) + " streamed samples" : juce::String());
    setParam (p, params::id::revOn, 0.0f);
    setParam (p, params::id::dlyOn, 0.0f);
    render (p, {}, 2048);   // the instrument reaches the audio thread, the effects switch off
    pumpMessages (300);
    check (p.getLoadedInstrument() == plain && ! p.isReverseResidencyPending(), "Forward: no reverse-resident request");

    // A note held across the swap.
    const auto before = render (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100) } }, 24000);
    setParam (p, params::id::rvsMode, (float) reverse::Mode::reverse);
    const bool delivered = waitUntil ([&] { return p.getLoadedInstrument() != plain && ! p.isLoading(); }, 10000);
    auto rev = p.getLoadedInstrument();
    check (delivered && rev != nullptr && rev->id == plain->id && rev->streamedSampleCount() > 0 && ! p.isReverseResidencyPending(),
           "Reverse on a streamed instrument: a separate reverse-resident version is requested and delivered within 10 s (message thread timer)",
           juce::String (delivered ? "delivered" : "not delivered") + ", same object: " + (rev == plain ? "yes" : "no"));
    if (kLoaderHonoursReverseResidency)
        check (rev != nullptr && rev->reverseResidentSeconds > 0.0, "the delivered version is reverse-resident",
               rev != nullptr ? juce::String (rev->reverseResidentSeconds, 2) + " s" : juce::String());
    else
        std::cout << "  [pending] reverseResidentSeconds > 0 on the delivered version: the loader part is package A's "
                     "(scaffold: the request path is tested, the loader ignores LoadOptions::reverseResidentSeconds; got "
                  << (rev != nullptr ? rev->reverseResidentSeconds : -1.0) << ")" << std::endl;

    const auto after = render (p, {}, 24000);
    std::vector<float> joined (before.l);
    joined.insert (joined.end(), after.l.begin(), after.l.end());
    const double rmsBefore = rms (before.l, 12000, 24000), rmsAfter = rms (after.l, 0, 12000);
    const double ratioDb = 20.0 * std::log10 ((rmsAfter + 1e-12) / (rmsBefore + 1e-12));
    const float stepBefore = maxStep (before.l), stepJoined = maxStep (joined);
    check (rmsBefore > 1e-3 && std::abs (ratioDb) < 0.1 && stepJoined <= stepBefore * 1.05f && p.getActiveVoices() == 1,
           "the note held across the swap goes on unchanged (level and continuity), one voice",
           juce::String (ratioDb, 3) + " dB, largest step " + juce::String (stepJoined, 4) + " vs " + juce::String (stepBefore, 4)
               + ", rms " + juce::String (rmsBefore, 4) + ", " + juce::String (p.getActiveVoices()) + " voices");
    render (p, { { 0, juce::MidiMessage::noteOff (1, 60) } }, 48000);

    // Back to Forward: the reverse-resident version stays until the next instrument change; no new request.
    setParam (p, params::id::rvsMode, (float) reverse::Mode::forward);
    pumpMessages (300);
    check (p.getLoadedInstrument() == rev && ! p.isLoading(), "back to Forward: the version stays (no reload)");
    // Reverse again on the same instrument: already asked for, no loop of requests.
    setParam (p, params::id::rvsMode, (float) reverse::Mode::pingPong);
    pumpMessages (400);
    check (p.getLoadedInstrument() == rev && ! p.isLoading() && ! p.isReverseResidencyPending(), "Ping-Pong afterwards: no second request");

    library.setLoadOptions (savedOptions);
    p.selectInstrument ({});
    pumpMessages (100);
}

//==============================================================================
// Regression: updateReverseServices (message thread) checks the selected instrument, then requests its reverse-resident
// version. A selectInstrument running on another thread (setStateInformation) between the two must win: the request for
// the previous instrument may not overwrite it. The hook runs selectInstrument (B) on a thread at exactly that point.
void testReverseResidencyRace (const juce::File& raceLib)
{
    section ("Reverse R6b: reverse-resident request vs a concurrent instrument change");
    const bool written = writeTone (raceLib.getChildFile ("Keys/Race A/Race A C4.wav"), 60, 3.0)
                      && writeTone (raceLib.getChildFile ("Keys/Race B/Race B C4.wav"), 60, 3.0);
    check (written, "two-instrument synthetic library written (temporary folder)");
    paths::setLibraryRootOverride (raceLib);
    {
        const juce::String a = "Keys/Race A", b = "Keys/Race B";
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 512);
        p.prepareToPlay (48000, 512);
        waitUntil ([&] { return p.getLibrary().hasScanned() && p.getLibrary().model()->find (b) != nullptr; }, 30000);
        auto& library = p.getLibrary();
        const auto savedOptions = library.loadOptions();
        auto streamed = savedOptions;
        streamed.streaming = StreamingMode::always;
        streamed.preloadFrames = 8192;
        library.setLoadOptions (streamed);
        setParam (p, params::id::rvsMode, (float) reverse::Mode::forward);
        p.selectInstrument (a);
        waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == a && p.getLoadedInstrument() != nullptr; }, 10000);
        const auto plain = p.getLoadedInstrument();
        const bool streamsA = plain != nullptr && plain->streamedSampleCount() > 0 && plain->reverseResidentSeconds <= 0.0;

        struct Selector : juce::Thread
        {
            Selector (SwellKeysProcessor& proc, juce::String target) : juce::Thread ("race selectInstrument"), p (proc), id (std::move (target)) {}
            void run() override { p.selectInstrument (id); }
            SwellKeysProcessor& p;
            juce::String id;
        } selector (p, b);
        bool hookRan = false;
        p.testHookBeforeReverseRequest = [&]
        {
            if (hookRan) return;
            hookRan = true;
            selector.startThread();
            selector.waitForThreadToExit (300);   // completes at once without the fix; blocked (until we return) with it
        };
        setParam (p, params::id::rvsMode, (float) reverse::Mode::reverse);   // the timer may run the service first: same path
        p.updateReverseServices();
        selector.waitForThreadToExit (5000);
        p.testHookBeforeReverseRequest = nullptr;
        const bool settled = waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == b; }, 10000);
        check (streamsA && hookRan && settled && p.getSelectedInstrumentId() == b && p.getLoadedInstrumentId() == b,
               "an instrument change between the service's check and its request wins: B is selected and loaded, not A again",
               "selected " + p.getSelectedInstrumentId() + ", loaded " + p.getLoadedInstrumentId() + (hookRan ? "" : " (hook did not run)"));
        library.setLoadOptions (savedOptions);
        p.selectInstrument ({});
        pumpMessages (100);
    }
}

//==============================================================================
// Index cache: the additive "uend" key (format version unchanged).
void testIndexKey()
{
    section ("Reverse: index cache key \"uend\"");
    SampleAnalysis a;
    a.done = true;
    a.onsetFrame = 12;
    a.usefulEndFrame = 123456;
    const auto back = LibraryIndex::analysisFromVar (LibraryIndex::analysisToVar (a));
    SampleAnalysis unknown = a;
    unknown.usefulEndFrame = 0;
    const auto var0 = LibraryIndex::analysisToVar (unknown);
    check (back.usefulEndFrame == 123456 && back.onsetFrame == 12 && ! var0.hasProperty ("uend") && LibraryIndex::analysisFromVar (var0).usefulEndFrame == 0
               && LibraryIndex::formatVersion == 1,
           "\"uend\" round trips; absent = unknown (0); index format version still 1 (manual roots survive in both directions)");
}

//==============================================================================
// R7 (integrator): end to end through the processor on the real library. A fortissimo chord on real instruments in
// Forward, Reverse and Ping-Pong, with Tempo Reverse FX synced to a 120 BPM transport and with the Reverse Reverb,
// offline and paced in real time (one block per block period, by absolute deadline, like a host); the light Delay /
// Reverb of the instrument preset stay on. Also effect toggles in the middle of held notes (no click) and a streamed
// instrument ('always') in Reverse / Ping-Pong / Mix 50 %. Measured: finite, peak, level against Forward, underruns,
// offline = real time, the largest high-frequency step around each toggle.
class TransportHead : public juce::AudioPlayHead
{
public:
    double bpm = 120.0, ppq = 0.0;
    bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm (bpm);
        info.setIsPlaying (playing);
        info.setPpqPosition (ppq);
        info.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
        info.setBarCount ((juce::int64) std::floor (ppq / 4.0));
        info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
        return info;
    }
};

struct Action { int at; std::function<void()> run; };

// Renders 'total' samples at 48 kHz; the transport advances with the samples; actions run before the block that
// contains their sample (as a host applies automation at block boundaries). paced: one block per block period.
Stereo renderE2E (SwellKeysProcessor& p, TransportHead& head, const std::vector<std::pair<int, juce::MidiMessage>>& events,
                  std::vector<Action> actions, int total, bool paced, int block = 512)
{
    Stereo out;
    out.l.resize ((size_t) total);
    out.r.resize ((size_t) total);
    juce::AudioBuffer<float> buf (2, block);
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    const double ppq0 = head.ppq;
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = juce::jmin (block, total - pos);
        for (auto& a : actions) if (a.at >= pos && a.at < pos + n && a.run) { a.run(); a.run = nullptr; }
        buf.setSize (2, n, false, false, true);
        juce::MidiBuffer midi;
        for (auto& [t, m] : events) if (t >= pos && t < pos + n) midi.addEvent (m, t - pos);
        head.ppq = ppq0 + (double) pos * head.bpm / (60.0 * 48000.0);
        p.processBlock (buf, midi);
        std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + n, out.l.begin() + pos);
        std::copy (buf.getReadPointer (1), buf.getReadPointer (1) + n, out.r.begin() + pos);
        if (paced)
        {
            const double deadline = t0 + 1000.0 * (double) (pos + n) / 48000.0;
            const double now = juce::Time::getMillisecondCounterHiRes();
            if (deadline > now) juce::Thread::sleep ((int) (deadline - now));
        }
    }
    head.ppq = ppq0 + (double) total * head.bpm / (60.0 * 48000.0);
    return out;
}

bool allFinite (const Stereo& s)
{
    for (size_t i = 0; i < s.l.size(); ++i) if (! std::isfinite (s.l[i]) || ! std::isfinite (s.r[i])) return false;
    return true;
}

float peakOf (const Stereo& s)
{
    float m = 0.0f;
    for (size_t i = 0; i < s.l.size(); ++i) m = juce::jmax (m, std::abs (s.l[i]), std::abs (s.r[i]));
    return m;
}

double rmsOf (const Stereo& s, size_t from, size_t to)
{
    return std::sqrt (0.5 * (rms (s.l, from, to) * rms (s.l, from, to) + rms (s.r, from, to) * rms (s.r, from, to)));
}

float maxDiff (const Stereo& a, const Stereo& b)
{
    float m = 0.0f;
    for (size_t i = 0; i < juce::jmin (a.l.size(), b.l.size()); ++i) m = juce::jmax (m, std::abs (a.l[i] - b.l[i]), std::abs (a.r[i] - b.r[i]));
    return m;
}

// Largest |second difference| (the high-frequency part a click adds) over [from, to), both channels.
float maxCurvature (const Stereo& s, int from, int to)
{
    float m = 0.0f;
    from = juce::jmax (2, from);
    to = juce::jmin ((int) s.l.size(), to);
    for (int i = from; i < to; ++i)
    {
        const size_t k = (size_t) i;
        m = juce::jmax (m, std::abs (s.l[k] - 2.0f * s.l[k - 1] + s.l[k - 2]), std::abs (s.r[k] - 2.0f * s.r[k - 1] + s.r[k - 2]));
    }
    return m;
}

juce::String dbText (double g) { return juce::String (juce::Decibels::gainToDecibels (g, -150.0), 1); }

struct E2EConfig
{
    const char* name;
    reverse::Mode mode;
    bool tempoFx, reverseReverb;
    float sampleMix = 100.0f;
};

void applyConfig (SwellKeysProcessor& p, const E2EConfig& c)
{
    setParam (p, params::id::rvsMode, (float) c.mode);
    setParam (p, params::id::rvsMix, c.sampleMix);
    setParam (p, params::id::rfxOn, c.tempoFx ? 1.0f : 0.0f);
    setParam (p, params::id::rfxSync, 1.0f);
    setParam (p, params::id::rfxDivision, 3.0f);   // 1/4
    setParam (p, params::id::rrvOn, c.reverseReverb ? 1.0f : 0.0f);
}

std::vector<std::pair<int, juce::MidiMessage>> ffChord (int centreKey, int onAt, int offAt)
{
    std::vector<std::pair<int, juce::MidiMessage>> ev;
    for (int d : { -12, -5, 0, 4, 7, 12 })
        ev.push_back ({ onAt, juce::MidiMessage::noteOn (1, juce::jlimit (0, 127, centreKey + d), (juce::uint8) 127) });
    for (int d : { -12, -5, 0, 4, 7, 12 })
        ev.push_back ({ offAt, juce::MidiMessage::noteOff (1, juce::jlimit (0, 127, centreKey + d)) });
    return ev;
}

// A fresh processor on the instrument preset of 'id' (its light Delay / Reverb), transport at bar 0.
std::unique_ptr<SwellKeysProcessor> freshOn (const juce::String& id, TransportHead& head, bool offline)
{
    auto p = std::make_unique<SwellKeysProcessor>();
    p->setPlayConfigDetails (0, 2, 48000, 512);
    p->prepareToPlay (48000, 512);
    p->setNonRealtime (offline);
    p->setPlayHead (&head);
    waitUntil ([&] { return p->getLibrary().hasScanned() && p->getCurrentPresetKey().isNotEmpty(); }, 60000);
    p->loadPreset ("inst:" + id, false);
    waitUntil ([&] { return ! p->isLoading() && p->getLoadedInstrumentId() == id && p->getLoadedInstrument() != nullptr; }, 60000);
    return p;
}

constexpr int kE2ETotal = 48000 * 7;
constexpr int kChordOn = 4800, kChordOff = 48000 * 4;   // held 3.9 s: a 3 s reverse (default Length) reaches its attack before the release

void testEndToEnd (const juce::File& libraryRoot, bool quick)
{
    section ("Reverse R7: end to end on the real library (processor, offline and paced real time)");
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
    ids.removeEmptyStrings();
    check (! ids.isEmpty(), "real library: instruments to play", juce::String (ids.size()));

    const E2EConfig configs[] = {
        { "Forward", reverse::Mode::forward, false, false },
        { "Reverse", reverse::Mode::reverse, false, false },
        { "Ping-Pong", reverse::Mode::pingPong, false, false },
        { "Forward + Tempo Reverse 1/4 synced", reverse::Mode::forward, true, false },
        { "Reverse + Reverse Reverb", reverse::Mode::reverse, false, true },
        { "Ping-Pong + Tempo Reverse + Reverse Reverb", reverse::Mode::pingPong, true, true },
        { "Reverse, Mix 50 % + both reverse effects", reverse::Mode::reverse, true, true, 50.0f },
    };
    const float limit = juce::Decibels::decibelsToGain (fx::OutputLimiter::kCeilingDb);   // -1 dBFS

    for (int i = 0; i < ids.size(); ++i)
    {
        const auto& id = ids[i];
        const bool pacedToo = i == 0;   // paced real time on the first-launch instrument (each paced render lasts 6 s)
        double forwardRms = 0.0, forwardRise = 0.0;
        for (auto& c : configs)
        {
            TransportHead headOff;
            auto p = freshOn (id, headOff, true);
            if (p->getLoadedInstrument() == nullptr) { check (false, id + ": instrument did not load"); break; }
            const int centre = p->getDisplayKey();
            applyConfig (*p, c);
            renderE2E (*p, headOff, {}, {}, 2048, false);   // parameters reach the audio thread, transport rolling
            const auto offline = renderE2E (*p, headOff, ffChord (centre, kChordOn, kChordOff), {}, kE2ETotal, false);
            const float pk = peakOf (offline);
            const double level = rmsOf (offline, kChordOn, kChordOff + 48000);
            if (c.mode == reverse::Mode::forward && ! c.tempoFx && ! c.reverseReverb) forwardRms = level;
            const double relDb = juce::Decibels::gainToDecibels (level / juce::jmax (1e-9, forwardRms));
            juce::String detail = "peak " + dbText (pk) + " dBFS, level " + juce::String (relDb, 1) + " dB vs Forward";
            // Direction, measured: when the loudest 20 ms window after note-on comes. Forward: at the attack. Reversed:
            // the attack arrives at the end of the reverse segment (up to the 3 s default Length), much later. Only
            // judged on a decaying sound (a sustained organ has no audible direction to measure).
            const double early = rmsOf (offline, kChordOn, kChordOn + 24000), late = rmsOf (offline, kChordOn + 115200, kChordOn + 139200);
            const double riseDb = juce::Decibels::gainToDecibels (late / juce::jmax (1e-9, early));
            int loudestAt = 0;
            double loudest = -1.0;
            for (int w = kChordOn; w + 960 <= kChordOff; w += 480)
                if (const double e = rmsOf (offline, (size_t) w, (size_t) (w + 960)); e > loudest) { loudest = e; loudestAt = w - kChordOn; }
            const double loudestMs = loudestAt / 48.0;
            bool directionOk = true;
            if (! c.tempoFx && ! c.reverseReverb)
            {
                if (c.mode == reverse::Mode::forward) forwardRise = riseDb;
                const bool decaying = forwardRise < -3.0;
                if (decaying) directionOk = c.mode == reverse::Mode::forward ? loudestMs < 250.0 : loudestMs > 500.0;
                detail << ", loudest 20 ms at " << juce::String (loudestMs, 0) << " ms after note-on"
                       << (decaying ? juce::String() : juce::String (" (sustained sound: direction not judged)"));
            }
            bool sameRealtime = true;
            if (pacedToo)
            {
                TransportHead headRt;
                auto q = freshOn (id, headRt, false);
                applyConfig (*q, c);
                renderE2E (*q, headRt, {}, {}, 2048, false);
                const int underrunsBefore = q->getStreamer().underruns();
                const auto rt = renderE2E (*q, headRt, ffChord (centre, kChordOn, kChordOff), {}, kE2ETotal, true);
                const float d = maxDiff (offline, rt);
                sameRealtime = allFinite (rt) && d < 1.0e-5f && q->getStreamer().underruns() == underrunsBefore;
                detail << ", paced real time: max diff " << juce::String (d, 7) << ", underruns " << (q->getStreamer().underruns() - underrunsBefore);
            }
            // Level over the held chord + 1 s against Forward is reported; only a gross change (8 dB) fails: Ping-Pong
            // plays the window twice and the reverse effects add their wet signal, so more energy is expected.
            // Peak: the output limiter at the very end of the chain (Engine/Effects/OutputLimiter.h) keeps every sample at
            // or below its -1 dBFS ceiling, whatever the instrument and the reverse configuration: no exception for loud
            // instruments (before the merge with main the Classic marimba's dry chord already passed -1 dBFS).
            const bool peakOk = pk <= limit;
            const auto limited = p->getLimitedSampleCount();
            if (limited > 0) detail << ", limiter active on " << juce::String (limited) << " samples (" << juce::String (p->takeLimiterMaxReductionDb(), 1) << " dB at most)";
            check (allFinite (offline) && level > 1.0e-4 && peakOk && relDb < 8.0 && sameRealtime && directionOk,
                   id + ", ff chord, " + c.name, detail);
        }
    }

    // Toggles in the middle of held notes (first-launch instrument): Tempo Reverse on/off, Reverse Reverb on/off,
    // Sample Reverse Mix moved. Around each toggle (5 ms before to 30 ms after) the largest second difference stays
    // within 2x that of the 50 ms just before (same held chord), offline and paced.
    for (const bool paced : { false, true })
    {
        TransportHead head;
        auto p = freshOn (ids[0], head, ! paced);
        const int centre = p->getDisplayKey();
        applyConfig (*p, { "toggles", reverse::Mode::reverse, false, false, 50.0f });
        setParam (*p, params::id::rvsLoop, 1.0f);   // the reverse heads keep playing through the toggles
        renderE2E (*p, head, {}, {}, 2048, false);
        auto ev = ffChord (centre, 0, 48000 * 5);
        const int toggles[] = { 36000, 60000, 84000, 108000, 132000, 156000 };
        SwellKeysProcessor* raw = p.get();
        std::vector<Action> actions {
            { toggles[0], [raw] { setParam (*raw, params::id::rfxOn, 1.0f); } },
            { toggles[1], [raw] { setParam (*raw, params::id::rrvOn, 1.0f); } },
            { toggles[2], [raw] { setParam (*raw, params::id::rvsMix, 100.0f); } },
            { toggles[3], [raw] { setParam (*raw, params::id::rfxOn, 0.0f); } },
            { toggles[4], [raw] { setParam (*raw, params::id::rrvOn, 0.0f); } },
            { toggles[5], [raw] { setParam (*raw, params::id::rvsMix, 0.0f); } },
        };
        const char* names[] = { "Tempo Reverse on", "Reverse Reverb on", "Sample Reverse Mix 50 -> 100 %", "Tempo Reverse off", "Reverse Reverb off", "Sample Reverse Mix 100 -> 0 %" };
        const auto out = renderE2E (*p, head, ev, actions, 48000 * 6, paced);
        juce::String detail;
        float worst = 0.0f;
        for (int k = 0; k < 6; ++k)
        {
            const int at = (toggles[k] / 512) * 512;   // applied at the start of its block
            const float around = maxCurvature (out, at - 240, at + 1440), before = maxCurvature (out, at - 2400 - 240, at - 240);
            const float ratio = around / juce::jmax (1.0e-9f, before);
            worst = juce::jmax (worst, ratio);
            detail << names[k] << " " << juce::String (ratio, 2) << "x; ";
        }
        check (allFinite (out) && worst <= 2.0f, juce::String ("toggles during a held chord (") + ids[0] + (paced ? ", paced real time" : ", offline") + "): no click",
               detail + "worst " + juce::String (worst, 2) + "x");
    }

    // A streamed instrument ('always'), with a small reverse-resident budget so samples still stream (the real
    // library's samples are all shorter than the 8 s reverse-resident length: with the normal budget they would end up
    // entirely in RAM). Reverse heads read only the resident part; with Mix 50 % the forward head streams. Each render
    // uses a fresh processor (round-robin counters and effect histories start equal), the service is shared.
    {
        TransportHead head0;
        auto keeper = freshOn (ids[0], head0, true);
        auto& library = keeper->getLibrary();
        const auto saved = library.loadOptions();
        auto streamed = saved;
        streamed.streaming = StreamingMode::always;
        streamed.preloadFrames = 8192;
        streamed.reverseResidentBudgetBytes = 1;   // the memory guard's floor: 1.5 s resident after the start
        library.setLoadOptions (streamed);         // clears the cache
        keeper->selectInstrument ({});
        pumpMessages (100);

        const E2EConfig sc[] = { { "Reverse", reverse::Mode::reverse, true, true }, { "Ping-Pong", reverse::Mode::pingPong, true, true },
                                 { "Reverse, Mix 50 %", reverse::Mode::reverse, true, true, 50.0f } };
        bool firstDelivery = true;
        for (auto& c : sc)
        {
            Stereo renders[2];
            int underruns[2] {};
            juce::String held;
            for (int pass = 0; pass < 2; ++pass)
            {
                const bool paced = pass == 1;
                TransportHead head;
                auto p = std::make_unique<SwellKeysProcessor>();
                p->setPlayConfigDetails (0, 2, 48000, 512);
                p->prepareToPlay (48000, 512);
                p->setNonRealtime (! paced);
                p->setPlayHead (&head);
                p->loadPreset ("inst:" + ids[0], false);
                applyConfig (*p, c);   // Reverse before the instrument arrives: the request already asks for the reverse-resident version
                const bool delivered = waitUntil ([&] { auto in = p->getLoadedInstrument(); return ! p->isLoading() && ! p->isReverseResidencyPending()
                                                            && p->getLoadedInstrumentId() == ids[0] && in != nullptr && in->reverseResidentSeconds > 0.0; }, 60000);
                auto inst = p->getLoadedInstrument();
                if (firstDelivery)
                {
                    firstDelivery = false;
                    check (delivered && inst != nullptr && inst->streamedSampleCount() > 0 && std::abs (inst->reverseResidentSeconds - kMinReverseResidentSeconds) < 1e-6,
                           "streamed instrument in Reverse: reverse-resident version (memory guard floor) delivered, samples still stream",
                           inst != nullptr ? juce::String (inst->streamedSampleCount()) + " streamed samples, " + juce::String (inst->reverseResidentSeconds, 2) + " s resident" : juce::String ("none"));
                }
                renderE2E (*p, head, {}, {}, 2048, false);
                const int u0 = p->getStreamer().underruns();
                int maxHeld = 0;
                std::vector<Action> probe;
                for (int t = kChordOn + 4800; t < kChordOff; t += 4800)
                    probe.push_back ({ t, [&p, &maxHeld] { maxHeld = juce::jmax (maxHeld, p->getStreamingChannelsHeld()); } });
                renders[pass] = renderE2E (*p, head, ffChord (p->getDisplayKey(), kChordOn, kChordOff), probe, kE2ETotal, paced);
                underruns[pass] = p->getStreamer().underruns() - u0;
                held << (pass == 0 ? "" : " / ") << maxHeld;
            }
            const float d = maxDiff (renders[0], renders[1]);
            const bool mix50 = c.sampleMix < 100.0f;
            check (allFinite (renders[0]) && allFinite (renders[1]) && underruns[0] == 0 && underruns[1] == 0 && peakOf (renders[0]) > 1.0e-3f && d < 1.0e-5f,
                   "streamed instrument, ff chord, " + juce::String (c.name) + " + both reverse effects: offline = paced real time, no underrun",
                   "peak " + dbText (peakOf (renders[0])) + " dBFS, max diff " + juce::String (d, 7) + ", underruns " + juce::String (underruns[0]) + " / " + juce::String (underruns[1])
                       + ", disk channels held during the chord (offline / real time) " + held + (mix50 ? " (forward head streams)" : " (Mix 100 %: none expected)"));
        }
        library.setLoadOptions (saved);
        keeper->selectInstrument ({});
        pumpMessages (100);
    }
    paths::setLibraryRootOverride ({});
}
}

void runReverseTests (const juce::File& libraryRoot, bool quick)
{
    testChainBypass();
    testIndexKey();

    auto base = testTempFolder().getChildFile ("swellkeys-reverse-tests");
    base.deleteRecursively();
    auto lib = base.getChildFile ("Library");
    // Long steady tones: long enough to stream with 'always' (preload 8192 frames), also in the reverse-resident version
    // (8 s resident after the start: a shorter sample is then entirely in RAM and streams nothing).
    const bool written = writeTone (lib.getChildFile ("Keys/Long Tone/Long Tone C4.wav"), 48, 10.0)
                      && writeTone (lib.getChildFile ("Keys/Long Tone/Long Tone C5.wav"), 60, 10.0);
    check (written, "synthetic library written");
    const auto savedSupport = paths::supportFolder();
    paths::setSupportFolderOverride (base.getChildFile ("Support"));
    paths::setLibraryRootOverride (lib);
    {
        const juce::String id = "Keys/Long Tone";
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 512);
        p.prepareToPlay (48000, 512);
        waitUntil ([&] { return p.getLibrary().hasScanned() && p.getCurrentPresetKey().isNotEmpty(); }, 30000);
        p.loadPreset ("inst:" + id, false);
        waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == id; }, 30000);
        check (p.getLoadedInstrumentId() == id, "synthetic instrument loaded");
        render (p, {}, 1024);

        testParameters (p);
        testLatencyAndTail (p);
        testOldProject (p, id);
        testPresets (p, id);
        p.loadPreset ("inst:" + id, false);   // back to the defaults
        testReverseResidency (id);
    }
    testReverseResidencyRace (base.getChildFile ("Race Library"));
    paths::setLibraryRootOverride (lib);
    if (libraryRoot.isDirectory())
        testEndToEnd (libraryRoot, quick);   // support folder still redirected (temporary)
    paths::setSupportFolderOverride (savedSupport);
    paths::setLibraryRootOverride ({});
    base.deleteRecursively();
}
