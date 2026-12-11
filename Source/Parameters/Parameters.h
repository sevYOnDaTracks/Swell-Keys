#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

// Every automatable parameter of Swell Keys. IDs are stable forever (host automation and saved projects
// refer to them); a new parameter gets a new ID with the version hint of the release that adds it.
namespace swellkeys::params
{
inline constexpr int kVersionHintOriginal = 1;   // parameters of the first releases (0.1 / 0.2): hint 1 forever
inline constexpr int kVersionHintEffects = 2;    // reverb and delay (added after 0.2)
inline constexpr int kVersionHintReverse = 3;    // Sample Reverse, Tempo Reverse FX, Reverse Reverb (phase 5)
inline constexpr int kVersionHint = kVersionHintReverse;   // the latest release's hint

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
// Sample Reverse, in the voices (version hint 3)
inline constexpr const char* rvsMode        = "rvsMode";
inline constexpr const char* rvsStart       = "rvsStart";
inline constexpr const char* rvsEnd         = "rvsEnd";
inline constexpr const char* rvsLength      = "rvsLength";
inline constexpr const char* rvsSync        = "rvsSync";
inline constexpr const char* rvsDivision    = "rvsDivision";
inline constexpr const char* rvsFadeIn      = "rvsFadeIn";
inline constexpr const char* rvsFadeOut     = "rvsFadeOut";
inline constexpr const char* rvsLoop        = "rvsLoop";
inline constexpr const char* rvsXfade       = "rvsXfade";
inline constexpr const char* rvsMix         = "rvsMix";
// Tempo Reverse FX (version hint 3)
inline constexpr const char* rfxOn          = "rfxOn";
inline constexpr const char* rfxDivision    = "rfxDivision";
inline constexpr const char* rfxSync        = "rfxSync";
inline constexpr const char* rfxFreeMs      = "rfxFreeMs";
inline constexpr const char* rfxContinuous  = "rfxContinuous";
inline constexpr const char* rfxFadeIn      = "rfxFadeIn";
inline constexpr const char* rfxFadeOut     = "rfxFadeOut";
inline constexpr const char* rfxXfade       = "rfxXfade";
inline constexpr const char* rfxMix         = "rfxMix";
inline constexpr const char* rfxAlign       = "rfxAlign";
// Reverse Reverb (version hint 3)
inline constexpr const char* rrvOn          = "rrvOn";
inline constexpr const char* rrvMix         = "rrvMix";
inline constexpr const char* rrvLength      = "rrvLength";
inline constexpr const char* rrvSync        = "rrvSync";
inline constexpr const char* rrvDivision    = "rrvDivision";
inline constexpr const char* rrvPredelay    = "rrvPredelay";
inline constexpr const char* rrvTone        = "rrvTone";
inline constexpr const char* rrvFade        = "rrvFade";
}

