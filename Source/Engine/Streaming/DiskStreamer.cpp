#include "DiskStreamer.h"
#include "../SampleEngine/SampleDecode.h"

namespace swellkeys
{
namespace
{
    constexpr int kMaxOpenReaders = 16;
    constexpr int kMinChunk = 1024;            // don't wake the disk for less, unless it completes the file
    constexpr juce::uint32 kCloseReadersAfterMs = 2000;
    constexpr juce::int64 kRingMask = DiskStreamer::kRingFrames - 1;
    static_assert ((DiskStreamer::kRingFrames & (DiskStreamer::kRingFrames - 1)) == 0, "ring size must be a power of two");
}

DiskStreamer::DiskStreamer() : juce::Thread ("Swell Keys disk streamer")
{
}

DiskStreamer::~DiskStreamer()
{
    stopThread (4000);
    // Voices hold a SharedResourcePointer to this object, so none is playing any more; release what channels still hold.
    if (auto* p = pool.load())
        for (int i = 0; i < kNumChannels; ++i)
            if (p[i].source != nullptr) { p[i].source->decReferenceCount(); p[i].source = nullptr; }
    closeAllReaders();
}

void DiskStreamer::ensureReady()
{
    const juce::ScopedLock sl (setupLock);
    if (pool.load() != nullptr) return;
    formats = std::make_unique<juce::AudioFormatManager>();
    formats->registerBasicFormats();
    scratch16.calloc ((size_t) kReadChunk * 2);
    scratchInts.calloc ((size_t) kReadChunk * 2);
    scratch32.calloc ((size_t) kReadChunk * 2);
    readBuffer = std::make_unique<juce::AudioBuffer<float>> (2, kReadChunk);
    ringMemory.calloc ((size_t) kNumChannels * 2 * (size_t) kRingFrames);
    channelStorage.reset (new Channel[(size_t) kNumChannels]);
    pool.store (channelStorage.get(), std::memory_order_release);   // the audio thread may use the pool from now on
    startThread (juce::Thread::Priority::high);
}

//==============================================================================
int DiskStreamer::acquire (const void* owner, int slot, StreamSource* source) noexcept
{
    auto* p = pool.load (std::memory_order_acquire);
    if (p == nullptr || source == nullptr) { exhaustedCount.fetch_add (1, std::memory_order_relaxed); return -1; }
    const int limit = juce::jlimit (0, (int) kNumChannels, channelLimit.load (std::memory_order_relaxed));
    for (int i = 0; i < limit; ++i)
    {
        auto& ch = p[i];
        int expected = (int) ChannelState::idle;
        if (ch.state.load (std::memory_order_relaxed) != expected
            || ! ch.state.compare_exchange_strong (expected, (int) ChannelState::claimed, std::memory_order_acq_rel))
            continue;
        source->incReferenceCount();   // atomic increment only; the streamer thread drops it
        ch.source = source;
        ch.owner.store (owner, std::memory_order_relaxed);
        ch.slot.store (slot, std::memory_order_relaxed);
        ch.failed.store (false, std::memory_order_relaxed);
        ch.writeEnd.store (source->firstStreamedFrame, std::memory_order_relaxed);
        ch.readPos.store (source->firstStreamedFrame, std::memory_order_relaxed);
        ch.state.store ((int) ChannelState::active, std::memory_order_release);
        return i;
    }
    exhaustedCount.fetch_add (1, std::memory_order_relaxed);
    return -1;
}

void DiskStreamer::release (int channel) noexcept
{
    if (! juce::isPositiveAndBelow (channel, (int) kNumChannels) || ! isReady()) return;
    channelAt (channel).state.store ((int) ChannelState::cancelling, std::memory_order_release);
}

void DiskStreamer::consumedUpTo (int channel, juce::int64 frame) noexcept
{
    auto& ch = channelAt (channel);
    if (frame > ch.readPos.load (std::memory_order_relaxed))
        ch.readPos.store (frame, std::memory_order_release);
}

void DiskStreamer::requestService() noexcept { workEvent.signal(); }

void DiskStreamer::waitForService (int ms) noexcept
{
    const auto before = passCount.load (std::memory_order_acquire);
    workEvent.signal();
    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (passCount.load (std::memory_order_acquire) == before && juce::Time::getMillisecondCounter() < deadline)
        servicedEvent.wait (1);
}

bool DiskStreamer::isSlotBusy (const void* owner, int slot) const noexcept
{
    auto* p = pool.load (std::memory_order_acquire);
    if (p == nullptr) return false;
    for (int i = 0; i < kNumChannels; ++i)
        if (p[i].state.load (std::memory_order_acquire) != (int) ChannelState::idle
            && p[i].owner.load (std::memory_order_relaxed) == owner && p[i].slot.load (std::memory_order_relaxed) == slot)
            return true;
    return false;
}

int DiskStreamer::channelsHeldBy (const void* owner) const noexcept
{
    auto* p = pool.load (std::memory_order_acquire);
    int n = 0;
    if (p != nullptr)
        for (int i = 0; i < kNumChannels; ++i)
            n += p[i].state.load (std::memory_order_acquire) != (int) ChannelState::idle && p[i].owner.load (std::memory_order_relaxed) == owner;
    return n;
}

int DiskStreamer::activeStreams() const noexcept
{
    return kNumChannels - countChannels (ChannelState::idle);
}

int DiskStreamer::countChannels (ChannelState s) const noexcept
{
    auto* p = pool.load (std::memory_order_acquire);
    if (p == nullptr) return s == ChannelState::idle ? (int) kNumChannels : 0;
    int n = 0;
    for (int i = 0; i < kNumChannels; ++i) n += p[i].state.load (std::memory_order_acquire) == (int) s;
    return n;
}

DiskStreamer::ChannelState DiskStreamer::channelState (int channel) const noexcept
{
    auto* p = pool.load (std::memory_order_acquire);
    if (p == nullptr || ! juce::isPositiveAndBelow (channel, (int) kNumChannels)) return ChannelState::idle;
    return (ChannelState) p[channel].state.load (std::memory_order_acquire);
}

void DiskStreamer::resetStatistics() noexcept
{
    underrunCount = 0; exhaustedCount = 0; readErrorCount = 0;
}

void DiskStreamer::setPausedForTesting (bool p) noexcept { paused = p; workEvent.signal(); }
void DiskStreamer::setChannelLimitForTesting (int n) noexcept { channelLimit = juce::jlimit (0, (int) kNumChannels, n); }

bool DiskStreamer::waitUntilAllIdle (int timeoutMs)
{
    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
    while (activeStreams() > 0)
    {
        if (juce::Time::getMillisecondCounter() >= deadline) return false;
        workEvent.signal();
        juce::Thread::sleep (1);
    }
    return true;
}

//==============================================================================
// Streamer thread.
void DiskStreamer::run()
{
    while (! threadShouldExit())
    {
        bool worked = false;
        if (! paused.load())
        {
            worked = servicePass();
            if (activeStreams() > 0) lastActivity = juce::Time::getMillisecondCounter();
            else if (! readers.empty() && juce::Time::getMillisecondCounter() - lastActivity > kCloseReadersAfterMs)
                closeAllReaders();   // nothing plays: don't keep files open
        }
        passCount.fetch_add (1, std::memory_order_release);
        servicedEvent.signal();
        if (! worked)
            // Realtime voices never signal (that would take a lock on the audio thread): poll quickly while
            // streams are running. The preload in RAM covers far more than this latency.
            workEvent.wait (activeStreams() > 0 ? 1 : 10);
    }
}

bool DiskStreamer::acknowledgeCancels()
{
    bool any = false;
    auto* p = pool.load (std::memory_order_acquire);
    for (int i = 0; i < kNumChannels; ++i)
    {
        auto& ch = p[i];
        if (ch.state.load (std::memory_order_acquire) != (int) ChannelState::cancelling) continue;
        if (ch.source != nullptr) { ch.source->decReferenceCount(); ch.source = nullptr; }   // may free it, here (not audio)
        ch.owner.store (nullptr, std::memory_order_relaxed);
        ch.slot.store (-1, std::memory_order_relaxed);
        ch.state.store ((int) ChannelState::idle, std::memory_order_release);   // reusable from now on
        any = true;
    }
    return any;
}

bool DiskStreamer::servicePass()
{
    auto* p = pool.load (std::memory_order_acquire);
    if (p == nullptr) return false;
    bool worked = acknowledgeCancels();
    // Serve the channel with the least data ahead first, one chunk at a time, until every ring is full.
    for (;;)
    {
        if (threadShouldExit() || paused.load()) break;
        acknowledgeCancels();
        int best = -1;
        juce::int64 bestAhead = 0;
        for (int i = 0; i < kNumChannels; ++i)
        {
            auto& ch = p[i];
            if (ch.state.load (std::memory_order_acquire) != (int) ChannelState::active || ch.failed.load (std::memory_order_relaxed)) continue;
            const auto dataEnd = ch.source->totalFrames + kTailFrames;
            const auto w = ch.writeEnd.load (std::memory_order_relaxed);
            const auto r = ch.readPos.load (std::memory_order_acquire);
            const auto room = juce::jmin (r + kRingFrames, dataEnd) - w;
            if (room <= 0 || (room < kMinChunk && w + room < dataEnd)) continue;
            const auto ahead = w - r;
            if (best < 0 || ahead < bestAhead) { best = i; bestAhead = ahead; }
        }
        if (best < 0) break;
        fill (p[best], best);
        worked = true;
    }
    return worked;
}

void DiskStreamer::fill (Channel& ch, int index)
{
    const auto& src = *ch.source;
    const auto dataEnd = src.totalFrames + kTailFrames;
    const auto w = ch.writeEnd.load (std::memory_order_relaxed);
    const auto r = ch.readPos.load (std::memory_order_acquire);
    const int n = (int) juce::jmin<juce::int64> (kReadChunk, juce::jmin (r + kRingFrames, dataEnd) - w);
    if (n <= 0) return;

    float* planes[2] = { ringMemory.get() + (size_t) index * 2 * (size_t) kRingFrames,
                         ringMemory.get() + ((size_t) index * 2 + 1) * (size_t) kRingFrames };
    // Frames of the file in this chunk, then zero frames after its end.
    const int fromFile = (int) juce::jlimit<juce::int64> (0, n, src.totalFrames - w);
    if (fromFile > 0)
    {
        auto* reader = readerFor (src);
        bool ok = reader != nullptr;
        if (ok && src.isInt16)
        {
            juce::int16* d16[2] = { scratch16.get(), scratch16.get() + kReadChunk };
            ok = decode::readInt16 (*reader, src.numChannels, w, fromFile, scratchInts.get(), d16);
            if (ok)
                for (int c = 0; c < src.numChannels; ++c)
                    for (int i = 0; i < fromFile; ++i) planes[c][(w + i) & kRingMask] = (float) d16[c][i];
        }
        else if (ok)
        {
            float* d32[2] = { scratch32.get(), scratch32.get() + kReadChunk };
            ok = decode::readFloat (*reader, src.numChannels, w, fromFile, *readBuffer, d32);
            if (ok)
                for (int c = 0; c < src.numChannels; ++c)
                    for (int i = 0; i < fromFile; ++i) planes[c][(w + i) & kRingMask] = d32[c][i];
        }
        if (! ok)
        {
            readErrorCount.fetch_add (1, std::memory_order_relaxed);
            ch.failed.store (true, std::memory_order_release);   // the voice fades out
            return;
        }
    }
    for (int i = fromFile; i < n; ++i)
        for (int c = 0; c < src.numChannels; ++c) planes[c][(w + i) & kRingMask] = 0.0f;
    ch.writeEnd.store (w + n, std::memory_order_release);
}

juce::AudioFormatReader* DiskStreamer::readerFor (const StreamSource& src)
{
    const auto now = juce::Time::getMillisecondCounter();
    const auto path = src.file.getFullPathName();
    for (auto& r : readers)
        if (r.path == path && r.fileSize == src.fileSize && r.modTime == src.modTime) { r.lastUse = now; return r.reader.get(); }

    // A file that changed since the instrument was loaded would not continue its resident part: refuse it.
    if (! src.file.existsAsFile() || src.file.getSize() != src.fileSize || src.file.getLastModificationTime().toMilliseconds() != src.modTime)
        return nullptr;
    std::unique_ptr<juce::AudioFormatReader> reader (formats->createReaderFor (src.file));
    if (reader == nullptr || reader->lengthInSamples < src.totalFrames || decode::channelsFor (*reader) != src.numChannels
        || decode::storesInt16 (*reader) != src.isInt16)
        return nullptr;

    if ((int) readers.size() >= kMaxOpenReaders)
    {
        auto oldest = std::min_element (readers.begin(), readers.end(), [] (auto& a, auto& b) { return a.lastUse < b.lastUse; });
        readers.erase (oldest);
    }
    readers.push_back ({ path, src.fileSize, src.modTime, std::move (reader), now });
    openReaders = (int) readers.size();
    return readers.back().reader.get();
}

void DiskStreamer::closeAllReaders()
{
    readers.clear();
    openReaders = 0;
}
}
