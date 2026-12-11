#include "Parameters.h"
#include "../Engine/Effects/DelayEngine.h"
#include "../Engine/Effects/ReverbEngine.h"
#include "../Engine/ReverseEngine/ReverseTypes.h"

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
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::attack),  "Attack",  timeRange (0.0f, 10.0f, 0.5f), defaults::attack, timeAttr));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::decay),   "Decay",   timeRange (0.005f, 20.0f, 2.0f), defaults::decay, timeAttr));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::sustain), "Sustain", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::sustain,
        AudioParameterFloatAttributes().withLabel ("%").withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v)) + " %"; })));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::release), "Release", timeRange (0.005f, 20.0f, 1.5f), defaults::release, timeAttr));
    layout.add (std::make_unique<AudioParameterChoice> (pid (id::envCurve), "Envelope Curve", StringArray { "Linear", "Exponential" }, defaults::envCurve));
    layout.add (std::make_unique<AudioParameterChoice> (pid (id::polyphony), "Polyphony", StringArray { "32", "64", "128", "256" }, defaults::polyphony));
    layout.add (std::make_unique<AudioParameterInt> (pid (id::transpose), "Transpose", -24, 24, defaults::transpose,
        AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return (v > 0 ? "+" : "") + String (v) + " st"; })));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::fineTune), "Fine Tune", NormalisableRange<float> (-100.0f, 100.0f, 0.1f), defaults::fineTune,
        AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return (v > 0 ? "+" : "") + String (v, 1) + " ct"; })));
    layout.add (std::make_unique<AudioParameterInt> (pid (id::pitchBendRange), "Pitch Bend Range", 0, 24, defaults::bendRange,
        AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int) { return String (v) + " st"; })));
    layout.add (std::make_unique<AudioParameterFloat> (pid (id::velocitySens), "Velocity Sensitivity", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::velocitySens,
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
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::revOn), "Reverb On", defaults::revOn));
    layout.add (std::make_unique<AudioParameterChoice> (fxid (id::revAlgo), "Reverb Algorithm", algos, defaults::revAlgo));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revMix), "Reverb Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::revMix, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revLength), "Reverb Length", skewed (0.3f, 12.0f, 2.2f, 0.0f), defaults::revLength, timeAttr));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revTone), "Reverb Tone", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::revTone, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revPredelay), "Reverb Pre-delay", skewed (0.0f, fx::ReverbEngine::kMaxPredelayMs, 40.0f, 0.1f), defaults::revPredelay, ms));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revSize), "Reverb Size", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::revSize, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revDamping), "Reverb Damping", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::revDamping, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::revWidth), "Reverb Width", NormalisableRange<float> (0.0f, 150.0f, 0.1f), defaults::revWidth, percent));
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::revHQ), "Reverb HQ", defaults::revHQ));

    StringArray divisions;
    int defaultDivision = 0;
    for (int i = 0; i < (int) fx::kDivisions.size(); ++i)
    {
        divisions.add (fx::kDivisions[(size_t) i].name);
        if (String (fx::kDivisions[(size_t) i].name) == defaults::dlyDivision) defaultDivision = i;
    }
    jassert (String (fx::kDivisions[(size_t) defaultDivision].name) == defaults::dlyDivision);
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::dlyOn), "Delay On", defaults::dlyOn));
    layout.add (std::make_unique<AudioParameterBool> (fxid (id::dlySync), "Delay Sync", defaults::dlySync));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyTimeMs), "Delay Time", skewed (1.0f, 2000.0f, 300.0f, 0.1f), defaults::dlyTimeMs, ms));
    layout.add (std::make_unique<AudioParameterChoice> (fxid (id::dlyDivision), "Delay Division", divisions, defaultDivision));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyFeedback), "Delay Feedback", NormalisableRange<float> (0.0f, fx::kMaxFeedback * 100.0f, 0.1f), defaults::dlyFeedback, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyMix), "Delay Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::dlyMix, percent));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyLowCut), "Delay Low Cut", skewed (20.0f, 2000.0f, 200.0f, 0.1f), defaults::dlyLowCut, hz));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyHighCut), "Delay High Cut", skewed (1000.0f, 20000.0f, 5000.0f, 1.0f), defaults::dlyHighCut, hz));
    layout.add (std::make_unique<AudioParameterChoice> (fxid (id::dlyMode), "Delay Mode", StringArray { "Mono", "Stereo", "Ping-Pong" }, defaults::dlyMode));
    layout.add (std::make_unique<AudioParameterFloat> (fxid (id::dlyWidth), "Delay Width", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::dlyWidth, percent));

    // ---- Reverse (version hint 3, Documentation/PHASE5_DESIGN.md §5). Everything OFF / Forward by default: a preset or
    // project that does not store these values sounds as before. Choice lists come from ReverseTypes.h (stable order).
    auto rid = [] (const char* s) { return ParameterID { s, kVersionHintReverse }; };
    auto names = [] (const auto& list)
    {
        StringArray a;
        for (auto& n : list) a.add (n.name);
        return a;
    };
    StringArray modes;
    for (auto* m : reverse::kModeNames) modes.add (m);
    // Lengths shown in ms below one second, in seconds above.
    auto msOrSeconds = AudioParameterFloatAttributes().withLabel ("ms")
                           .withStringFromValueFunction ([] (float v, int) { return v < 1000.0f ? String (roundToInt (v)) + " ms" : String (v / 1000.0f, 2) + " s"; })
                           .withValueFromStringFunction ([number] (const String& t)
                                                         { return t.containsIgnoreCase ("ms") || ! t.containsIgnoreCase ("s") ? number (t) : number (t) * 1000.0f; });
    auto lengthAttr = AudioParameterFloatAttributes().withLabel ("s")
                          .withStringFromValueFunction ([] (float v, int n)
                                                        { return v >= reverse::kLengthFullSeconds - 0.05f ? String ("Full") : secondsText (v, n); })
                          .withValueFromStringFunction ([] (const String& t)
                                                        { return t.containsIgnoreCase ("full") ? reverse::kLengthFullSeconds : secondsFromText (t); });

    layout.add (std::make_unique<AudioParameterChoice> (rid (id::rvsMode), "Sample Reverse Mode", modes, defaults::rvsMode));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rvsStart), "Sample Reverse Start", NormalisableRange<float> (0.0f, 95.0f, 0.1f), defaults::rvsStart, percent));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rvsEnd), "Sample Reverse End", NormalisableRange<float> (5.0f, 100.0f, 0.1f), defaults::rvsEnd, percent));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rvsLength), "Sample Reverse Length", skewed (0.05f, reverse::kLengthFullSeconds, 2.0f, 0.0f), defaults::rvsLength, lengthAttr));
    layout.add (std::make_unique<AudioParameterBool> (rid (id::rvsSync), "Sample Reverse Sync", defaults::rvsSync));
    layout.add (std::make_unique<AudioParameterChoice> (rid (id::rvsDivision), "Sample Reverse Division", names (reverse::kSampleDivisions), defaults::rvsDivision));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rvsFadeIn), "Sample Reverse Fade In", skewed (0.0f, 2000.0f, 150.0f, 0.1f), defaults::rvsFadeIn, ms));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rvsFadeOut), "Sample Reverse Fade Out", skewed (0.0f, 2000.0f, 150.0f, 0.1f), defaults::rvsFadeOut, ms));
    layout.add (std::make_unique<AudioParameterBool> (rid (id::rvsLoop), "Sample Reverse Loop", defaults::rvsLoop));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rvsXfade), "Sample Reverse Crossfade", skewed (0.0f, 500.0f, 60.0f, 0.1f), defaults::rvsXfade, ms));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rvsMix), "Sample Reverse Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::rvsMix, percent));

    layout.add (std::make_unique<AudioParameterBool> (rid (id::rfxOn), "Reverse FX On", defaults::rfxOn));
    layout.add (std::make_unique<AudioParameterChoice> (rid (id::rfxDivision), "Reverse FX Division", names (reverse::kFxDivisions), defaults::rfxDivision));
    layout.add (std::make_unique<AudioParameterBool> (rid (id::rfxSync), "Reverse FX Sync", defaults::rfxSync));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rfxFreeMs), "Reverse FX Free Length", skewed (10.0f, 16000.0f, 500.0f, 0.1f), defaults::rfxFreeMs, msOrSeconds));
    layout.add (std::make_unique<AudioParameterBool> (rid (id::rfxContinuous), "Reverse FX Continuous", defaults::rfxContinuous));
    layout.add (std::make_unique<AudioParameterBool> (rid (id::rfxFadeIn), "Reverse FX Fade In", defaults::rfxFadeIn));
    layout.add (std::make_unique<AudioParameterBool> (rid (id::rfxFadeOut), "Reverse FX Fade Out", defaults::rfxFadeOut));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rfxXfade), "Reverse FX Crossfade", skewed (1.0f, 50.0f, 10.0f, 0.1f), defaults::rfxXfade, ms));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rfxMix), "Reverse FX Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::rfxMix, percent));
    layout.add (std::make_unique<AudioParameterBool> (rid (id::rfxAlign), "Reverse FX Grid Align", defaults::rfxAlign));

    layout.add (std::make_unique<AudioParameterBool> (rid (id::rrvOn), "Reverse Reverb On", defaults::rrvOn));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rrvMix), "Reverse Reverb Mix", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::rrvMix, percent));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rrvLength), "Reverse Reverb Length", skewed (0.2f, 8.0f, 2.0f, 0.0f), defaults::rrvLength, timeAttr));
    layout.add (std::make_unique<AudioParameterBool> (rid (id::rrvSync), "Reverse Reverb Sync", defaults::rrvSync));
    layout.add (std::make_unique<AudioParameterChoice> (rid (id::rrvDivision), "Reverse Reverb Division", names (reverse::kReverbDivisions), defaults::rrvDivision));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rrvPredelay), "Reverse Reverb Pre-delay", skewed (0.0f, 500.0f, 80.0f, 0.1f), defaults::rrvPredelay, ms));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rrvTone), "Reverse Reverb Tone", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::rrvTone, percent));
    layout.add (std::make_unique<AudioParameterFloat> (rid (id::rrvFade), "Reverse Reverb Fade", NormalisableRange<float> (0.0f, 100.0f, 0.1f), defaults::rrvFade, percent));
    return layout;
}
}
