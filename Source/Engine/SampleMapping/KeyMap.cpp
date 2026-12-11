#include "KeyMap.h"
#include <map>
#include <set>

namespace swellkeys
{
void KeyMap::assignRanges (std::vector<Zone>& zones, const std::vector<int>& layerVelocity, int maxStretch)
{
    // Note zones and release zones are mapped independently, each with its own velocity layers
    // (distinct known velocities, ascending). Zones whose velocity is unknown (<= 0) form one extra
    // full-range group, so they answer every velocity instead of only the lowest layer.
    for (bool release : { false, true })
    {
        std::set<int> layerSet;
        for (size_t z = 0; z < zones.size(); ++z)
            if (zones[z].isRelease == release && layerVelocity[z] > 0) layerSet.insert (layerVelocity[z]);
        const std::vector<int> layers (layerSet.begin(), layerSet.end());
        const int numLayers = (int) layers.size();
        auto groupOf = [&] (int v) -> int   // -1 = unknown velocity (full range)
        {
            if (v <= 0) return -1;
            for (int i = 0; i < numLayers; ++i) if (layers[(size_t) i] == v) return i;
            return -1;
        };

        for (int group = -1; group < numLayers; ++group)
        {
            std::set<int> roots;
            for (size_t z = 0; z < zones.size(); ++z)
                if (zones[z].isRelease == release && groupOf (layerVelocity[z]) == group) roots.insert (zones[z].rootNote);
            if (roots.empty()) continue;
            std::vector<int> r (roots.begin(), roots.end());
            const int lo = juce::jmax (0, r.front() - maxStretch), hi = juce::jmin (127, r.back() + maxStretch);
            for (size_t z = 0; z < zones.size(); ++z)
            {
                auto& zone = zones[z];
                if (zone.isRelease != release || groupOf (layerVelocity[z]) != group) continue;
                const auto it = std::find (r.begin(), r.end(), zone.rootNote);
                const auto i = (size_t) std::distance (r.begin(), it);
                // Split points halfway between neighbours; on an exact tie the upper sample wins (pitched down).
                zone.loKey = (i == 0) ? lo : (r[i - 1] + zone.rootNote) / 2 + 1;
                zone.hiKey = (i + 1 == r.size()) ? hi : (zone.rootNote + r[i + 1]) / 2;
                if (i + 1 < r.size() && (r[i + 1] - zone.rootNote) % 2 == 0) zone.hiKey = (zone.rootNote + r[i + 1]) / 2 - 1;
                if (i > 0 && (zone.rootNote - r[i - 1]) % 2 == 0) zone.loKey = (r[i - 1] + zone.rootNote) / 2;
                if (group < 0) { zone.loVel = 1; zone.hiVel = 127; }
                else
                {
                    zone.loVel = (group == 0) ? 1 : layers[(size_t) group - 1] + 1;
                    zone.hiVel = (group + 1 >= numLayers) ? 127 : layers[(size_t) group];
                }
            }
        }
    }
}

void KeyMap::build (const std::vector<Zone>& zones)
{
    anyRelease = false;
    for (auto& v : byKey) v.clear();
    for (auto& v : releaseByKey) v.clear();
    for (size_t z = 0; z < zones.size(); ++z)
    {
        const auto& zone = zones[z];
        for (int k = juce::jlimit (0, 127, zone.loKey); k <= juce::jlimit (0, 127, zone.hiKey); ++k)
        {
            auto& list = zone.isRelease ? releaseByKey[(size_t) k] : byKey[(size_t) k];
            if ((int) list.size() < kMaxCandidates * 8) list.push_back ((int) z);
        }
        anyRelease |= zone.isRelease;
    }
}

int KeyMap::find (const std::vector<Zone>& zones, int key, int velocity, bool release, int* out) const
{
    if (! juce::isPositiveAndBelow (key, 128)) return 0;
    const auto& list = release ? releaseByKey[(size_t) key] : byKey[(size_t) key];
    int n = 0;
    for (auto z : list)
    {
        const auto& zone = zones[(size_t) z];
        if (velocity >= zone.loVel && velocity <= zone.hiVel && n < kMaxCandidates) out[n++] = z;
    }
    return n;
}
}