// Plug-in defaults, tuned by the owner by ear (FL Studio, December 2026): "keep these delay, reverb and envelope settings,
// they must be the default; I want something modern, all presets in the same register; the user lowers it himself".
// Presets that do not store their own values apply these (instrument presets, library presets without them, user
// presets older than the effects), so they are part of every such preset: Reset Preset returns to them and a freshly
// loaded preset is not "edited". Measured levels: Documentation/TEST_REPORT.md and the "default effects" tests.
// The DSP structs (fx::FxSettings ...) keep their own neutral defaults: these are the plug-in's.
namespace defaults
{
// Amp envelope
inline constexpr float attack      = 0.0f;     // s
inline constexpr float decay       = 2.0f;     // s
inline constexpr float sustain     = 100.0f;   // %
inline constexpr float release     = 0.45f;    // s
inline constexpr int   envCurve    = 0;        // Linear (0.1 / 0.2 and the light-effects builds: Exponential, see legacy)
// Playing
inline constexpr float velocitySens = 85.0f;   // %
inline constexpr int   transpose   = 0;        // semitones
inline constexpr float fineTune    = 0.0f;     // cents
inline constexpr int   bendRange   = 2;        // semitones
inline constexpr int   polyphony   = 2;        // index in polyphonyChoices: 128 voices
// Reverb
inline constexpr bool  revOn       = true;
inline constexpr int   revAlgo     = 4;        // Ambient
inline constexpr float revMix      = 25.0f;    // %
inline constexpr float revLength   = 3.27f;    // s
inline constexpr float revTone     = 60.0f;    // %
inline constexpr float revPredelay = 15.0f;    // ms
inline constexpr float revSize     = 70.0f;    // %
inline constexpr float revDamping  = 50.0f;    // %
inline constexpr float revWidth    = 100.0f;   // %
inline constexpr bool  revHQ       = true;     // denser tail; CPU measured by the tests (< 1 % of a 512-sample block at 48 kHz)
// Delay
inline constexpr bool  dlyOn       = true;
inline constexpr bool  dlySync     = true;
inline constexpr float dlyTimeMs   = 375.0f;   // used when Sync is off
inline constexpr const char* dlyDivision = "1/4";   // 484 ms at 124 BPM
inline constexpr float dlyFeedback = 20.0f;    // %
inline constexpr float dlyMix      = 10.0f;    // %
inline constexpr float dlyLowCut   = 250.0f;   // Hz
inline constexpr float dlyHighCut  = 4500.0f;  // Hz
inline constexpr int   dlyMode     = 2;        // Ping-Pong
inline constexpr float dlyWidth    = 80.0f;    // %

// Reverse (phase 5, brief §12): every reverse feature is OFF / Forward by default, so presets and projects that do not
// store these values sound exactly as before. Mix 50 % for both reverse effects.
inline constexpr int   rvsMode       = 0;        // Forward (reverse::Mode)
inline constexpr float rvsStart      = 0.0f;     // %
inline constexpr float rvsEnd        = 100.0f;   // %
inline constexpr float rvsLength     = 3.0f;     // s (reverse::kDefaultLengthSeconds; the maximum, 20 s, means Full)
inline constexpr bool  rvsSync       = false;
inline constexpr int   rvsDivision   = 3;        // 1/2 (reverse::kSampleDivisionDefault)
inline constexpr float rvsFadeIn     = 10.0f;    // ms
inline constexpr float rvsFadeOut    = 10.0f;    // ms
inline constexpr bool  rvsLoop       = false;
inline constexpr float rvsXfade      = 30.0f;    // ms
// Sample Reverse is a playback mode, not an effect: choosing "Reverse" must sound reversed, not a forward / reverse
// blend. Deliberate deviation from brief §12 (50 %), one constant to change if the owner prefers 50 %.
inline constexpr float rvsMix        = 100.0f;   // % reverse share
inline constexpr bool  rfxOn         = false;
inline constexpr int   rfxDivision   = 3;        // 1/4 (reverse::kFxDivisionDefault)
inline constexpr bool  rfxSync       = true;
inline constexpr float rfxFreeMs     = 500.0f;   // ms
inline constexpr bool  rfxContinuous = false;
inline constexpr bool  rfxFadeIn     = true;
inline constexpr bool  rfxFadeOut    = false;
inline constexpr float rfxXfade      = 8.0f;     // ms
inline constexpr float rfxMix        = 50.0f;    // %
inline constexpr bool  rfxAlign      = false;
inline constexpr bool  rrvOn         = false;
inline constexpr float rrvMix        = 50.0f;    // %
inline constexpr float rrvLength     = 2.0f;     // s
inline constexpr bool  rrvSync       = false;
inline constexpr int   rrvDivision   = 2;        // 1/2 (reverse::kReverbDivisionDefault)
inline constexpr float rrvPredelay   = 0.0f;     // ms
inline constexpr float rrvTone       = 60.0f;    // %
inline constexpr float rrvFade       = 20.0f;    // %
}

// Parameters of the first releases whose default has changed since: the value they had by default then. Every saved
// project stores every parameter of its build (envCurve exists since 0.1.0), so a project keeps its own curve; this is
// what a phase 2 (state v1) project's instrument preset applied, and what a state or preset snapshot that lacks the
// parameter is taken to hold (setStateInformation). The effect switches have their own rule (off when absent).
struct LegacyDefault { const char* id; float value; };
inline constexpr LegacyDefault legacyDefaults[] = { { id::envCurve, 1.0f } };   // Exponential until the owner's defaults

// Every reverb / delay parameter id (tests, UI).
inline constexpr const char* effectIds[] = { id::revOn, id::revAlgo, id::revMix, id::revLength, id::revTone, id::revPredelay, id::revSize,
                                             id::revDamping, id::revWidth, id::revHQ, id::dlyOn, id::dlySync, id::dlyTimeMs, id::dlyDivision,
                                             id::dlyFeedback, id::dlyMix, id::dlyLowCut, id::dlyHighCut, id::dlyMode, id::dlyWidth };

// Every reverse parameter id (version hint 3; tests, UI reset). effectIds keeps only the reverb / delay ids: the
// migration of projects saved before the effects existed depends on that list.
inline constexpr const char* reverseIds[] = { id::rvsMode, id::rvsStart, id::rvsEnd, id::rvsLength, id::rvsSync, id::rvsDivision,
                                              id::rvsFadeIn, id::rvsFadeOut, id::rvsLoop, id::rvsXfade, id::rvsMix,
                                              id::rfxOn, id::rfxDivision, id::rfxSync, id::rfxFreeMs, id::rfxContinuous, id::rfxFadeIn,
                                              id::rfxFadeOut, id::rfxXfade, id::rfxMix, id::rfxAlign,
                                              id::rrvOn, id::rrvMix, id::rrvLength, id::rrvSync, id::rrvDivision, id::rrvPredelay,
                                              id::rrvTone, id::rrvFade };

juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

// Polyphony choices (index of the 'polyphony' choice parameter -> voices).
inline constexpr int polyphonyChoices[] = { 32, 64, 128, 256 };
}
