#pragma once
#include "../../Library/LibraryScanner/LibraryModel.h"

namespace juce { class AudioFormatReader; }

namespace swellkeys
{
// Offline analysis of a decoded sample (never on the audio thread).
// channels: planar float data, numFrames each.
SampleAnalysis analyseSample (const float* const* channels, int numChannels, juce::int64 numFrames, double sampleRate, int rootNote);

// Sample Reverse useful end (SampleAnalysis::usefulEndFrame): a frame is useful when max |channel| reaches
// max (peak - 60 dB, -90 dBFS); the useful end is the last such frame + 1 + 10 ms of post-roll, at most the length.
float usefulEndThreshold (float peakGain) noexcept;
juce::int64 usefulEndPostRoll (double sampleRate) noexcept;

// Same value computed from the end of a file (an index analysis written before phase 5 has no "uend"): the reader
// is read backwards from its end in 65536-frame chunks until a useful frame is found, so only the tail is decoded.
// 'peakDb' is the cached analysis peak. Returns 0 (unknown) if the file cannot be read. Background threads only.
// 'chunksRead' (optional) receives the number of chunks decoded (tests).
juce::int64 computeUsefulEndFromTail (juce::AudioFormatReader&, float peakDb, int* chunksRead = nullptr);
inline constexpr int kUsefulEndChunkFrames = 65536;

// YIN fundamental estimate on a mono segment. Returns Hz (0 if none) and sets confidence (0..1).
float detectPitchYin (const float* mono, int numSamples, double sampleRate, float minHz, float maxHz, float& confidence);
}
