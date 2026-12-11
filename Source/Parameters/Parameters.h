#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

// Every automatable parameter of SWELL KEYS. IDs are stable forever (host automation and saved projects
// refer to them); a new parameter gets a new ID with the version hint of the release that adds it.
namespace swellkeys::params
{
inline constexpr int kVersionHint = 1;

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
}

juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

// Polyphony choices (index of the 'polyphony' choice parameter -> voices).
inline constexpr int polyphonyChoices[] = { 32, 64, 128, 256 };
}
