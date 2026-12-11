#pragma once
#include "Envelope.h"
#include "../SampleEngine/Instrument.h"

namespace swellkeys
{
// One playing note: reads a sample with 4-point Hermite interpolation, applies its envelope and gain.
// Everything is pre-allocated; render() never allocates, locks or touches the disk.
class Voice
{
public:
    enum class State { free, held, sustained, released, killing };

    struct Start
    {
        const Instrument* instrument = nullptr;
        int slot = -1;                 // instrument slot in the processor (keeps the instrument alive)
        int zone = -1;
        int noteNumber = 60;           // incoming MIDI note (for note-off matching)
        int playedKey = 60;            // note after transpose (selects pitch)
        float velocityGain = 1.0f;
        float velocity01 = 1.0f;
        Envelope::Params env;
        juce::uint64 age = 0;          // allocation order, for stealing
        bool isReleaseTrigger = false;
    };

    void prepare (double hostSampleRate) noexcept { hostRate = hostSampleRate; env.setSampleRate (hostSampleRate); }
    void start (const Start&) noexcept;

    // Adds into out[0..1][0..n). Pitch offset (semitones: fine tune + bend) ramps from 'semisStart' to 'semisEnd'.
    void render (float* outL, float* outR, int n, float semisStart, float semisEnd) noexcept;

    void release (float seconds) noexcept;            // note-off (or pedal up)
    void retrigger (float seconds) noexcept;          // same note struck again: short soft release
    void kill (float seconds = 0.005f) noexcept;      // stealing: very short fade
    void hardStop() noexcept { state = State::free; env.reset(); instrument = nullptr; slot = -1; }

    bool isFree() const noexcept { return state == State::free; }
    State getState() const noexcept { return state; }
    void setState (State s) noexcept { state = s; }
    int getNoteNumber() const noexcept { return noteNumber; }
    int getSlot() const noexcept { return slot; }
    juce::uint64 getAge() const noexcept { return age; }
    float getLevel() const noexcept { return env.getLevel() * velocityGain; }
    bool isReleaseTrigger() const noexcept { return releaseTrigger; }
    float getVelocity01() const noexcept { return velocity01; }
    double getPosition() const noexcept { return position; }

private:
    template <typename SampleType>
    void renderImpl (const SampleType* l, const SampleType* r, float scale, float* outL, float* outR, int n, double incStart, double incEnd) noexcept;

    const Instrument* instrument = nullptr;
    const SampleData* sample = nullptr;
    Envelope env;
    State state = State::free;
    int slot = -1, noteNumber = 60;
    float velocityGain = 1.0f, velocity01 = 1.0f;
    double hostRate = 44100.0, position = 0.0, baseSemis = 0.0, rateRatio = 1.0;
    juce::int64 endFrame = 0, loopStart = 0, loopEnd = 0;
    bool looping = false, releaseTrigger = false, wrapped = false;
    float endFadeFrames = 240.0f;
    juce::uint64 age = 0;
};
}
