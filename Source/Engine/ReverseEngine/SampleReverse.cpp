#include "SampleReverse.h"

namespace swellkeys::reverse
{
double playbackIncrement (const SampleData& sample, const Zone& zone, int playedKey, float semis, double hostRate) noexcept
{
    if (hostRate <= 0.0 || sample.sampleRate <= 0.0) return 1.0;
    const double totalSemis = (double) (playedKey - zone.rootNote) - (double) zone.tuneCents * 0.01 + (double) semis;
    return sample.sampleRate / hostRate * std::exp2 (totalSemis / 12.0);
}

juce::int64 usefulEndOf (const SampleData& sample) noexcept
{
    // A useful end that leaves less than 64 frames after the playback start is not trusted (unknown or degenerate).
    const auto u = sample.usefulEndFrame > sample.startFrame + 64 ? sample.usefulEndFrame : sample.endFrame;
    return juce::jmin (u, sample.endFrame);
}

juce::int64 residentLimitOf (const SampleData& sample) noexcept
{
    // Streamed: the last Hermite tap (index + 2) must stay inside the resident block.
    return sample.isStreamed() ? juce::jmax<juce::int64> (0, sample.numFrames - 3) : sample.endFrame;
}

namespace
{
// Length of the reverse in source frames: synced division, Full or seconds, in host time x hostRate x inc0.
double lengthFrames (const SampleReverseParams& p, double inc0, double hostRate, double fullFrames) noexcept
{
    if (p.sync)
    {
        const auto& d = kSampleDivisions[(size_t) juce::jlimit (0, (int) kSampleDivisions.size() - 1, p.division)];
        return secondsFor (d, p.bpm, p.timeSigNum, p.timeSigDen) * hostRate * inc0;
    }
    if (p.isFull()) return fullFrames;
    const double seconds = std::isfinite (p.lengthSeconds) ? juce::jmax (0.0, (double) p.lengthSeconds) : (double) kDefaultLengthSeconds;
    return seconds * hostRate * inc0;
}
}

Segment computeSegment (const SampleData& sample, const SampleReverseParams& p, double inc0, double hostRate) noexcept
{
    Segment s;
    if (sample.numFrames <= 0 || sample.numChannels <= 0) return s;

    const auto usefulEnd = usefulEndOf (sample);
    const auto residentLimit = residentLimitOf (sample);
    s.windowLo = juce::jmax<juce::int64> (0, sample.startFrame);
    s.windowHi = juce::jmax (s.windowLo, juce::jmin (usefulEnd, residentLimit));
    s.clampedByResidency = sample.isStreamed() && residentLimit < usefulEnd;
    if (! (hostRate > 0.0) || ! (inc0 > 0.0) || ! std::isfinite (inc0)) return s;

    const double L = (double) (s.windowHi - s.windowLo);
    if (L < (double) kMinSegmentFrames) return s;

    auto pct = [] (float v, float lo, float hi, float fallback) { return std::isfinite (v) ? juce::jlimit (lo, hi, v) : fallback; };
    const float startPct = pct (p.startPct, 0.0f, 95.0f, 0.0f);
    float endPct = pct (p.endPct, 5.0f, 100.0f, 100.0f);
    if (endPct < startPct + 5.0f) endPct = juce::jmin (100.0f, startPct + 5.0f);   // no coupling: the page shows it red

    s.segLo = (double) s.windowLo + (double) startPct * L / 100.0;
    const double segTop = (double) s.windowLo + (double) endPct * L / 100.0;
    const double len = lengthFrames (p, inc0, hostRate, segTop - s.segLo);
    s.segHi = juce::jmin (segTop, s.segLo + (std::isfinite (len) ? juce::jmax (0.0, len) : 0.0));
    s.valid = s.segHi - s.segLo >= (double) kMinSegmentFrames;
    return s;
}
}
