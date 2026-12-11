#pragma once
#include "ReverseTypes.h"
#include "../SampleEngine/Instrument.h"

// Sample Reverse (phase 5, package A): the reverse / ping-pong read heads of a voice. The playback maths are pure
// functions shared by the voice and the Reverse page, so the page draws exactly what the voice will read.
// See Documentation/PHASE5_DESIGN.md §1.
//
// SCAFFOLD STATE: computeSegment() returns an invalid segment (every voice plays Forward); package A implements it
// together with the voice heads. playbackIncrement() is complete.
namespace swellkeys::reverse
{
// Filled by the processor every block (VoiceManager::Settings::reverse), latched by a voice at note-on, except 'mix'
// which is live (smoothed per voice).
struct SampleReverseParams
{
    Mode mode = Mode::forward;
    float startPct = 0.0f, endPct = 100.0f;
    bool sync = false;
    float lengthSeconds = kDefaultLengthSeconds;    // >= kLengthFullSeconds - 0.05 means Full
    int division = kSampleDivisionDefault;          // index into kSampleDivisions (used when sync)
    float fadeInMs = 10.0f, fadeOutMs = 10.0f;
    bool loop = false;
    float crossfadeMs = 30.0f;
    float mix = 1.0f;                               // 0 = forward only .. 1 = reverse only (live, smoothed)
    double bpm = 120.0;
    int timeSigNum = 4, timeSigDen = 4;

    bool isFull() const noexcept { return lengthSeconds >= kLengthFullSeconds - 0.05f; }
};

// What the reverse head of a voice reads, in source frames.
struct Segment
{
    bool valid = false;
    juce::int64 windowLo = 0, windowHi = 0;   // reversible window
    double segLo = 0.0, segHi = 0.0;          // what the reverse head reads (segHi -> segLo)
    bool clampedByResidency = false;          // streamed sample: window shortened to the resident part
};

// Source frames per host sample at note-on: sample rate ratio x 2^((playedKey - root - tune/100 + semis) / 12).
double playbackIncrement (const SampleData&, const Zone&, int playedKey, float semis, double hostRate) noexcept;

// The segment a voice started with these parameters reads (inc0 = playbackIncrement at note-on).
Segment computeSegment (const SampleData&, const SampleReverseParams&, double inc0, double hostRate) noexcept;
}
