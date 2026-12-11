#pragma once
#include "../SampleMapping/KeyMap.h"
#include "../Streaming/DiskStreamer.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <optional>
#include <cmath>

namespace swellkeys
{
// Decoded audio of one sample, kept in RAM. 16-bit sources stay 16-bit (half the memory of float, lossless);
// other sources are stored as float. Planar, with zero padding around the data so the interpolator can read
// index-1 .. index+2 anywhere without bounds checks.
// A streamed sample ('stream' set) only keeps frames [0, numFrames) in RAM: the playback start plus the preload.
// The voice reads frames [numFrames, endFrame) from a DiskStreamer channel.
struct SampleData
{
    static constexpr int kPadBefore = 4, kPadAfter = 8;

    juce::HeapBlock<juce::int16> i16;
    juce::HeapBlock<float> f32;
    bool isInt16 = true;
    int numChannels = 0;
    juce::int64 numFrames = 0;      // frames of audio actually stored in RAM (streamed: the resident part only)
    double sampleRate = 44100;
    juce::int64 startFrame = 0;     // playback starts here (leading silence skipped, non-destructive)
    juce::int64 endFrame = 0;       // playback ends here (exclusive); the file length, also when streamed
    // Last useful frame for Sample Reverse (exclusive): last frame >= -60 dB under the peak + 10 ms. 0 = unknown: use
    // endFrame. Set by the loader (phase 5, package A).
    juce::int64 usefulEndFrame = 0;
    bool hasLoop = false;
    juce::int64 loopStart = 0, loopEnd = 0;
    juce::String relativePath;
    StreamSource::Ptr stream;       // set: the rest of the file is streamed from disk (never for looped samples)

    bool isStreamed() const noexcept { return stream != nullptr; }
    const juce::int16* channel16 (int c) const noexcept { return i16.get() + (size_t) juce::jmin (c, numChannels - 1) * (size_t) stride() + kPadBefore; }
    const float* channel32 (int c) const noexcept       { return f32.get() + (size_t) juce::jmin (c, numChannels - 1) * (size_t) stride() + kPadBefore; }
    juce::int64 stride() const noexcept { return numFrames + kPadBefore + kPadAfter; }
    size_t bytes() const noexcept { return (size_t) stride() * (size_t) numChannels * (isInt16 ? 2u : 4u); }
};

// A fully loaded, immutable instrument. Created on a background thread, then handed to the audio thread.
// Reference counted: it is only ever destroyed off the audio thread.
class Instrument : public juce::ReferenceCountedObject
{
public:
    using Ptr = juce::ReferenceCountedObjectPtr<Instrument>;

    juce::String id, displayName, categoryDisplay;
    std::vector<SampleData> samples;
    std::vector<Zone> zones;
    KeyMap keyMap;
    float levelGain = 1.0f;          // loudness matching between instruments (see InstrumentLoader)
    float levelGainDb = 0.0f;
    float loudnessDb = -150.0f;          // matched loudness: median attack RMS of the middle notes after the level gain
    float loudPlayingPeakDb = -150.0f;   // estimated peak of loud chords / clusters / arpeggios after the level gain
    float headroomCutDb = 0.0f;          // how much that estimate lowered the level below the loudness match
    int lowestRoot = 0, highestRoot = 127;
    juce::StringArray missingFiles;  // listed in the UI, the rest of the instrument still plays
    // Seconds kept resident after each streamed sample's start for Sample Reverse (LoadOptions::reverseResidentSeconds,
    // after the memory guard). 0 = not a reverse-resident version (reverse heads clamp to the normal resident part).
    double reverseResidentSeconds = 0.0;
    // Held while the instrument has streamed samples: keeps the process-wide streamer (and its channels) alive.
    std::optional<juce::SharedResourcePointer<DiskStreamer>> streamer;

    // RAM used by the samples (for streamed samples, the resident part only).
    size_t memoryBytes() const noexcept
    {
        size_t b = 0;
        for (auto& s : samples) b += s.bytes();
        return b;
    }
    // Longest a release-trigger voice can sound, in seconds: such a voice plays its sample to the end (no envelope
    // release), at the lowest pitch its zone allows (keys below the root slow it down). 0 without release zones.
    double longestReleaseTriggerSeconds() const noexcept
    {
        double longest = 0.0;
        for (auto& z : zones)
        {
            if (! z.isRelease || ! juce::isPositiveAndBelow (z.sampleIndex, (int) samples.size())) continue;
            const auto& s = samples[(size_t) z.sampleIndex];
            if (s.sampleRate <= 0) continue;
            const double lowestSemis = (double) (juce::jlimit (0, 127, z.loKey) - z.rootNote) - (double) z.tuneCents * 0.01;
            const double speed = std::exp2 (lowestSemis / 12.0);
            longest = juce::jmax (longest, (double) (s.endFrame - s.startFrame) / (s.sampleRate * speed));
        }
        return longest;
    }
    int streamedSampleCount() const noexcept
    {
        int n = 0;
        for (auto& s : samples) n += s.isStreamed();
        return n;
    }
};
}
