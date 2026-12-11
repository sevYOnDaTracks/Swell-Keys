#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <memory>
#include <vector>

namespace juce { class AudioFormatReader; class AudioFormatManager; }

// Disk streaming of long samples. See Documentation/PHASE3_DESIGN.md section 5.
namespace swellkeys
{
// What the streamer needs to read the part of a sample that is not resident in RAM. Immutable once the instrument
// is built. Reference counted: a streaming channel holds its own reference while it is not idle, so the file
// description can never be freed under a read in progress, even if the instrument is dropped meanwhile.
struct StreamSource : public juce::ReferenceCountedObject
{
    using Ptr = juce::ReferenceCountedObjectPtr<StreamSource>;

    juce::File file;
    juce::int64 fileSize = 0, modTime = 0;   // as seen at load: a file changed since then is refused (data would not match)
    juce::int64 totalFrames = 0;             // frames in the file (SampleData::endFrame)
    juce::int64 firstStreamedFrame = 0;      // frames [0, firstStreamedFrame) are resident (SampleData::numFrames)
    int numChannels = 1;                     // as decoded: 1 or 2
    bool isInt16 = true;                     // same storage conversion as the RAM decode (see SampleDecode.h)
    double sampleRate = 44100;
};

// One per process (use it through juce::SharedResourcePointer). Owns a fixed pool of channels and one reading thread.
//
// RAM: kNumChannels x 2 x kRingFrames floats = 256 x 2 x 65536 x 4 bytes = 128 MiB, allocated once, lazily, by
// ensureReady() (called by the loader, off the audio thread) when the first instrument with streamed samples is
// loaded. Nothing is allocated while no instrument streams.
//
// Ring size: in real time a host renders a whole block in a short burst, far faster than the disk thread can read,
// so what one block reads must already be in the ring when the block starts. The voice gives frames back every few
// hundred samples (consumedUpTo), but only the end of the previous block is guaranteed. A ring of 65536 frames lets
// one block read up to about 32768 frames with a block of margin for the streamer: 8192-sample host buffers at
// +24 semitones of a 48 kHz file (4x speed), or 4096-sample buffers at 8x speed (96 kHz file at +24).
//
// Channel state machine (one atomic per channel):
//
//     idle --(voice, CAS on the audio thread)--> claimed --(same call)--> active
//     active --(voice ends: release())--> cancelling --(streamer thread acknowledges)--> idle
//
//  - Only the audio thread leaves 'idle' (lock-free compare-and-swap, bounded scan of the pool).
//  - Only the streamer thread enters 'idle'. It does so between two reads, after dropping its reference to the
//    StreamSource and clearing the owner: a channel is never reused, and never reported idle, while a read for it
//    may still be running.
//  - VoiceManager::isSlotInUse() stays true while a channel claimed for that slot is not back to 'idle', so an
//    instrument slot is only retired once the streamer has let go of it.
//
// Ring buffer of an active channel (single producer: the streamer thread, single consumer: the voice):
//  frames are addressed by their absolute index in the file, stored at ring[frame & (kRingFrames - 1)].
//  'writeEnd' (written by the streamer, release) = first frame not yet available. 'readPos' (written by the voice,
//  release) = lowest frame the voice may still read. The streamer only writes frames in [writeEnd, readPos + size),
//  the voice only reads frames in [readPos, writeEnd): the two never touch the same memory at the same time.
//  After the end of the file the streamer serves kTailFrames zero frames, like the zero padding of a resident sample.
class DiskStreamer : private juce::Thread
{
public:
    static constexpr int kNumChannels = 256;
    static constexpr int kRingFrames = 65536;        // 340 ms at 4x speed (+24 semitones) of a 48 kHz file (see above)
    static constexpr int kTailFrames = 4;
    static constexpr int kReadChunk = 8192;          // frames read per visit of a channel
    static constexpr int kNonRealtimeWaitMs = 3000;  // offline render: longest wait for data before giving up

    enum class ChannelState : int { idle = 0, claimed, active, cancelling };

    DiskStreamer();
    ~DiskStreamer() override;

    // Allocates the channels and starts the thread (first call only). Never on the audio thread.
    void ensureReady();
    bool isReady() const noexcept { return pool.load (std::memory_order_acquire) != nullptr; }

    //==========================================================================================================
    // Audio thread (lock-free, allocation-free).

