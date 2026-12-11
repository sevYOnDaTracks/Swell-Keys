#include "Voice.h"
#include <cmath>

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
    if (sample->isStreamed())
    {
        auto* streamer = context != nullptr ? context->streamer : nullptr;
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
}
