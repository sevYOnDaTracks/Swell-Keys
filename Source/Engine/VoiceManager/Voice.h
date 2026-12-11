#pragma once
#include "Envelope.h"
#include "../SampleEngine/Instrument.h"
#include "../ReverseEngine/SampleReverse.h"

namespace swellkeys
{
// One playing note: reads a sample with 4-point Hermite interpolation, applies its envelope and gain.
// Everything is pre-allocated; render() never allocates, locks or touches the disk.
// Streamed samples: the voice reads the resident part from RAM and the rest from a DiskStreamer channel taken at
// start() (lock-free). The interpolation is the same; taps on either side of the resident / streamed boundary come
// from the right place, so the output is identical to a fully resident sample. If the data is late in real time the
// voice fades out (3 ms) and stops (DiskStreamer::underruns()); offline it waits for it (StreamContext::nonRealtime).
// If no channel is free, the voice plays the resident part and fades at its end (DiskStreamer::channelsExhausted()).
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
        reverse::SampleReverseParams reverse;   // Sample Reverse settings latched at note-on (release triggers: Forward)
    };

    // Shared by the voices of one VoiceManager.
    struct StreamContext
    {
        DiskStreamer* streamer = nullptr;
        const void* owner = nullptr;   // identifies the VoiceManager for DiskStreamer::isSlotBusy()
        bool nonRealtime = false;      // offline render: wait for late data instead of fading out
    };

    void setStreamContext (const StreamContext* c) noexcept { context = c; }
    void prepare (double hostSampleRate) noexcept { hostRate = hostSampleRate; env.setSampleRate (hostSampleRate); }
    void start (const Start&) noexcept;

    // Adds into out[0..1][0..n). Pitch offset (semitones: fine tune + bend) ramps from 'semisStart' to 'semisEnd'.
    void render (float* outL, float* outR, int n, float semisStart, float semisEnd) noexcept;

    void release (float seconds) noexcept;            // note-off (or pedal up)
    void retrigger (float seconds) noexcept;          // same note struck again: short soft release
    void kill (float seconds = 0.005f) noexcept;      // stealing: very short fade
    void hardStop() noexcept;                         // immediate stop; gives the streaming channel back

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
    int getStreamChannel() const noexcept { return channel; }
    bool isStreamStarved() const noexcept { return stalling; }

private:
    template <typename SampleType, bool streamed>
    void renderImpl (const SampleType* l, const SampleType* r, float scale, float* outL, float* outR, int n, double incStart, double incEnd) noexcept;
    bool waitForStream (juce::int64 idx) noexcept;
    void beginStall() noexcept;
    void renderStall (float* outL, float* outR, int n) noexcept;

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

    // Streaming (see DiskStreamer.h).
    const StreamContext* context = nullptr;
    int channel = -1;                       // DiskStreamer channel, -1 = none
    juce::int64 residentEnd = 0;            // frames below this are in RAM
    juce::int64 availEnd = 0;               // last known end of the data in the ring
    const float* ringL = nullptr;
    const float* ringR = nullptr;
    float lastOutL = 0.0f, lastOutR = 0.0f; // last output, held and faded if the data runs out
    bool stalling = false;
    int stallRemaining = 0, stallLength = 1;
};
}
