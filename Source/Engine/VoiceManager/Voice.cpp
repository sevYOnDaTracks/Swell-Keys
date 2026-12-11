#include "Voice.h"
#include <cmath>

namespace swellkeys
{
void Voice::start (const Start& s) noexcept
{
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
    env.noteOn (s.env);
    state = State::held;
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
    const double incStart = rateRatio * std::exp2 ((baseSemis + (double) semisStart) / 12.0);
    const double incEnd   = rateRatio * std::exp2 ((baseSemis + (double) semisEnd) / 12.0);
    if (sample->isInt16)
        renderImpl (sample->channel16 (0), sample->channel16 (1), 1.0f / 32768.0f, outL, outR, n, incStart, incEnd);
    else
        renderImpl (sample->channel32 (0), sample->channel32 (1), 1.0f, outL, outR, n, incStart, incEnd);
}

template <typename T>
void Voice::renderImpl (const T* l, const T* r, float scale, float* outL, float* outR, int n, double incStart, double incEnd) noexcept
{
    const double incStep = n > 1 ? (incEnd - incStart) / (double) n : 0.0;
    double inc = incStart;
    const double loopLen = (double) (loopEnd - loopStart);
    const float gain = velocityGain * scale;

    for (int i = 0; i < n; ++i)
    {
        if (looping && position >= (double) loopEnd)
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
        if (looping)
        {
            const auto len = loopEnd - loopStart;
            if (i2 >= loopEnd) i2 -= len;
            if (i3 >= loopEnd) i3 -= len;
            // After the first wrap, the tap before the loop start is the end of the loop.
            if (wrapped && i0 < loopStart) i0 += len;
        }
        auto hermite = [frac] (float y0, float y1, float y2, float y3) noexcept
        {
            const float c1 = 0.5f * (y2 - y0);
            const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
            const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            return ((c3 * frac + c2) * frac + c1) * frac + y1;
        };
        const float sl = hermite ((float) l[i0], (float) l[i1], (float) l[i2], (float) l[i3]);
        const float sr = hermite ((float) r[i0], (float) r[i1], (float) r[i2], (float) r[i3]);

        float g = env.next() * gain;
        if (! looping)
        {
            const float remaining = (float) ((double) endFrame - position);
            if (remaining < endFadeFrames) g *= juce::jmax (0.0f, remaining / endFadeFrames);
        }
        outL[i] += sl * g;
        outR[i] += sr * g;

        if (! env.isActive())
        {
            hardStop();
            return;
        }
        position += inc;
        inc += incStep;
    }
}
}
