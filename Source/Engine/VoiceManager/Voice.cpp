#include "Voice.h"
#include <cmath>
#include <type_traits>

namespace swellkeys
{
void Voice::start (const Start& s) noexcept
{
    if (channel >= 0) hardStop();   // defensive: a voice always starts without a channel
    instrument = s.instrument;
    const auto& zone = instrument->zones[(size_t) s.zone];
    sample = &instrument->samples[(size_t) zone.sampleIndex];
    slot = s.slot;
    noteNumber = s.noteNumber;
    velocityGain = s.velocityGain;
    velocity01 = s.velocity01;
    age = s.age;
    releaseTrigger = s.isReleaseTrigger;
    position = (double) sample->startFrame;
    endFrame = sample->endFrame;
    looping = sample->hasLoop && ! releaseTrigger;
    loopStart = sample->loopStart;
    loopEnd = sample->loopEnd;
    if (loopEnd - loopStart < 2) looping = false;
    wrapped = false;
    baseSemis = (double) (s.playedKey - zone.rootNote) - (double) zone.tuneCents * 0.01;
    rateRatio = sample->sampleRate / hostRate;
    endFadeFrames = (float) (0.004 * sample->sampleRate);   // 4 ms fade if a file ends before it is silent

    stalling = false;
    lastOutL = lastOutR = 0.0f;
    residentEnd = sample->numFrames;
    setupReverse (s);
    // In Reverse / Ping-Pong mode only the forward head streams: no channel is taken when it is silent at note-on
    // (Mix 100 %). If the mix is lowered later, it plays the resident part and fades out, like a voice without channel.
    const bool forwardHeadHeard = revMode == reverse::Mode::forward || mixNow < 0.999f;
    if (sample->isStreamed())
    {
        auto* streamer = (context != nullptr && forwardHeadHeard) ? context->streamer : nullptr;
        if (streamer != nullptr) channel = streamer->acquire (context->owner, slot, sample->stream.get());
        if (channel >= 0)
        {
            ringL = streamer->ring (channel, 0);
            ringR = streamer->ring (channel, sample->numChannels > 1 ? 1 : 0);
            availEnd = residentEnd;
        }
        else
        {
            // No channel free: play what is in RAM and fade out at its end (the last tap stays inside it).
            endFrame = juce::jmax (sample->startFrame + 2, residentEnd - 1);
            endFadeFrames = (float) (0.02 * sample->sampleRate);
        }
    }
    env.noteOn (s.env);
    state = State::held;
}

void Voice::setupReverse (const Start& s) noexcept
{
    rp = s.reverse;
    revMode = s.isReleaseTrigger ? reverse::Mode::forward : s.reverse.mode;   // release triggers always play forward
    segment = {};
    heads[0] = heads[1] = {};
    fwdActive = true;
    fwdStalling = false;
    fwdLastL = fwdLastR = 0.0f;
    sinceStart = 0;
    firstRevRead = lastRevRead = -1.0;
    loopPasses = 0;
    mixNow = std::isfinite (rp.mix) ? juce::jlimit (0.0f, 1.0f, rp.mix) : 1.0f;
    updateMixGains();
    if (revMode == reverse::Mode::forward) return;

    // The length is measured with the pitch at note-on (key, tune, fine tune and bend), so a synced reverse lands on
    // the beat; a later bend changes the head speed and moves the landing (documented).
    const double inc0 = rateRatio * std::exp2 ((baseSemis + (double) s.semis) / 12.0);
    segment = reverse::computeSegment (*sample, rp, inc0, hostRate);
    if (! segment.valid) { revMode = reverse::Mode::forward; return; }   // too short to reverse: plays Forward

    const double ms = hostRate * 0.001;
    constexpr double kMinFadeMs = 2.0;   // always applied: click-free even with 0 ms
    auto msOf = [] (float v, float fallback) { return std::isfinite (v) ? juce::jmax (0.0, (double) v) : (double) fallback; };
    fadeInLen = juce::jmax (kMinFadeMs, msOf (rp.fadeInMs, 10.0f)) * ms;
    fadeOutLen = juce::jmax (kMinFadeMs, msOf (rp.fadeOutMs, 10.0f)) * ms;
    const double segmentHost = (segment.segHi - segment.segLo) / inc0;
    xfadeLen = juce::jlimit (1.0, juce::jmax (1.0, 0.5 * segmentHost), juce::jmax (kMinFadeMs, msOf (rp.crossfadeMs, 30.0f)) * ms);
    // Reverse + Loop crossfade, fixed in source frames at note-on and never more than half the segment. The trigger and
    // the gains both use it, so a later pitch change (bend, fine tune) only changes how fast the crossfade runs: a new
    // pass always starts at gain 0 and the outgoing one always ends at gain 0 before the next pass can begin.
    xfadeFrames = juce::jlimit (1.0, juce::jmax (1.0, 0.5 * (segment.segHi - segment.segLo)), xfadeLen * inc0);
    mixCoef = (float) (1.0 - std::exp (-1.0 / (0.02 * hostRate)));   // 20 ms one-pole

    heads[0].active = true;
    heads[0].pos = segment.segHi;
    heads[0].dir = -1;
}

void Voice::updateMixGains() noexcept
{
    // Equal power. Exact 0 / 1 at the ends: at Mix 0 the output equals Forward mode, at 100 the forward head is silent.
    if (mixNow >= 1.0f)      { gainRev = 1.0f; gainFwd = 0.0f; }
    else if (mixNow <= 0.0f) { gainRev = 0.0f; gainFwd = 1.0f; }
    else
    {
        const float a = mixNow * juce::MathConstants<float>::halfPi;
        gainRev = std::sin (a);
        gainFwd = std::cos (a);
    }
}

void Voice::hardStop() noexcept
{
    if (channel >= 0 && context != nullptr && context->streamer != nullptr)
        context->streamer->release (channel);   // lock-free; the streamer thread acknowledges later
    channel = -1;
    stalling = false;
    state = State::free;
    env.reset();
    instrument = nullptr;
    slot = -1;
}

void Voice::release (float seconds) noexcept
{
    if (state == State::free || state == State::killing) return;
    env.noteOff (seconds);
    state = State::released;
}

void Voice::retrigger (float seconds) noexcept
{
    if (state == State::free || state == State::killing) return;
    env.softRelease (seconds);
    state = State::released;
}

void Voice::kill (float seconds) noexcept
{
    // Idempotent: a voice already fading out keeps its fade (re-killing every block would restart it
    // from the current level and the voice would never reach zero).
    if (state == State::free || state == State::killing) return;
    env.kill (seconds);
    state = State::killing;
}

void Voice::render (float* outL, float* outR, int n, float semisStart, float semisEnd) noexcept
{
    if (state == State::free || sample == nullptr) return;
    if (revMode != reverse::Mode::forward)
    {
        const double incS = rateRatio * std::exp2 ((baseSemis + (double) semisStart) / 12.0);
        const double incE = rateRatio * std::exp2 ((baseSemis + (double) semisEnd) / 12.0);
        if (channel >= 0)
        {
            if (sample->isInt16) renderReverseImpl<juce::int16, true> (sample->channel16 (0), sample->channel16 (1), 1.0f / 32768.0f, outL, outR, n, incS, incE);
            else                 renderReverseImpl<float, true> (sample->channel32 (0), sample->channel32 (1), 1.0f, outL, outR, n, incS, incE);
        }
        else
        {
            if (sample->isInt16) renderReverseImpl<juce::int16, false> (sample->channel16 (0), sample->channel16 (1), 1.0f / 32768.0f, outL, outR, n, incS, incE);
            else                 renderReverseImpl<float, false> (sample->channel32 (0), sample->channel32 (1), 1.0f, outL, outR, n, incS, incE);
        }
        return;
    }
    if (stalling) { renderStall (outL, outR, n); return; }
    const double incStart = rateRatio * std::exp2 ((baseSemis + (double) semisStart) / 12.0);
    const double incEnd   = rateRatio * std::exp2 ((baseSemis + (double) semisEnd) / 12.0);
    if (channel >= 0)
    {
        if (sample->isInt16) renderImpl<juce::int16, true> (sample->channel16 (0), sample->channel16 (1), 1.0f / 32768.0f, outL, outR, n, incStart, incEnd);
        else                 renderImpl<float, true> (sample->channel32 (0), sample->channel32 (1), 1.0f, outL, outR, n, incStart, incEnd);
    }
    else
    {
        if (sample->isInt16) renderImpl<juce::int16, false> (sample->channel16 (0), sample->channel16 (1), 1.0f / 32768.0f, outL, outR, n, incStart, incEnd);
        else                 renderImpl<float, false> (sample->channel32 (0), sample->channel32 (1), 1.0f, outL, outR, n, incStart, incEnd);
    }
}

bool Voice::waitForStream (juce::int64 idx) noexcept
{
    auto& s = *context->streamer;
    availEnd = s.availableEnd (channel);
    if (idx + 2 < availEnd) return true;
    if (! s.hasFailed (channel))
    {
        s.consumedUpTo (channel, juce::jmax (residentEnd, idx - 1));   // let the streamer refill everything it can
        if (context->nonRealtime)
        {
            // Offline render: waiting (and the lock inside) is allowed. Bounded, then treated as an underrun.
            const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) DiskStreamer::kNonRealtimeWaitMs;
            while (juce::Time::getMillisecondCounter() < deadline)
            {
                s.waitForService (2);
                availEnd = s.availableEnd (channel);
                if (idx + 2 < availEnd) return true;
                if (s.hasFailed (channel)) break;
            }
        }
    }
    s.countUnderrun();
    return false;
}

