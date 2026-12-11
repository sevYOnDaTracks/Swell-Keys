#include "TempoReverseEngine.h"
#include <cmath>
#include <limits>

// Tempo Reverse FX, package B of phase 5: Documentation/PHASE5_DESIGN.md §2 (behaviour in the header).
namespace swellkeys::fx
{
namespace
{
constexpr double kEpsSamples = 1.0e-4;               // a grid boundary that falls within this of a sample lands on it
constexpr juce::int64 kKeyScale = juce::int64 (1) << 20;
constexpr double kJumpBeats = 1.0 / 64.0;
constexpr float kHalfPi = juce::MathConstants<float>::halfPi, kPi = juce::MathConstants<float>::pi;

inline float dryLaw (float mix) noexcept { return juce::jmin (1.0f, 2.0f * (1.0f - mix)); }   // same law as EffectsChain
inline float wetLaw (float mix) noexcept { return juce::jmin (1.0f, 2.0f * mix); }

inline juce::int64 floorDiv (juce::int64 a, juce::int64 b) noexcept
{
    const auto q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

TempoReverseSettings sanitise (const TempoReverseSettings& in) noexcept
{
    auto s = in;
    s.division = juce::jlimit (0, (int) reverse::kFxDivisions.size() - 1, s.division);
    s.freeMs = std::isfinite (s.freeMs) ? juce::jlimit (10.0f, 16000.0f, s.freeMs) : 500.0f;
    s.crossfadeMs = std::isfinite (s.crossfadeMs) ? juce::jlimit (1.0f, 50.0f, s.crossfadeMs) : 8.0f;
    s.mix = std::isfinite (s.mix) ? juce::jlimit (0.0f, 1.0f, s.mix) : 0.5f;
    return s;
}
}

//==============================================================================
void TempoReverseEngine::prepare (double sampleRate)
{
    sr = (sampleRate > 0.0 && std::isfinite (sampleRate)) ? sampleRate : 48000.0;
    maxSegSamples = (juce::int64) std::ceil (kMaxSegmentSeconds * sr);
    maxXfadeSamples = (int) std::ceil (kMaxCrossfadeSeconds * sr);
    maxAlignSamples = (int) std::llround (kMaxAlignSeconds * sr);
    // Two segments (the one being captured and the one being played) plus both crossfade margins, plus slack.
    ringSize = 2 * maxSegSamples + 2 * (juce::int64) maxXfadeSamples + 8192;
    ring.assign ((size_t) ringSize * 2, 0.0f);
    gateRing.assign ((size_t) ringSize, 0);
    for (size_t i = 0; i < gateLut.size(); ++i) gateLut[i] = (float) i / 255.0f;
    gate.reset (sr, kGateSeconds);
    dryGainS.reset (sr, 0.03);
    wetGainS.reset (sr, 0.03);
    dryGlideLen = juce::jmax (1, (int) std::lround (kDryDelayGlideSeconds * sr));
    prepared = true;
    reset();
}

void TempoReverseEngine::reset() noexcept
{
    // The ring is not cleared (it may be tens of MB): every read is limited to what was written since the reset.
    t = 0;
    running = false;
    idle = false;
    historyStart = dryValidFrom = 0;
    lastOpenT = lastLoudT = -1;
    silentRun = idleSkipped = 0;
    for (auto& pb : playbacks) pb.active = false;
    mode = GridMode::none;
    segStart = 0;
    segLen = 1;
    keyInitPending = true;
    armed = captureActive = false;
    dryFrom = dryTo = 0;
    dryGlidePos = -1;
    prevPlayingPpq = jumpPending = startPending = false;
    blockOffset = 0;
    numNotes = noteCursor = 0;
    gate.setCurrentAndTargetValue (0.0f);
    phase.store (0.0f, std::memory_order_relaxed);
}

double TempoReverseEngine::segmentSeconds (const TempoReverseSettings& in, double bpm, int numerator, int denominator) noexcept
{
    const auto s = sanitise (in);
    const double seconds = s.division == reverse::kFxDivisionFree
                               ? (double) s.freeMs * 0.001
                               : reverse::secondsFor (reverse::kFxDivisions[(size_t) s.division], bpm, numerator, denominator);
    return juce::jlimit (kMinSegmentSeconds, kMaxSegmentSeconds, seconds);
}

double TempoReverseEngine::gridBpm (double bpm) noexcept
{
    // The PPQ advances at the host's real tempo: only made finite, positive and within 1..3000 BPM (not 30..300).
    return (std::isfinite (bpm) && bpm > 0.0) ? juce::jlimit (1.0, 3000.0, bpm) : reverse::kFallbackBpm;
}

double TempoReverseEngine::gridSegmentSeconds (const TempoReverseSettings& in, double bpm, int numerator, int denominator) noexcept
{
    const auto s = sanitise (in);
    const double seconds = s.division == reverse::kFxDivisionFree
                               ? (double) s.freeMs * 0.001
                               : reverse::beatsFor (reverse::kFxDivisions[(size_t) s.division], numerator, denominator) * 60.0 / gridBpm (bpm);
    return juce::jlimit (kMinSegmentSeconds, kMaxSegmentSeconds, seconds);
}

double TempoReverseEngine::effectiveSegmentSeconds (const TempoReverseSettings& s, double bpm, int numerator, int denominator) noexcept
{
    return s.align ? gridSegmentSeconds (s, bpm, numerator, denominator) : segmentSeconds (s, bpm, numerator, denominator);
}

int TempoReverseEngine::latencySamplesFor (const TempoReverseSettings& s, double bpm, int numerator, int denominator, double sampleRate) noexcept
{
    if (! s.on || ! s.align || ! (sampleRate > 0.0)) return 0;
    // The same tempo as the grid (G1), so that the reported latency is exactly one grid segment at any host tempo.
    const double seconds = gridSegmentSeconds (s, bpm, numerator, denominator);
    if (seconds > kMaxAlignSeconds + 1.0e-9) return 0;   // Grid Align needs a segment of 4 s or less
    return (int) std::llround (seconds * sampleRate);
}

int TempoReverseEngine::activePlaybacks() const noexcept
{
    int count = 0;
    for (auto& pb : playbacks) count += pb.active ? 1 : 0;
    return count;
}

//==============================================================================
void TempoReverseEngine::beginBlock (const FxContext& ctx, int numSamples) noexcept
{
    transport = ctx.transport;
    blockLatency = ctx.alignLatencySamples;
    blockOffset = 0;
    noteCursor = 0;
    numNotes = 0;
    if (ctx.noteOnOffsets != nullptr)
        for (int i = 0; i < juce::jmin (ctx.numNoteOns, FxContext::kMaxNoteOns); ++i)
        {
            // Kept ascending (insertion), whatever the caller sends.
            int v = juce::jlimit (0, juce::jmax (0, numSamples - 1), ctx.noteOnOffsets[i]), k = numNotes++;
            while (k > 0 && notes[(size_t) k - 1] > v) { notes[(size_t) k] = notes[(size_t) k - 1]; --k; }
            notes[(size_t) k] = v;
        }

    num = transport.timeSigNum;
    den = transport.timeSigDen;
    reverse::sanitiseTimeSig (num, den);
    // The PPQ advances at the host's real tempo (only made finite and positive): the segment lengths use the sanitised one.
    bpmReal = gridBpm (transport.bpm);
    spb = 60.0 * sr / bpmReal;

    playingPpq = transport.playing && transport.hasPpq && std::isfinite (transport.ppqAtBlockStart);
    jumpPending = startPending = false;
    if (playingPpq)
    {
        const double p0 = transport.ppqAtBlockStart;
        if (prevPlayingPpq) jumpPending = std::abs (p0 - predictedPpq) > kJumpBeats;
        else startPending = true;
        predictedPpq = p0 + (double) numSamples * bpmReal / (60.0 * sr);

        const double barBeats = (double) num * 4.0 / (double) den;
        barStart0 = (transport.hasBarStart && std::isfinite (transport.barStartPpq)) ? transport.barStartPpq : std::floor (p0 / barBeats) * barBeats;
        barIdx0 = transport.hasBarCount ? transport.barCount : (juce::int64) std::llround (barStart0 / barBeats);
        q0 = (p0 - barStart0) * spb;
    }
    prevPlayingPpq = playingPpq;
}

//==============================================================================
void TempoReverseEngine::wake (const TempoReverseSettings& s, int latency) noexcept
{
    running = true;
    idle = false;
    historyStart = dryValidFrom = t;   // never play audio recorded before the sleep
    lastOpenT = lastLoudT = -1;
    silentRun = idleSkipped = 0;
    for (auto& pb : playbacks) pb.active = false;
    gate.setCurrentAndTargetValue (0.0f);
    dryGainS.setCurrentAndTargetValue (dryLaw (s.mix));
    wetGainS.setCurrentAndTargetValue (wetLaw (s.mix));
    dryFrom = dryTo = latency;
    dryGlidePos = -1;
    mode = GridMode::none;              // the grid restarts at the first sample
    jumpPending = startPending = false;
}

void TempoReverseEngine::restartGrid (GridMode m, juce::int64 segSamples) noexcept
{
    mode = m;
    segStart = t;
    segLen = segSamples;
    keyInitPending = true;
    armed = false;
    captureActive = false;
    idleSkipped = 0;
}

void TempoReverseEngine::endAllPlaybacks (int xfadeSamples) noexcept
{
    for (auto& pb : playbacks)
        if (pb.active && t < pb.endT)
        {
            pb.endT = t;
            pb.xfade = xfadeSamples;
        }
}

void TempoReverseEngine::startPlayback (juce::int64 len, int xfadeSamples, const TempoReverseSettings& s) noexcept
{
    len = juce::jmin (len, maxSegSamples);
    if (len < 1) return;
    const int xf = (int) juce::jlimit<juce::int64> (1, (juce::int64) maxXfadeSamples, juce::jmin ((juce::int64) xfadeSamples, len / 2));
    endAllPlaybacks (xf);   // the outgoing playback fades out while this one fades in (equal power)

    Playback* slot = nullptr;
    for (auto& pb : playbacks) if (! pb.active) { slot = &pb; break; }
    if (slot == nullptr)   // all busy (segments shorter than the crossfades): replace the one furthest into its fade
    {
        slot = &playbacks[0];
        for (auto& pb : playbacks) if (pb.endT < slot->endT) slot = &pb;
    }
    const auto minFade = (juce::int64) std::lround (0.005 * sr);
    auto fadeLen = [&] (double share) { return (int) juce::jlimit<juce::int64> (1, len, juce::jmax (minFade, (juce::int64) std::llround (share * (double) len))); };
    slot->active = true;
    slot->startT = t;
    slot->len = len;
    slot->endT = t + len;
    slot->validFrom = historyStart;
    slot->xfade = slot->xfadeIn = xf;
    slot->fadeInLen = s.fadeIn ? fadeLen (0.30) : 0;
    slot->fadeOutLen = s.fadeOut ? fadeLen (0.15) : 0;
}

bool TempoReverseEngine::pendingAudio (juce::int64 lastAudibleT, bool continuous, bool futureNotes) const noexcept
{
    if (lastAudibleT < 0) return false;
    for (auto& pb : playbacks)
    {
        if (! pb.active) continue;
        const auto lowest = pb.startT - 1 - (pb.endT - pb.startT + pb.xfade);   // the last position it will read
        if (lowest <= lastAudibleT && lastAudibleT >= pb.validFrom) return true;
    }
    const auto margin = (juce::int64) maxXfadeSamples;
    switch (mode)
    {
        case GridMode::grid:         return (continuous || armed || futureNotes) && segStart - margin <= lastAudibleT;
        case GridMode::freeRun:      return segStart - margin <= lastAudibleT;
        case GridMode::noteAnchored: return (captureActive && captureStart - margin <= lastAudibleT) || (futureNotes && t - margin <= lastAudibleT);
        case GridMode::none:         return false;
    }
    return false;
}

juce::int64 TempoReverseEngine::gridKey (double q, double& posInSegment) const noexcept
{
    const double barsAhead = std::floor ((q + kEpsSamples) / barSamples);
    const auto bar = barIdx0 + (juce::int64) barsAhead;
    const double posInBar = q - barsAhead * barSamples;
    juce::int64 group = bar;
    double posInGroup = posInBar;
    if (divInBars && groupBars > 1)
    {
        group = floorDiv (bar, groupBars);
        posInGroup = (double) (bar - group * groupBars) * barSamples + posInBar;
    }
    const double idxD = std::floor ((posInGroup + kEpsSamples) / segSamplesG);
    posInSegment = posInGroup - idxD * segSamplesG;
    return group * kKeyScale + juce::jlimit<juce::int64> (0, kKeyScale - 1, (juce::int64) idxD);
}

void TempoReverseEngine::resumeFromIdle (int offset, juce::int64 segSamples) noexcept
{
    // While idle the ring time stood still and only silence came in, and nothing audible was left to play. Resuming
    // puts the grid back where it would be had the engine run all along: the history before now is silence (read as
    // such through historyStart), and the current segment started where the grid says, so lengths and fades match.
    historyStart = t;
    switch (mode)
    {
        case GridMode::grid:
        {
            // The segment started at its grid edge, or later when the grid (re)started inside it (transport start, jump).
            double posInSeg = 0.0;
            currentKey = gridKey (q0 + (double) offset, posInSeg);
            keyInitPending = false;
            const auto sinceEdge = juce::jlimit<juce::int64> (0, maxSegSamples, (juce::int64) std::floor (posInSeg + kEpsSamples));
            segStart = t - juce::jmin (sinceEdge, (t - segStart) + idleSkipped);
            break;
        }
        case GridMode::freeRun:
        {
            auto elapsed = (t - segStart) + idleSkipped;
            if (elapsed >= segLen)
            {
                elapsed -= segLen;
                segLen = segSamples;
                elapsed %= segLen;
            }
            segStart = t - elapsed;
            break;
        }
        case GridMode::noteAnchored:
        case GridMode::none:
            break;
    }
    idleSkipped = 0;
}

//==============================================================================
void TempoReverseEngine::process (float* l, float* r, int n, const TempoReverseSettings& settingsIn) noexcept
{
    if (! prepared || n <= 0) return;
    const int offset0 = blockOffset;
    blockOffset = blockOffset > std::numeric_limits<int>::max() - n ? blockOffset : blockOffset + n;   // beginBlock resets it
    const auto s = sanitise (settingsIn);
    const int latency = juce::jlimit (0, maxAlignSamples, blockLatency);

    if (! running)
    {
        if (! s.on && latency == 0) return;   // asleep: untouched (bit-exact)
        wake (s, latency);
    }

    // Grid Align: the free-running segments (G2) use the grid's tempo too, so they match the reported latency.
    const double segSec = effectiveSegmentSeconds (s, transport.bpm, num, den);
    const auto segSamples = juce::jlimit<juce::int64> (1, maxSegSamples, (juce::int64) std::llround (segSec * sr));
    const int xfadeSamples = juce::jlimit (1, maxXfadeSamples, (int) std::lround ((double) s.crossfadeMs * 0.001 * sr));
    gate.setTargetValue (s.on ? 1.0f : 0.0f);
    dryGainS.setTargetValue (dryLaw (s.mix));
    wetGainS.setTargetValue (wetLaw (s.mix));
    if (latency != dryTo)
    {
        // Grid Align latency changed: glide the dry delay (from the delay currently dominant).
        dryFrom = (dryGlidePos >= 0 && dryGlidePos * 2 >= dryGlideLen) ? dryTo : dryFrom;
        if (dryGlidePos < 0) dryFrom = dryTo;
        dryTo = latency;
        dryGlidePos = 0;
    }

    // Grid of this sub-block.
    const bool useGrid = s.sync && s.division != reverse::kFxDivisionFree && playingPpq;
    const GridMode want = useGrid ? GridMode::grid : (s.continuous ? GridMode::freeRun : GridMode::noteAnchored);
    GridDef def;
    if (useGrid)
    {
        const auto& d = reverse::kFxDivisions[(size_t) s.division];
        const double barBeats = (double) num * 4.0 / (double) den;
        const double segBeats = juce::jmin (reverse::beatsFor (d, num, den), kMaxSegmentSeconds * bpmReal / 60.0);
        barSamples = barBeats * spb;
        segSamplesG = juce::jmax (1.0, segBeats * spb);
        divInBars = d.bars;
        groupBars = d.bars ? juce::jmax (1, (int) d.count) : 1;
        def = { s.division, num, den, segBeats };
    }
    if (offset0 == 0 && (jumpPending || (startPending && useGrid)))
    {
        // Transport jump / start: fade the wet out, forget the history, a new segment starts here.
        jumpPending = startPending = false;
        endAllPlaybacks (xfadeSamples);
        historyStart = t;
        restartGrid (want, segSamples);
        lastDef = def;
    }
    else if (want != mode)
    {
        restartGrid (want, segSamples);
        lastDef = def;
    }
    else if (useGrid && ! (def == lastDef))
    {
        keyInitPending = true;   // new division / time signature: re-derive the segment index without a boundary here
        lastDef = def;
    }

    bool inputSilent = true;
    for (int i = 0; i < n; ++i) inputSilent = inputSilent && l[i] == 0.0f && r[i] == 0.0f;
    int iStart = 0;
    if (idle)
    {
        // Idle until the first non-silent sample or note-on (sample exact, so the host block size does not matter).
        int i0 = 0;
        if (s.on && latency == dryTo && dryGlidePos < 0 && ! gate.isSmoothing())
        {
            i0 = n;
            for (int i = 0; i < n; ++i)
                if (! (l[i] == 0.0f && r[i] == 0.0f)) { i0 = i; break; }
            if (noteCursor < numNotes) i0 = juce::jmin (i0, juce::jmax (0, notes[(size_t) noteCursor] - offset0));
        }
        if (i0 > 0)
        {
            gate.skip (i0);
            dryGainS.skip (i0);
            wetGainS.skip (i0);
            idleSkipped += i0;
        }
        if (i0 >= n) return;   // silence in, nothing left to play: the (silent) buffer is the output
        idle = false;
        silentRun = 0;
        resumeFromIdle (offset0 + i0, segSamples);
        iStart = i0;
    }

    double gridPos = 0.0;
    float wetPeak = 0.0f;
    for (int i = iStart; i < n; ++i)
    {
        const int o = offset0 + i;

        // 1. Boundaries.
        switch (mode)
        {
            case GridMode::grid:
            {
                const auto key = gridKey (q0 + (double) o, gridPos);
                if (keyInitPending) { currentKey = key; keyInitPending = false; }
                // Forward only: the grid position is extrapolated within a block, so the next block's re-anchor on the
                // host PPQ can step back a few samples across a boundary just crossed (tempo ramp, PPQ jitter; a real
                // jump back is detected and restarts the grid). Going back is ignored: no second, tiny segment.
                else if (key > currentKey)
                {
                    currentKey = key;
                    if (s.continuous || armed) startPlayback (t - segStart, xfadeSamples, s);
                    segStart = t;
                    armed = false;
                }
                break;
            }
            case GridMode::freeRun:
                if (t - segStart >= segLen)
                {
                    startPlayback (t - segStart, xfadeSamples, s);
                    segStart = t;
                    segLen = segSamples;   // a new length applies from this boundary on
                }
                break;
            case GridMode::noteAnchored:
                if (captureActive && t - captureStart >= captureLen)
                {
                    startPlayback (captureLen, xfadeSamples, s);
                    captureActive = false;
                }
                break;
            case GridMode::none:
                break;
        }

        // 2. Note-ons (ignored while switched off: nothing new is armed after the switch-off).
        while (noteCursor < numNotes && notes[(size_t) noteCursor] <= o)
        {
            ++noteCursor;
            if (! s.on) continue;
            if (mode == GridMode::grid) armed = true;
            else if (mode == GridMode::noteAnchored && ! captureActive)
            {
                captureActive = true;   // a note during a capture is part of it
                captureStart = t;
                captureLen = segSamples;
            }
        }

        // 3. Record.
        const float xl = std::isfinite (l[i]) ? l[i] : 0.0f, xr = std::isfinite (r[i]) ? r[i] : 0.0f;
        const float g = gate.getNextValue();
        const auto gq = (juce::uint8) (g * 255.0f + 0.5f);
        const size_t wi = ringIndex (t);
        ring[2 * wi] = xl;
        ring[2 * wi + 1] = xr;
        gateRing[wi] = gq;
        if (gq > 0) lastOpenT = t;
        if (xl != 0.0f || xr != 0.0f) lastLoudT = t;

        // 4. Wet: the reversed playbacks.
        float wl = 0.0f, wr = 0.0f;
        for (auto& pb : playbacks)
        {
            if (! pb.active) continue;
            const auto j = t - pb.startT;
            float gain = 1.0f;
            if (t >= pb.endT)
            {
                const auto k = t - pb.endT;
                if (k >= pb.xfade) { pb.active = false; continue; }
                gain = std::cos (kHalfPi * (float) k / (float) pb.xfade);
            }
            if (j < pb.xfadeIn) gain *= std::sin (kHalfPi * (float) j / (float) pb.xfadeIn);
            if (j < pb.fadeInLen) gain *= 0.5f - 0.5f * std::cos (kPi * (float) j / (float) pb.fadeInLen);
            if (pb.fadeOutLen > 0)
            {
                if (j >= pb.len) { pb.active = false; continue; }   // faded out completely
                const auto fo0 = pb.len - pb.fadeOutLen;
                if (j >= fo0) gain *= 0.5f + 0.5f * std::cos (kPi * (float) (j - fo0) / (float) pb.fadeOutLen);
            }
            const auto pos = pb.startT - 1 - j;
            if (pos < pb.validFrom || pos <= t - ringSize) continue;   // history from before a jump / wake: silent
            const size_t ri = ringIndex (pos);
            const float gg = gateLut[gateRing[ri]] * gain;
            wl += ring[2 * ri] * gg;
            wr += ring[2 * ri + 1] * gg;
        }

        // 5. Dry, delayed by the reported latency (Grid Align).
        float dl = xl, dr = xr;
        if (dryGlidePos >= 0 || dryTo > 0)
        {
            auto readDry = [&] (int delay, float& outL, float& outR)
            {
                if (delay == 0) { outL = xl; outR = xr; return; }
                const auto pos = t - delay;
                if (pos < dryValidFrom) { outL = outR = 0.0f; return; }
                const size_t ri = ringIndex (pos);
                outL = ring[2 * ri];
                outR = ring[2 * ri + 1];
            };
            if (dryGlidePos >= 0)
            {
                float al, ar, bl, br;
                readDry (dryFrom, al, ar);
                readDry (dryTo, bl, br);
                const float a = (float) dryGlidePos / (float) dryGlideLen;
                dl = al + (bl - al) * a;
                dr = ar + (br - ar) * a;
                if (++dryGlidePos >= dryGlideLen) { dryGlidePos = -1; dryFrom = dryTo; }
            }
            else
                readDry (dryTo, dl, dr);
        }

        // 6. Mix (the chain's law; the dry level goes back to unity as the gate closes).
        const float dg = dryGainS.getNextValue(), wg = wetGainS.getNextValue();
        const float dm = 1.0f + (dg - 1.0f) * g;
        l[i] = dl * dm + wl * wg;
        r[i] = dr * dm + wr * wg;
        wetPeak = juce::jmax (wetPeak, std::abs (wl), std::abs (wr));
        ++t;
    }

    // Segment phase for the UI.
    double ph = 0.0;
    switch (mode)
    {
        case GridMode::grid:         ph = gridPos / segSamplesG; break;
        case GridMode::freeRun:      ph = (double) (t - segStart) / (double) juce::jmax<juce::int64> (1, segLen); break;
        case GridMode::noteAnchored: ph = captureActive ? (double) (t - captureStart) / (double) juce::jmax<juce::int64> (1, captureLen) : 0.0; break;
        case GridMode::none:         break;
    }
    phase.store ((float) juce::jlimit (0.0, 1.0, ph), std::memory_order_relaxed);

    // Sleep: off, gate closed, no latency, and nothing captured while on is left to play.
    if (! s.on && ! gate.isSmoothing() && gate.getCurrentValue() <= 0.0f && latency == 0 && dryTo == 0 && dryGlidePos < 0
        && wetPeak < 1.0e-6f && ! pendingAudio (lastOpenT, s.continuous, false))
    {
        running = false;
        idle = false;
        for (auto& pb : playbacks) pb.active = false;
        phase.store (0.0f, std::memory_order_relaxed);
        return;
    }

    // Idle: on, digital silence in (longer than the dry delay and the crossfade margin), nothing audible left to play.
    if (s.on)
    {
        silentRun = inputSilent ? silentRun + n : 0;
        if (! gate.isSmoothing() && silentRun > (juce::int64) juce::jmax (latency, maxXfadeSamples) + n && wetPeak < 1.0e-6f
            && dryGlidePos < 0 && ! captureActive && ! armed && ! pendingAudio (lastLoudT, s.continuous, true))
        {
            idle = true;
            for (auto& pb : playbacks) pb.active = false;   // they only read silence from here on
        }
    }
    else
        silentRun = 0;
}
}
