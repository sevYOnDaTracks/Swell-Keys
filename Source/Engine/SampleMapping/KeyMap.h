#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <vector>

namespace swellkeys
{
// One playable region: a sample, the keys and velocities it answers, its root and round-robin slot.
struct Zone
{
    int sampleIndex = -1;
    int rootNote = 60;
    float tuneCents = 0;       // from the smpl chunk / metadata
    int loKey = 0, hiKey = 127;
    int loVel = 1, hiVel = 127;
    int roundRobin = 0;        // 0 = no round robin
    bool isRelease = false;    // release trigger (played on note-off)
};

// Lookup table built once per instrument (loader thread). The audio thread only reads it.
class KeyMap
{
public:
    // Fills loKey / hiKey / loVel / hiVel of 'zones' from their roots and layer velocities:
    // every key goes to the nearest sampled root of its layer (ties: the higher root, pitched down),
    // up to 'maxStretch' semitones beyond the outermost samples. Velocity layers split at the layer values.
    static void assignRanges (std::vector<Zone>& zones, const std::vector<int>& layerVelocity, int maxStretch);

    void build (const std::vector<Zone>& zones);

    // Candidates for (key, velocity): fills 'out' (capacity kMaxCandidates), returns the count. No allocation.
    static constexpr int kMaxCandidates = 16;
    int find (const std::vector<Zone>& zones, int key, int velocity, bool release, int* out) const;
    bool hasReleaseZones() const noexcept { return anyRelease; }

private:
    std::array<std::vector<int>, 128> byKey, releaseByKey;
    bool anyRelease = false;
};
}
