#pragma once
#include "../../Library/LibraryScanner/LibraryModel.h"

namespace swellkeys
{
// Offline analysis of a decoded sample (never on the audio thread).
// channels: planar float data, numFrames each.
SampleAnalysis analyseSample (const float* const* channels, int numChannels, juce::int64 numFrames, double sampleRate, int rootNote);

// YIN fundamental estimate on a mono segment. Returns Hz (0 if none) and sets confidence (0..1).
float detectPitchYin (const float* mono, int numSamples, double sampleRate, float minHz, float maxHz, float& confidence);
}