void Voice::beginStall() noexcept
{
    // The last output value is held and ramped to zero: no step at the cut, no click.
    stalling = true;
    stallLength = juce::jmax (1, (int) (0.003 * hostRate));
    stallRemaining = stallLength;
}

void Voice::renderStall (float* outL, float* outR, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        const float ramp = (float) stallRemaining / (float) stallLength;
        outL[i] += lastOutL * ramp;
        outR[i] += lastOutR * ramp;
        if (--stallRemaining <= 0)
        {
            hardStop();
            return;
        }
    }
}

template <typename T, bool streamed>
void Voice::renderImpl (const T* l, const T* r, float scale, float* outL, float* outR, int n, double incStart, double incEnd) noexcept
{
    const double incStep = n > 1 ? (incEnd - incStart) / (double) n : 0.0;
    double inc = incStart;
    const double loopLen = (double) (loopEnd - loopStart);
    const float gain = velocityGain * scale;
    static constexpr juce::int64 ringMask = DiskStreamer::kRingFrames - 1;
    constexpr int kConsumeInterval = 256;   // output samples between two read-position updates (power of two)

    auto hermiteAt = [] (float frac, float y0, float y1, float y2, float y3) noexcept
    {
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * frac + c2) * frac + c1) * frac + y1;
    };

    for (int i = 0; i < n; ++i)
    {
        if (! streamed && looping && position >= (double) loopEnd)   // streamed samples never loop
        {
            // fmod handles any increment, even one larger than the loop (extreme pitch on a tiny loop).
            position = (double) loopStart + std::fmod (position - (double) loopStart, loopLen);
            wrapped = true;
        }
        const auto idx = (juce::int64) position;
        if (! looping && idx >= endFrame - 1)
        {
            hardStop();
            return;
        }
        const float frac = (float) (position - (double) idx);

        // Taps idx-1..idx+2. Padding around the data makes out-of-range reads return silence;
        // inside a loop, taps past loopEnd wrap to the loop start so the loop seam stays continuous.
        juce::int64 i0 = idx - 1, i1 = idx, i2 = idx + 1, i3 = idx + 2;
        if (! streamed && looping)
        {
            const auto len = loopEnd - loopStart;
            if (i2 >= loopEnd) i2 -= len;
            if (i3 >= loopEnd) i3 -= len;
            // After the first wrap, the tap before the loop start is the end of the loop.
            if (wrapped && i0 < loopStart) i0 += len;
        }
        // Inside a long block, give the frames already read back to the streamer as we go, so it can refill behind
        // the voice: otherwise one block could never use more than one ring (large host buffers at high pitch).
        if (streamed && (i & (kConsumeInterval - 1)) == kConsumeInterval - 1)
            context->streamer->consumedUpTo (channel, juce::jmax (residentEnd, i0));
        float sl, sr;
        if (streamed && i3 >= residentEnd)
        {
            // Some taps come from the ring (frames past the end of the file are zeros there, like the padding).
            if (i3 >= availEnd && ! waitForStream (idx))
            {
                beginStall();
                renderStall (outL + i, outR + i, n - i);
                return;
            }
            auto tap = [this] (const T* res, const float* ring, juce::int64 j) noexcept
            {
                return j < residentEnd ? (float) res[j] : ring[j & ringMask];
            };
            sl = hermiteAt (frac, tap (l, ringL, i0), tap (l, ringL, i1), tap (l, ringL, i2), tap (l, ringL, i3));
            sr = hermiteAt (frac, tap (r, ringR, i0), tap (r, ringR, i1), tap (r, ringR, i2), tap (r, ringR, i3));
        }
        else
        {
            sl = hermiteAt (frac, (float) l[i0], (float) l[i1], (float) l[i2], (float) l[i3]);
            sr = hermiteAt (frac, (float) r[i0], (float) r[i1], (float) r[i2], (float) r[i3]);
        }

        float g = env.next() * gain;
        if (! looping)
        {
            const float remaining = (float) ((double) endFrame - position);
            if (remaining < endFadeFrames) g *= juce::jmax (0.0f, remaining / endFadeFrames);
        }
        outL[i] += sl * g;
        outR[i] += sr * g;
        if (streamed) { lastOutL = sl * g; lastOutR = sr * g; }

        if (! env.isActive())
        {
            hardStop();
            return;
        }
        position += inc;
        inc += incStep;
    }
    if (streamed)   // frames before the next first tap will not be read again
        context->streamer->consumedUpTo (channel, juce::jmax (residentEnd, (juce::int64) position - 1));
}

