#pragma once
#include "Voice.h"
#include <array>

namespace swellkeys
{
// Polyphony, voice allocation and stealing, sustain pedal, repeated notes, release triggers.
// Audio thread only (except construction, prepare and destruction). Fixed pool: no allocation while playing.
// Streamed samples use channels of the process-wide DiskStreamer (held here, so it outlives every voice).
class VoiceManager
{
public:
    VoiceManager();
    ~VoiceManager();   // gives every streaming channel back

    static constexpr int kMaxPolyphony = 256;
    static constexpr int kSpareVoices = 64;          // voices fading out after being stolen don't count
    static constexpr int kPoolSize = kMaxPolyphony + kSpareVoices;

    struct Settings
    {
        int polyphony = 128;
        Envelope::Params env;
        float velocitySensitivity = 0.85f;   // 0 = every note at full level, 1 = full dynamic range
        int transpose = 0;                   // semitones, applied when a note starts (selects the sample)
        float retriggerFade = 0.12f;         // seconds: a re-struck note fades its previous voice this fast
        float stealFade = 0.005f;
        float releaseTriggerGain = 0.6f;     // relative level of release-trigger samples
        reverse::SampleReverseParams reverse; // Sample Reverse (filled by the processor every block, latched per note)
    };

    void prepare (double sampleRate);
    void setSettings (const Settings& s) noexcept { settings = s; }
    const Settings& getSettings() const noexcept { return settings; }

    // instrumentSlot: index used by the processor to keep the instrument alive while voices use it.
    void noteOn (const Instrument* instrument, int instrumentSlot, int note, int velocity) noexcept;
    // Note-off: release triggers use the instrument, slot and key stored when the note started.
    void noteOff (int note) noexcept;
    void setSustainPedal (bool down) noexcept;
    void allNotesOff() noexcept;           // releases every voice normally (CC 123)
    void allSoundOff() noexcept;           // fast fade of everything (CC 120, transport jumps, licence loss)
    void killSlot (int slot) noexcept;     // fast fade of voices using an instrument slot
    void resetImmediately() noexcept;      // hard stop (prepare / reset only)

    // Offline rendering (call every block with AudioProcessor::isNonRealtime()): streamed voices wait for late
    // data (bounded, see DiskStreamer::kNonRealtimeWaitMs) instead of fading out with an underrun.
    void setNonRealtime (bool offline) noexcept { streamContext.nonRealtime = offline; }
    bool isNonRealtime() const noexcept { return streamContext.nonRealtime; }
    DiskStreamer& getStreamer() const noexcept { return streamer.getObject(); }   // statistics: underruns(), activeStreams(), ramBytes()
    int streamingChannelsHeld() const noexcept;      // channels used by this manager, including ones being given back

    // Adds every voice into the buffers. semis = fine tune + pitch bend, ramped over the block.
    void render (float* left, float* right, int numSamples, float semisStart, float semisEnd) noexcept;

    int activeVoiceCount() const noexcept;           // all sounding voices, including fading ones
    int countForSlot (int slot) const noexcept;
    // True while a voice plays from the slot, a key / pedal-held note may still fire a release trigger from it,
    // or a streaming channel taken for it has not been acknowledged idle by the streamer thread yet.
    bool isSlotInUse (int slot) const noexcept;
    bool isSustainDown() const noexcept { return sustainDown; }
    bool isKeyDown (int note) const noexcept { return juce::isPositiveAndBelow (note, 128) && keyDown[(size_t) note]; }

    static float velocityToGain (int velocity, float sensitivity) noexcept;

private:
    Voice* allocate() noexcept;
    void startVoice (const Instrument*, int slot, int zone, int note, int playedKey, int velocity, bool releaseTrigger) noexcept;
    void fireReleaseTriggers (int note) noexcept;
    void clearNoteInfo() noexcept;

    juce::SharedResourcePointer<DiskStreamer> streamer;
    Voice::StreamContext streamContext;
    std::array<Voice, kPoolSize> voices;
    Settings settings;
    bool sustainDown = false;
    std::array<bool, 128> keyDown {};
    std::array<juce::uint8, 128> noteVelocity {};
    // What each key started (so its release trigger matches it even after a switch or transpose change).
    struct NoteInfo { const Instrument* instrument = nullptr; int slot = -1; int playedKey = 0; bool releasePending = false; };
    std::array<NoteInfo, 128> noteInfo {};
    std::array<int, 128> rrCounter {};
    juce::uint64 ageCounter = 0;
    juce::Random random;

    JUCE_DECLARE_NON_COPYABLE (VoiceManager)   // voices point at streamContext
};
}
