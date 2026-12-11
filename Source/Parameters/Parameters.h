#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

// Every automatable parameter of Swell Keys. IDs are stable forever (host automation and saved projects
// refer to them); a new parameter gets a new ID with the version hint of the release that adds it.
namespace swellkeys::params
{
inline constexpr int kVersionHintOriginal = 1;   // parameters of the first releases (0.1 / 0.2): hint 1 forever
inline constexpr int kVersionHintEffects = 2;    // reverb and delay (added after 0.2)
inline constexpr int kVersionHint = kVersionHintEffects;   // the latest release's hint

namespace id
{
inline constexpr const char* masterVolume   = "masterVolume";
inline constexpr const char* attack         = "attack";
inline constexpr const char* decay          = "decay";
inline constexpr const char* sustain        = "sustain";
inline constexpr const char* release        = "release";
inline constexpr const char* envCurve       = "envCurve";
inline constexpr const char* polyphony      = "polyphony";
inline constexpr const char* transpose      = "transpose";
inline constexpr const char* fineTune       = "fineTune";
inline constexpr const char* pitchBendRange = "pitchBendRange";
inline constexpr const char* velocitySens   = "velocitySens";

// Reverb (version hint 2)
inline constexpr const char* revOn          = "revOn";
inline constexpr const char* revAlgo        = "revAlgo";
inline constexpr const char* revMix         = "revMix";
inline constexpr const char* revLength      = "revLength";
inline constexpr const char* revTone        = "revTone";
inline constexpr const char* revPredelay    = "revPredelay";
inline constexpr const char* revSize        = "revSize";
inline constexpr const char* revDamping     = "revDamping";
inline constexpr const char* revWidth       = "revWidth";
inline constexpr const char* revHQ          = "revHQ";
// Delay (version hint 2)
inline constexpr const char* dlyOn          = "dlyOn";
inline constexpr const char* dlySync        = "dlySync";
inline constexpr const char* dlyTimeMs      = "dlyTimeMs";
inline constexpr const char* dlyDivision    = "dlyDivision";
inline constexpr const char* dlyFeedback    = "dlyFeedback";
inline constexpr const char* dlyMix         = "dlyMix";
inline constexpr const char* dlyLowCut      = "dlyLowCut";
inline constexpr const char* dlyHighCut     = "dlyHighCut";
inline constexpr const char* dlyMode        = "dlyMode";
inline constexpr const char* dlyWidth       = "dlyWidth";
}

// Effect defaults: both effects ON at a light setting. Presets that do not store their own effect values apply these
// (instrument presets, library presets without them, user presets older than the effects), so they are part of every
// such preset: Reset Preset returns to them and a freshly loaded preset is not "edited". "Light" = adds space without
// washing the instrument (wet energy measured by the tests and reported in Documentation/TEST_REPORT.md).
// The DSP structs (fx::FxSettings ...) keep their own neutral defaults: these are the plug-in's.
namespace defaults
{
inline constexpr bool  revOn       = true;
inline constexpr int   revAlgo     = 1;        // Hall
inline constexpr float revMix      = 16.0f;    // %
inline constexpr float revLength   = 1.8f;     // s
inline constexpr float revTone     = 60.0f;    // %
inline constexpr float revPredelay = 15.0f;    // ms
inline constexpr float revSize     = 55.0f;    // %
inline constexpr float revDamping  = 50.0f;    // %
inline constexpr float revWidth    = 100.0f;   // %
inline constexpr bool  revHQ       = true;     // denser tail; CPU measured by the tests (< 1 % of a 512-sample block at 48 kHz)
inline constexpr bool  dlyOn       = true;
inline constexpr bool  dlySync     = true;
inline constexpr float dlyTimeMs   = 375.0f;   // used when Sync is off
inline constexpr const char* dlyDivision = "1/8D";
inline constexpr float dlyFeedback = 20.0f;    // %
inline constexpr float dlyMix      = 9.0f;     // %
inline constexpr float dlyLowCut   = 250.0f;   // Hz
inline constexpr float dlyHighCut  = 4500.0f;  // Hz
inline constexpr int   dlyMode     = 2;        // Ping-Pong
inline constexpr float dlyWidth    = 80.0f;    // %
}

// Every reverb / delay parameter id (tests, UI).
inline constexpr const char* effectIds[] = { id::revOn, id::revAlgo, id::revMix, id::revLength, id::revTone, id::revPredelay, id::revSize,
                                             id::revDamping, id::revWidth, id::revHQ, id::dlyOn, id::dlySync, id::dlyTimeMs, id::dlyDivision,
                                             id::dlyFeedback, id::dlyMix, id::dlyLowCut, id::dlyHighCut, id::dlyMode, id::dlyWidth };

juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

// Polyphony choices (index of the 'polyphony' choice parameter -> voices).
inline constexpr int polyphonyChoices[] = { 32, 64, 128, 256 };
}