namespace
{
inline float hermite (float frac, float y0, float y1, float y2, float y3) noexcept
{
    // Same formula as the forward reader (Voice::renderImpl).
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * frac + c2) * frac + c1) * frac + y1;
}
}

// Reverse / Ping-Pong voice: forward head (exactly the Forward reader, weighted by gainFwd) + reverse heads (RAM only,
// weighted by gainRev), one envelope on top. A head that finishes stops contributing; the voice ends when no head
// that contributes is left, or when the envelope ends.
template <typename T, bool streamed>
void Voice::renderReverseImpl (const T* l, const T* r, float scale, float* outL, float* outR, int n, double incStart, double incEnd) noexcept
{
    const double incStep = n > 1 ? (incEnd - incStart) / (double) n : 0.0;
    double inc = incStart;
    const double loopLen = (double) (loopEnd - loopStart);
    const float gain = velocityGain * scale;
    static constexpr juce::int64 ringMask = DiskStreamer::kRingFrames - 1;   // static: MSVC refuses the implicit capture in 'tap'
    constexpr int kConsumeInterval = 256;
    const float mixTarget = context != nullptr && std::isfinite (context->reverseMix) ? juce::jlimit (0.0f, 1.0f, context->reverseMix) : mixNow;
    const bool pingPong = revMode == reverse::Mode::pingPong;
    const bool loop = rp.loop;
    const double segLo = segment.segLo, segHi = segment.segHi;
    const double segLen = segHi - segLo;
    // Mix held at 100 %: the forward head is silent for the whole block, it only moves on (advanced once, at the end).
    const bool fwdSkip = fwdActive && ! fwdStalling && mixNow >= 1.0f && mixTarget >= 1.0f;
    double fwdSkipped = 0.0;
    int nextFastTry = 0;

    for (int i = 0; i < n; ++i)
    {
        if (! juce::exactlyEqual (mixNow, mixTarget))
        {
            mixNow += (mixTarget - mixNow) * mixCoef;
            if (std::abs (mixTarget - mixNow) < 1.0e-4f) mixNow = mixTarget;
            updateMixGains();
        }

        // ---- Fast run: one reverse head away from its fades / turns / crossfades, settled mix, forward head silent,
        // finished or far from its end. Same arithmetic as the general path below, without its per-sample tests.
        if (i >= nextFastTry && juce::exactlyEqual (mixNow, mixTarget) && gainRev > 0.0f && ! fwdStalling && (double) sinceStart >= fadeInLen
            && heads[0].active != heads[1].active)
        {
            auto& h = heads[heads[0].active ? 0 : 1];
            const double incMax = juce::jmax (inc, incEnd, 1.0e-9);
            double frames;
            if (! pingPong) frames = h.pos - segLo - (loop ? xfadeFrames : fadeOutLen * incMax);
            else if (h.dir < 0) frames = loop ? h.pos - segLo : juce::jmin (h.pos - segLo, h.pos - segLo + segLen - fadeOutLen * incMax);
            else frames = loop ? segHi - h.pos : segHi - h.pos - fadeOutLen * incMax;
            double room = frames / incMax - 2.0;
            int fwdMode = 0;   // 0 finished, 1 silent (skipped), 2 read from RAM
            if (fwdSkip) fwdMode = 1;
            else if (fwdActive)
            {
                fwdMode = 2;
                double limit = looping ? (double) loopEnd - 4.0 : (double) endFrame - 2.0 - (double) endFadeFrames;
                if (streamed) limit = juce::jmin (limit, (double) residentEnd - 4.0);
                if (looping && position < (double) loopStart + 1.0) room = -1.0;
                room = juce::jmin (room, (limit - position) / incMax - 2.0);
            }
            const int m = room >= 16.0 ? (int) juce::jmin ((double) (n - i), std::floor (room)) : 0;
            if (m >= 16)
            {
                if (firstRevRead < 0.0) firstRevRead = h.pos;
                double p = h.pos, lastP = h.pos;
                const double dir = (double) h.dir;
                const float gR = gainRev, gF = gainFwd;
                bool ended = false;
                auto run = [&] (auto fwdTag) noexcept
                {
                    constexpr int fm = decltype (fwdTag)::value;
                    for (int j = 0; j < m; ++j)
                    {
                        const int k = i + j;
                        const float e = env.next() * gain;
                        if constexpr (fm == 1) fwdSkipped += inc;
                        if constexpr (fm == 2)
                        {
                            const auto idx = (juce::int64) position;
                            const float frac = (float) (position - (double) idx);
                            const float g = e * gF;
                            outL[k] += hermite (frac, (float) l[idx - 1], (float) l[idx], (float) l[idx + 1], (float) l[idx + 2]) * g;
                            outR[k] += hermite (frac, (float) r[idx - 1], (float) r[idx], (float) r[idx + 1], (float) r[idx + 2]) * g;
                            position += inc;
                        }
                        const auto ri = (juce::int64) p;
                        const float rf = (float) (p - (double) ri);
                        const float g = e * gR;
                        outL[k] += hermite (rf, (float) l[ri - 1], (float) l[ri], (float) l[ri + 1], (float) l[ri + 2]) * g;
                        outR[k] += hermite (rf, (float) r[ri - 1], (float) r[ri], (float) r[ri + 1], (float) r[ri + 2]) * g;
                        lastP = p;
                        p += dir * inc;
                        inc += incStep;
                        ++sinceStart;
                        if (! env.isActive()) { ended = true; return; }
                    }
                };
                if (fwdMode == 2) run (std::integral_constant<int, 2>());
                else if (fwdMode == 1) run (std::integral_constant<int, 1>());
                else run (std::integral_constant<int, 0>());
                h.pos = p;
                lastRevRead = lastP;
                if (ended) { hardStop(); return; }
                i += m - 1;
                continue;
            }
            nextFastTry = i + 32;
        }

        const float e = env.next() * gain;

        // ---- Forward head: the Forward reader (renderImpl), without stopping the voice when it ends ----
        if (fwdSkip) fwdSkipped += inc;
        else if (fwdStalling)
        {
            const float ramp = (float) fwdStallRemaining / (float) stallLength;
            outL[i] += fwdLastL * ramp;
            outR[i] += fwdLastR * ramp;
            if (--fwdStallRemaining <= 0) { fwdStalling = false; fwdActive = false; }
        }
        else if (fwdActive)
        {
            if (! streamed && looping && position >= (double) loopEnd)
            {
                position = (double) loopStart + std::fmod (position - (double) loopStart, loopLen);
                wrapped = true;
            }
            const auto idx = (juce::int64) position;
            if (! looping && idx >= endFrame - 1) fwdActive = false;
            else
            {
                juce::int64 i0 = idx - 1, i1 = idx, i2 = idx + 1, i3 = idx + 2;
                if (! streamed && looping)
                {
                    const auto len = loopEnd - loopStart;
                    if (i2 >= loopEnd) i2 -= len;
                    if (i3 >= loopEnd) i3 -= len;
                    if (wrapped && i0 < loopStart) i0 += len;
                }
                if (streamed && (i & (kConsumeInterval - 1)) == kConsumeInterval - 1)
                    context->streamer->consumedUpTo (channel, juce::jmax (residentEnd, i0));
                if (gainFwd > 0.0f)
                {
                    const float frac = (float) (position - (double) idx);
                    float sl = 0.0f, sr = 0.0f;
                    bool ok = true;
                    if (streamed && i3 >= residentEnd)
                    {
                        if (i3 >= availEnd && ! waitForStream (idx))
                        {
                            // Starved: this head holds its last value and fades it out (3 ms); the reverse heads go on.
                            ok = false;
                            fwdStalling = true;
                            fwdStallRemaining = stallLength = juce::jmax (1, (int) (0.003 * hostRate));
                        }
                        else
                        {
                            auto tap = [this] (const T* res, const float* ring, juce::int64 j) noexcept
                            {
                                return j < residentEnd ? (float) res[j] : ring[j & ringMask];
                            };
                            sl = hermite (frac, tap (l, ringL, i0), tap (l, ringL, i1), tap (l, ringL, i2), tap (l, ringL, i3));
                            sr = hermite (frac, tap (r, ringR, i0), tap (r, ringR, i1), tap (r, ringR, i2), tap (r, ringR, i3));
                        }
                    }
                    else
                    {
                        sl = hermite (frac, (float) l[i0], (float) l[i1], (float) l[i2], (float) l[i3]);
                        sr = hermite (frac, (float) r[i0], (float) r[i1], (float) r[i2], (float) r[i3]);
                    }
                    if (ok)
                    {
                        float g = e;
                        if (! looping)
                        {
                            const float remaining = (float) ((double) endFrame - position);
                            if (remaining < endFadeFrames) g *= juce::jmax (0.0f, remaining / endFadeFrames);
                        }
                        g *= gainFwd;
                        outL[i] += sl * g;
                        outR[i] += sr * g;
                        fwdLastL = sl * g; fwdLastR = sr * g;
                    }
                }
                position += inc;
            }
        }

        // ---- Reverse heads (RAM only) ----
        if (heads[0].active || heads[1].active)
        {
            float gRev = e * gainRev;
            if ((double) sinceStart < fadeInLen) gRev *= (float) ((double) sinceStart / fadeInLen);   // first pass only

            // Reverse + Loop: the next pass starts at segHi one crossfade before the current one reaches segLo.
            float outGain = 1.0f, inGain = 1.0f;
            if (loop && ! pingPong)
            {
                const int cur = heads[0].active && ! heads[0].outgoing ? 0 : (heads[1].active && ! heads[1].outgoing ? 1 : -1);
                if (cur >= 0 && ! heads[1 - cur].active && heads[cur].pos - segLo <= xfadeFrames)
                {
                    heads[cur].outgoing = true;
                    auto& nh = heads[1 - cur];
                    nh.active = true; nh.pos = segHi; nh.dir = -1; nh.outgoing = false;
                    ++loopPasses;
                }
                for (auto& h : heads)
                    if (h.active && h.outgoing)
                    {
                        // Equal power, driven by what is left of the outgoing pass (in source frames: exact under pitch bend).
                        const double left = juce::jlimit (0.0, 1.0, (h.pos - segLo) / xfadeFrames);
                        const float a = (float) left * juce::MathConstants<float>::halfPi;
                        outGain = std::sin (a);
                        inGain = std::cos (a);
                    }
            }

            for (auto& h : heads)
            {
                if (! h.active) continue;
                float g = gRev;
                if (! loop)
                {
                    // Fade Out ends exactly where the head stops (Ping-Pong: counted over what is left of both passes).
                    const double leftFrames = pingPong ? (h.dir < 0 ? (h.pos - segLo) + segLen : segHi - h.pos) : h.pos - segLo;
                    if (leftFrames < fadeOutLen * inc) g *= (float) juce::jmax (0.0, leftFrames / (inc * fadeOutLen));
                }
                else if (! pingPong && (heads[0].outgoing || heads[1].outgoing))
                    g *= h.outgoing ? outGain : inGain;

                if (gainRev > 0.0f)
                {
                    const auto idx = (juce::int64) h.pos;
                    const float frac = (float) (h.pos - (double) idx);
                    const float sl = hermite (frac, (float) l[idx - 1], (float) l[idx], (float) l[idx + 1], (float) l[idx + 2]);
                    const float sr = hermite (frac, (float) r[idx - 1], (float) r[idx], (float) r[idx + 1], (float) r[idx + 2]);
                    outL[i] += sl * g;
                    outR[i] += sr * g;
                }
                if (firstRevRead < 0.0) firstRevRead = h.pos;
                lastRevRead = h.pos;

                // Move on.
                if (h.dir < 0)
                {
                    h.pos -= inc;
                    if (h.pos < segLo)
                    {
                        if (pingPong)
                        {
                            h.pos = juce::jmin (segHi, segLo + (segLo - h.pos));   // reflection: continuous, no crossfade
                            h.dir = 1;
                        }
                        else h.active = false;   // Reverse: the pass ends at the attack point
                    }
                }
                else
                {
                    h.pos += inc;
                    if (h.pos > segHi)
                    {
                        if (loop) { h.pos = juce::jmax (segLo, segHi - (h.pos - segHi)); h.dir = -1; ++loopPasses; }
                        else h.active = false;
                    }
                }
                if (! h.active) h.outgoing = false;
            }
        }
        ++sinceStart;

        if (! env.isActive())
        {
            hardStop();
            return;
        }
        const bool revOn = heads[0].active || heads[1].active;
        const bool fwdHeard = (fwdActive || fwdStalling) && (mixNow < 1.0f || mixTarget < 1.0f);
        const bool revHeard = revOn && (mixNow > 0.0f || mixTarget > 0.0f);
        if (! fwdHeard && ! revHeard)
        {
            hardStop();
            return;
        }
        inc += incStep;
    }

    if (fwdSkip && fwdActive)
    {
        // The silent forward head keeps its place, so a later Mix move brings it in where it would have been.
        position += fwdSkipped;
        if (! streamed && looping && position >= (double) loopEnd)
        {
            position = (double) loopStart + std::fmod (position - (double) loopStart, loopLen);
            wrapped = true;
        }
        if (! looping && (juce::int64) position >= endFrame - 1) fwdActive = false;
    }
    if (streamed && fwdActive)
        context->streamer->consumedUpTo (channel, juce::jmax (residentEnd, (juce::int64) position - 1));
    else if (streamed && ! fwdStalling && channel >= 0)
    {
        context->streamer->release (channel);   // the forward head is done: give its channel back now (lock-free)
        channel = -1;
    }
}
}
