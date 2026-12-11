#include "SampleReverse.h"

namespace swellkeys::reverse
{
double playbackIncrement (const SampleData& sample, const Zone& zone, int playedKey, float semis, double hostRate) noexcept
{
    if (hostRate <= 0.0 || sample.sampleRate <= 0.0) return 1.0;
    const double totalSemis = (double) (playedKey - zone.rootNote) - (double) zone.tuneCents * 0.01 + (double) semis;
    return sample.sampleRate / hostRate * std::exp2 (totalSemis / 12.0);
}

Segment computeSegment (const SampleData&, const SampleReverseParams&, double, double) noexcept
{
    // Scaffold stub (package A implements §1.1): no segment, so every voice plays Forward.
    return {};
}
}
