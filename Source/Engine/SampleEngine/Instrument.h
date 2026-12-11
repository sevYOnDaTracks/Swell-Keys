#pragma once
#include "../SampleMapping/KeyMap.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace swellkeys
{
// Decoded audio of one sample, kept in RAM. 16-bit sources stay 16-bit (half the memory of float, lossless);
// other sources are stored as float. Planar, with zero padding around the data so the interpolator can read
// index-1 .. index+2 anywhere without bounds checks.
struct SampleData
{
    static constexpr int kPadBefore = 4, kPadAfter = 8;

    juce::HeapBlock<juce::int16> i16;
    juce::HeapBlock<float> f32;
    bool isInt16 = true;
    int numChannels = 0;
    juce::int64 numFrames = 0;      // frames of audio actually stored
    double sampleRate = 44100;
    juce::int64 startFrame = 0;     // playback starts here (leading silence skipped, non-destructive)
    juce::int64 endFrame = 0;       // playback ends here (exclusive)
    bool hasLoop = false;
    juce::int64 loopStart = 0, loopEnd = 0;
    juce::String relativePath;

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
    int lowestRoot = 0, highestRoot = 127;
    juce::StringArray missingFiles;  // listed in the UI, the rest of the instrument still plays

    size_t memoryBytes() const noexcept
    {
        size_t b = 0;
        for (auto& s : samples) b += s.bytes();
        return b;
    }
};
}
