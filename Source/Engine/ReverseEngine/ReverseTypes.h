#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <cmath>

// Shared vocabulary of the Reverse features (phase 5, Documentation/PHASE5_DESIGN.md): playback modes, the note-length
// lists of the three reverse features and the tempo maths. Complete and read-only for the work packages.
// The order of every list is stable forever: choice parameters (host automation, presets, projects) store indexes.
namespace swellkeys::reverse
{
// ---- Sample Reverse playback mode (parameter rvsMode) ----
enum class Mode { forward = 0, reverse = 1, pingPong = 2 };
inline constexpr int kModeCount = 3;
inline constexpr std::array<const char*, kModeCount> kModeNames { "Forward", "Reverse", "Ping-Pong" };

inline Mode modeFromIndex (int index) noexcept { return (Mode) juce::jlimit (0, kModeCount - 1, index); }
inline const char* modeName (Mode m) noexcept { return kModeNames[(size_t) juce::jlimit (0, kModeCount - 1, (int) m)]; }

// ---- Note lengths ----
// 'count' is in quarter notes when 'bars' is false (1/4 = 1, 1/2 = 2, 1/16 = 0.25), in bars when it is true.
// A count of 0 is the "Free" entry (the length comes from a time parameter instead of the tempo).
struct NoteLength
{
    const char* name;
    float count;
    bool bars;
};

// Tempo Reverse FX (rfxDivision).
inline constexpr std::array<NoteLength, 9> kFxDivisions { {
    { "1/32", 0.125f, false }, { "1/16", 0.25f, false }, { "1/8", 0.5f, false }, { "1/4", 1.0f, false }, { "1/2", 2.0f, false },
    { "1 Bar", 1.0f, true }, { "2 Bars", 2.0f, true }, { "4 Bars", 4.0f, true }, { "Free", 0.0f, false } } };
inline constexpr int kFxDivisionFree = 8;
inline constexpr int kFxDivisionDefault = 3;        // 1/4

// Sample Reverse length when synced (rvsDivision).
inline constexpr std::array<NoteLength, 7> kSampleDivisions { {
    { "1/16", 0.25f, false }, { "1/8", 0.5f, false }, { "1/4", 1.0f, false }, { "1/2", 2.0f, false },
    { "1 Bar", 1.0f, true }, { "2 Bars", 2.0f, true }, { "4 Bars", 4.0f, true } } };
inline constexpr int kSampleDivisionDefault = 3;    // 1/2

// Reverse Reverb length when synced (rrvDivision).
inline constexpr std::array<NoteLength, 5> kReverbDivisions { {
    { "1/8", 0.5f, false }, { "1/4", 1.0f, false }, { "1/2", 2.0f, false }, { "1 Bar", 1.0f, true }, { "2 Bars", 2.0f, true } } };
inline constexpr int kReverbDivisionDefault = 2;    // 1/2

// ---- Tempo ----
inline constexpr double kMinBpm = 30.0, kMaxBpm = 300.0, kFallbackBpm = 120.0;
// Sample Reverse length: the parameter's maximum means "Full" (the whole reversible window).
inline constexpr float kLengthFullSeconds = 20.0f;
inline constexpr float kDefaultLengthSeconds = 3.0f;

// Host tempo made safe: limited to 30..300 BPM, 120 when missing or invalid.
inline double sanitiseBpm (double bpm) noexcept
{
    return (std::isfinite (bpm) && bpm > 0.0) ? juce::jlimit (kMinBpm, kMaxBpm, bpm) : kFallbackBpm;
}

// Time signature made safe: numerator 1..32, denominator a power of two 1..32; anything else gives 4/4.
inline void sanitiseTimeSig (int& num, int& den) noexcept
{
    const bool denOk = den >= 1 && den <= 32 && (den & (den - 1)) == 0;
    if (num < 1 || num > 32 || ! denOk) { num = 4; den = 4; }
}

// Length in quarter notes. A bar lasts num * 4 / den quarter notes (6/8: 3 quarters). Free entries give 0.
inline double beatsFor (const NoteLength& n, int num = 4, int den = 4) noexcept
{
    sanitiseTimeSig (num, den);
    return n.bars ? (double) n.count * (double) num * 4.0 / (double) den : (double) n.count;
}

// Length in seconds at 'bpm' (sanitised). Free entries give 0.
inline double secondsFor (const NoteLength& n, double bpm, int num = 4, int den = 4) noexcept
{
    return beatsFor (n, num, den) * 60.0 / sanitiseBpm (bpm);
}
}
