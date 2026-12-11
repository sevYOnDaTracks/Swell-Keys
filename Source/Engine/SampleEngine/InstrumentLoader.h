#pragma once
#include "Instrument.h"
#include "../../Library/LibraryScanner/LibraryModel.h"
#include <atomic>
#include <functional>

namespace swellkeys
{
enum class StreamingMode { off, automatic, always };

struct LoadOptions
{
    // Disk streaming (see Documentation/PHASE3_DESIGN.md §5). Looped samples always stay fully in RAM.
    StreamingMode streaming = StreamingMode::automatic;
    int preloadFrames = 65536;                          // frames kept in RAM from each sample's playback start
    juce::int64 streamAboveBytes = (juce::int64) 512 * 1024 * 1024;   // automatic: stream instruments bigger than this (decoded)

    int maxStretchSemitones = 24;           // keys beyond the sampled range are transposed this far at most
    bool loudnessMatch = true;              // bring every instrument to the same attack loudness
    float targetAttackRmsDb = -25.0f;       // reference loudness of a single note (calibrated, see docs)
    float maxPeakAfterGainDb = -6.0f;       // never push the loudest note above this
    float maxGainDb = 12.0f;                // limits of the loudness correction
    bool trimLeadingSilence = true;         // start playback at the analysed onset (files untouched)
};

struct LoadResult
{
    Instrument::Ptr instrument;
    juce::String error;                     // empty on success
    std::vector<std::pair<juce::String, SampleAnalysis>> analyses;   // fresh analysis results for the index cache
};

// Decodes every sample of 'entry' into RAM and builds the zones. Runs on a background thread.
// 'cancel' is polled between files; 'progress' receives 0..1.
LoadResult loadInstrument (const InstrumentEntry& entry, const juce::File& libraryRoot, const LoadOptions&,
                           std::function<bool()> cancel, std::atomic<float>* progress);

// Builds the zones / key map / level of an instrument whose samples are already filled (also used by tests).
void finaliseInstrument (Instrument&, const std::vector<int>& sampleRoots, const std::vector<int>& sampleVelocities,
                         const std::vector<int>& sampleRoundRobins, const std::vector<bool>& sampleIsRelease,
                         const std::vector<float>& sampleTuneCents, const std::vector<SampleAnalysis>&, const LoadOptions&);
}