    // Claims a channel for 'source', ring starting at source->firstStreamedFrame. Returns -1 if none is free
    // (counted in channelsExhausted()). 'owner' and 'slot' identify the user for isSlotBusy().
    int acquire (const void* owner, int slot, StreamSource* source) noexcept;
    // The voice is done with the channel: it goes to 'cancelling' until the streamer thread acknowledges.
    void release (int channel) noexcept;

    const float* ring (int channel, int plane) const noexcept { return ringMemory.get() + ((size_t) channel * 2 + (size_t) plane) * (size_t) kRingFrames; }
    juce::int64 availableEnd (int channel) const noexcept { return channelAt (channel).writeEnd.load (std::memory_order_acquire); }
    bool hasFailed (int channel) const noexcept { return channelAt (channel).failed.load (std::memory_order_acquire); }
    // The voice will not read frames before 'frame' any more: the streamer may overwrite them.
    void consumedUpTo (int channel, juce::int64 frame) noexcept;
    void countUnderrun() noexcept { underrunCount.fetch_add (1, std::memory_order_relaxed); }

    // Non-realtime rendering only (they take a lock): wakes the thread / waits until it has completed a pass.
    void requestService() noexcept;
    void waitForService (int ms) noexcept;

    // True while a channel claimed by 'owner' for 'slot' is not back to idle.
    bool isSlotBusy (const void* owner, int slot) const noexcept;
    int channelsHeldBy (const void* owner) const noexcept;

    //==========================================================================================================
    // Statistics (any thread).
    int underruns() const noexcept         { return underrunCount.load (std::memory_order_relaxed); }
    int channelsExhausted() const noexcept { return exhaustedCount.load (std::memory_order_relaxed); }
    int readErrors() const noexcept        { return readErrorCount.load (std::memory_order_relaxed); }
    int activeStreams() const noexcept;    // channels not idle (including the ones being cancelled)
    size_t ramBytes() const noexcept       { return isReady() ? (size_t) kNumChannels * 2u * (size_t) kRingFrames * sizeof (float) : 0u; }
    void resetStatistics() noexcept;

    //==========================================================================================================
    // Test hooks.
    void setPausedForTesting (bool paused) noexcept;        // the thread neither reads nor acknowledges cancels
    void setChannelLimitForTesting (int maxChannels) noexcept; // acquire() only uses the first n channels
    ChannelState channelState (int channel) const noexcept;
    int countChannels (ChannelState) const noexcept;
    bool waitUntilAllIdle (int timeoutMs);                  // message / test thread
    int openReaderCountForTesting() const noexcept { return openReaders.load(); }

private:
    struct alignas (64) Channel
    {
        std::atomic<int> state { (int) ChannelState::idle };
        std::atomic<juce::int64> writeEnd { 0 }, readPos { 0 };
        std::atomic<bool> failed { false };
        std::atomic<const void*> owner { nullptr };
        std::atomic<int> slot { -1 };
        // Written by the claimer before the 'active' release store, cleared by the streamer before 'idle'.
        StreamSource* source = nullptr;
    };

    struct OpenReader
    {
        juce::String path;
        juce::int64 fileSize = 0, modTime = 0;
        std::unique_ptr<juce::AudioFormatReader> reader;
        juce::uint32 lastUse = 0;
    };

    void run() override;
    bool servicePass();
    bool acknowledgeCancels();
    void fill (Channel&, int index);
    juce::AudioFormatReader* readerFor (const StreamSource&);
    void closeAllReaders();

    Channel& channelAt (int i) const noexcept { return pool.load (std::memory_order_relaxed)[i]; }

    std::atomic<Channel*> pool { nullptr };
    std::unique_ptr<Channel[]> channelStorage;
    juce::HeapBlock<float> ringMemory;
    juce::CriticalSection setupLock;

    std::atomic<int> underrunCount { 0 }, exhaustedCount { 0 }, readErrorCount { 0 };
    std::atomic<int> channelLimit { kNumChannels };
    std::atomic<bool> paused { false };
    std::atomic<juce::uint32> passCount { 0 };
    std::atomic<int> openReaders { 0 };
    juce::WaitableEvent workEvent, servicedEvent;

    // Streamer thread only.
    std::unique_ptr<juce::AudioFormatManager> formats;
    std::vector<OpenReader> readers;
    juce::uint32 lastActivity = 0;
    juce::HeapBlock<juce::int16> scratch16;
    juce::HeapBlock<int> scratchInts;
    juce::HeapBlock<float> scratch32;
    std::unique_ptr<juce::AudioBuffer<float>> readBuffer;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DiskStreamer)
};
}
