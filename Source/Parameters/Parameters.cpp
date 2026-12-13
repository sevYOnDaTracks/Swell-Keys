#include "Parameters.h"
#include "../Engine/Effects/DelayEngine.h"
#include "../Engine/Effects/ReverbEngine.h"
#include "../SwellLang.h"

namespace swellkeys::params
{
namespace
{
juce::NormalisableRange<float> timeRange (float minS, float maxS, float centreS)
{
    juce::NormalisableRange<float> r (minS, maxS);
    r.setSkewForCentre (centreS);
    return r;
}

juce::String secondsText (float s, int)
{
    if (s < 1.0f) return juce::String (juce::roundToInt (s * 1000.0f)) + " ms";
    return juce::String (s, s < 10.0f ? 2 : 1) + " s";
}

float secondsFromText (const juce::String& t)
{
    const auto v = t.retainCharacters ("0123456789.,-").replaceCharacter (',', '.').getFloatValue();
    return t.containsIgnoreCase ("ms") ? v / 1000.0f : v;
}
}

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;
    auto pid = [] (const char* s) { return ParameterID { s, kVersionHintOriginal }; };
    auto fxid = [] (const char* s) { return ParameterID { s, kVersionHintEffects }; };

    NormalisableRange<float> volRange (-60.0f, 6.0f, 0.01f);
    volRange.setSkewForCentre (-12.0f);
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::masterVolume), swell::tr ("Master Volume", "Volume général", "Volumen general"), volRange, 0.0f,
        AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction ([] (float v, int) { return v <= -59.9f ? String ("-inf dB") : String (v, 1) + " dB"; })));

    auto timeAttr = AudioParameterFloatAttributes().withStringFromValueFunction (secondsText).withValueFromStringFunction (secondsFromText);
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::attack),  swell::tr ("Attack", "Attaque", "Ataque"),  timeRange (0.0f, 10.0f, 0.5f), defaults::attack, timeAttr));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::decay),   swell::tr ("Decay", "Decay", "Decay"),   timeRange (0.005f, 20.0f, 2.0f), defaults::decay, timeAttr));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::sustain), swell::tr ("Sustain", "Sustain", "Sustain"), NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::sustain,
        AudioParameterFloatAttributes().withLabel ("%").withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " %"; })));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::release), swell::tr ("Release", "Release", "Release"), timeRange (0.005f, 20.0f, 1.5f), defaults::release, timeAttr));
    layout.add (std::make_unique<AudioParameterChoice> (pid (id::envCurve), swell::tr ("Envelope Curve", "Courbe d'enveloppe", "Curva de envolvente"), swell::tr ({ { "Linear", "Linéaire", "Lineal" }, { "Exponential", "Exponentielle", "Exponencial" } }), defaults::envCurve));
    layout.add (std::make_unique<AudioParameterChoice> (pid (id::polyphony), swell::tr ("Polyphony", "Polyphonie", "Polifonía"), StringArray { "32", "64", "128", "256" }, defaults::polyphony));
    layout.add (std::make_unique<AudioParameterInt> (pid (id::transpose), swell::tr ("Transpose", "Transposition", "Transposición"), -24, 24, defaults::transpose,
        AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return (v > 0 ? "+" : "") + String (v) + " " + swell::tr ("st", "dt", "st"); })));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::fineTune), swell::tr ("Fine Tune", "Accordage fin", "Afinación fina"), NormalisableRange<float> (-100.0f, 100.0f, 0.1f), defaults::fineTune,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return (v > 0 ? "+" : "") + String (v, 1) + " ct"; })));
    layout.add (std::make_unique<AudioParameterInt> (pid (id::pitchBendRange), swell::tr ("Pitch Bend Range", "Amplitude du pitch bend", "Rango de pitch bend"), 0, 24, defaults::bendRange,
        AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return String (v) + " " + swell::tr ("st", "dt", "st"); })));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::velocitySens), swell::tr ("Velocity Sensitivity", "Sensibilité à la vélocité", "Sensibilidad a la velocidad"), NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::velocitySens,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " %"; })));
    // ---- Effects (version hint 2). On by default, at the owner's settings (params::defaults): every preset that does not
    // store its own effect settings (instrument presets, library presets without them, user presets saved before the
    // effects existed) applies these defaults, so every instrument sits in the same modern space. A preset that stores
    // them keeps its own values (off included). A project saved before the effects existed restores them off
    // (setStateInformation). Measured levels: Documentation/TEST_REPORT.md and the "default effects" tests.
    auto number = [] (const String& t) { return t.retainCharacters ("0123456789.,-").replaceCharacter (',', '.').getFloatValue(); };
    auto percent = AudioParameterFloatAttributes().withLabel ("%")
                       .withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " %"; })
                       .withValueFromStringFunction (number);
    auto ms = AudioParameterFloatAttributes().withLabel ("ms")
                  .withStringFromValueFunction ([] (float v, int) { return v < 10.0f ? String (v, 1) + " ms" : String (roundToInt (v)) + " ms"; })
                  .withValueFromStringFunction (number);
    auto hz = AudioParameterFloatAttributes().withLabel ("Hz")
                  .withStringFromValueFunction ([] (float v, int) { return v >= 1000.0f ? String (v / 1000.0f, v >= 10000.0f ? 1 : 2) + " kHz" : String (roundToInt (v)) + " Hz"; })
                  .withValueFromStringFunction ([number] (const String& t) { return t.containsIgnoreCase ("k") ? number (t) * 1000.0f : number (t); });
    auto skewed = [] (float lo, float hi, float centre, float step)
    {
        NormalisableRange<float> r (lo, hi, step);
        r.setSkewForCentre (centre);
        return r;
    };

    StringArray algos;
    for (int i = 0; i < fx::kReverbAlgorithmCount; ++i) algos.add (fx::reverbAlgorithmName (i));
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::revOn), swell::tr ("Reverb On", "Reverb activée", "Reverb activada"), defaults::revOn));
    layout.add (std::make_unique<AudioParameterChoice> (fxid (id::revAlgo), swell::tr ("Reverb Algorithm", "Algorithme de reverb", "Algoritmo de reverb"), algos, defaults::revAlgo));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revMix), swell::tr ("Reverb Mix", "Mix reverb", "Mezcla reverb"), NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::revMix, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revLength), swell::tr ("Reverb Length", "Durée reverb", "Duración reverb"), skewed (0.3f, 12.0f, 2.2f, 0.0f), defaults::revLength, timeAttr));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revTone), swell::tr ("Reverb Tone", "Tonalité reverb", "Tono reverb"), NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::revTone, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revPredelay), swell::tr ("Reverb Pre-delay", "Pré-délai reverb", "Predelay reverb"), skewed (0.0f, fx::ReverbEngine::kMaxPredelayMs, 40.0f, 0.1f), defaults::revPredelay, ms));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revSize), swell::tr ("Reverb Size", "Taille reverb", "Tamaño reverb"), NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::revSize, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revDamping), swell::tr ("Reverb Damping", "Amortissement reverb", "Amortiguación reverb"), NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::revDamping, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revWidth), swell::tr ("Reverb Width", "Largeur reverb", "Anchura reverb"), NormalisableRange<float> (0.0f, 150.0f, 0.1f), defaults::revWidth, percent));
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::revHQ), swell::tr ("Reverb HQ", "Reverb HQ", "Reverb HQ"), defaults::revHQ));

    StringArray divisions;
    int defaultDivision = 0;
    for (int i = 0; i < (int) fx::kDivisions.size(); ++i)
    {
        divisions.add (fx::kDivisions[(size_t) i].name);
        if (String (fx::kDivisions[(size_t) i].name) == defaults::dlyDivision) defaultDivision = i;
    }
    jassert (String (fx::kDivisions[(size_t) defaultDivision].name) == defaults::dlyDivision);
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::dlyOn), swell::tr ("Delay On", "Delay activé", "Delay activado"), defaults::dlyOn));
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::dlySync), swell::tr ("Delay Sync", "Sync delay", "Sync delay"), defaults::dlySync));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyTimeMs), swell::tr ("Delay Time", "Temps delay", "Tiempo delay"), skewed (1.0f, 2000.0f, 300.0f, 0.1f), defaults::dlyTimeMs, ms));
    layout.add (std::make_unique<AudioParameterChoice> (fxid (id::dlyDivision), swell::tr ("Delay Division", "Division delay", "División delay"), divisions, defaultDivision));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyFeedback), swell::tr ("Delay Feedback", "Feedback delay", "Feedback delay"), NormalisableRange<float> (0.0f, fx::kMaxFeedback * 100.0f, 0.1f), defaults::dlyFeedback, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyMix), swell::tr ("Delay Mix", "Mix delay", "Mezcla delay"), NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::dlyMix, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyLowCut), swell::tr ("Delay Low Cut", "Coupe-bas delay", "Corte de graves delay"), skewed (20.0f, 2000.0f, 200.0f, 0.1f), defaults::dlyLowCut, hz));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyHighCut), swell::tr ("Delay High Cut", "Coupe-haut delay", "Corte de agudos delay"), skewed (1000.0f, 20000.0f, 5000.0f, 1.0f), defaults::dlyHighCut, hz));
    layout.add (std::make_unique<AudioParameterChoice> (fxid (id::dlyMode), swell::tr ("Delay Mode", "Mode delay", "Modo delay"), swell::tr ({ { "Mono", "Mono", "Mono" }, { "Stereo", "Stéréo", "Estéreo" }, { "Ping-Pong", "Ping-pong", "Ping-pong" } }), defaults::dlyMode));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyWidth), swell::tr ("Delay Width", "Largeur delay", "Anchura delay"), NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::dlyWidth, percent));
    return layout;
}
}
