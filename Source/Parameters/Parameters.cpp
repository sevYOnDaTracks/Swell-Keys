#include "Parameters.h"
#include "../Engine/Effects/DelayEngine.h"
#include "../Engine/Effects/ReverbEngine.h"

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
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::masterVolume), "Master Volume", volRange, 0.0f,
        AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction ([] (float v, int) { return v <= -59.9f ? String ("-inf dB") : String (v, 1) + " dB"; })));

    auto timeAttr = AudioParameterFloatAttributes().withStringFromValueFunction (secondsText).withValueFromStringFunction (secondsFromText);
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::attack),  "Attack",  timeRange (0.0f, 10.0f, 0.5f), 0.0f, timeAttr));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::decay),   "Decay",   timeRange (0.005f, 20.0f, 2.0f), 2.0f, timeAttr));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::sustain), "Sustain", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f,
        AudioParameterFloatAttributes().withLabel ("%").withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " %"; })));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::release), "Release", timeRange (0.005f, 20.0f, 1.5f), 0.45f, timeAttr));
    layout.add (std::make_unique<AudioParameterChoice> (pid (id::envCurve), "Envelope Curve", StringArray { "Linear", "Exponential" }, 1));
    layout.add (std::make_unique<AudioParameterChoice> (pid (id::polyphony), "Polyphony", StringArray { "32", "64", "128", "256" }, 2));
    layout.add (std::make_unique<AudioParameterInt> (pid (id::transpose), "Transpose", -24, 24, 0,
        AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return (v > 0 ? "+" : "") + String (v) + " st"; })));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::fineTune), "Fine Tune", NormalisableRange<float> (-100.0f, 100.0f, 0.1f), 0.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return (v > 0 ? "+" : "") + String (v, 1) + " ct"; })));
    layout.add (std::make_unique<AudioParameterInt> (pid (id::pitchBendRange), "Pitch Bend Range", 0, 24, 2,
        AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return String (v) + " st"; })));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::velocitySens), "Velocity Sensitivity", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 85.0f,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " %"; })));
    // ---- Effects (version hint 2). Off by default: an instrument keeps its own character unless a preset or the
    // player switches them on. The other defaults are what sounds right the moment an effect is switched on.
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
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::revOn), "Reverb On", false));
    layout.add (std::make_unique<AudioParameterChoice> (fxid (id::revAlgo), "Reverb Algorithm", algos, 1));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revMix), "Reverb Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 25.0f, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revLength), "Reverb Length", skewed (0.3f, 12.0f, 2.2f, 0.0f), 2.2f, timeAttr));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revTone), "Reverb Tone", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 65.0f, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revPredelay), "Reverb Pre-delay", skewed (0.0f, fx::ReverbEngine::kMaxPredelayMs, 40.0f, 0.1f), 20.0f, ms));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revSize), "Reverb Size", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 60.0f, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revDamping), "Reverb Damping", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 50.0f, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revWidth), "Reverb Width", NormalisableRange<float> (0.0f, 150.0f, 0.1f), 100.0f, percent));
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::revHQ), "Reverb HQ", false));

    StringArray divisions;
    int dottedEighth = 0;
    for (int i = 0; i < (int) fx::kDivisions.size(); ++i)
    {
        divisions.add (fx::kDivisions[(size_t) i].name);
        if (String (fx::kDivisions[(size_t) i].name) == "1/8D") dottedEighth = i;
    }
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::dlyOn), "Delay On", false));
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::dlySync), "Delay Sync", true));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyTimeMs), "Delay Time", skewed (1.0f, 2000.0f, 300.0f, 0.1f), 375.0f, ms));
    layout.add (std::make_unique<AudioParameterChoice> (fxid (id::dlyDivision), "Delay Division", divisions, dottedEighth));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyFeedback), "Delay Feedback", NormalisableRange<float> (0.0f, fx::kMaxFeedback * 100.0f, 0.1f), 30.0f, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyMix), "Delay Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 20.0f, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyLowCut), "Delay Low Cut", skewed (20.0f, 2000.0f, 200.0f, 0.1f), 150.0f, hz));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyHighCut), "Delay High Cut", skewed (1000.0f, 20000.0f, 5000.0f, 1.0f), 6000.0f, hz));
    layout.add (std::make_unique<AudioParameterChoice> (fxid (id::dlyMode), "Delay Mode", StringArray { "Mono", "Stereo", "Ping-Pong" }, 2));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyWidth), "Delay Width", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, percent));
    return layout;
}
}
