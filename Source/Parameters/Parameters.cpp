#include "Parameters.h"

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
    auto pid = [] (const char* s) { return ParameterID { s, kVersionHint }; };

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
    return layout;
}
}
