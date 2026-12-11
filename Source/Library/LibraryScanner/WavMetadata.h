#pragma once
#include <juce_core/juce_core.h>

namespace swellkeys
{
// Header-only read of a sample file (no audio data): format, length, and mapping chunks.
// WAV: 'fmt ', 'data', 'smpl' (unity note, fine tune, loops), 'inst' (key / velocity range).
// AIFF: 'COMM', 'SSND', 'INST' (base note, key / velocity range) and 'MARK' loops.
struct SampleFileInfo
{
    bool ok = false;
    juce::String error;
    juce::String container;           // "WAV", "AIFF", "FLAC"
    int numChannels = 0;
    int bitsPerSample = 0;
    bool isFloat = false;
    double sampleRate = 0;
    juce::int64 numFrames = 0;

    int unityNote = -1;               // from smpl / inst / INST
    double fineTuneCents = 0;        // recorded pitch above unityNote, in cents (smpl semantics)
    int lowKey = -1, highKey = -1, lowVel = -1, highVel = -1;  // from inst / INST when meaningful
    bool hasLoop = false;
    juce::int64 loopStart = 0, loopEnd = 0;   // frames, end exclusive
    int loopType = 0;                         // 0 forward, 1 ping-pong, 2 reverse
};

SampleFileInfo readSampleFileInfo (const juce::File&);
bool isSupportedAudioFile (const juce::File&);
}
