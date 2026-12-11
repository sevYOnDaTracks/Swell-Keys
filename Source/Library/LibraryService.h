#pragma once
#include "LibraryScanner/LibraryScanner.h"
#include "LibraryIndexer/LibraryIndex.h"
#include "../Engine/SampleEngine/InstrumentLoader.h"
#include <juce_events/juce_events.h>
#include <memory>

namespace swellkeys
{
// One per process (juce::SharedResourcePointer), shared by every SWELL KEYS instance:
//  - scans the library on a background thread and keeps the model,
//  - loads instruments for each plugin instance (latest request wins), never on the audio thread,
//  - shares loaded instruments between instances and keeps a small LRU cache within a memory budget,
//  - releases instruments retired by the audio threads (so nothing is ever freed on an audio thread),
//  - persists the versioned index (LibraryIndex.json).
class LibraryService : public juce::ChangeBroadcaster, private juce::Thread, private juce::AsyncUpdater
{
public:
    // Per plugin instance. The processor owns one through a shared_ptr; the service holds another while working.
    struct Client
    {
        // message thread -> service
        juce::CriticalSection lock;
        juce::String requestedId;
        std::atomic<int> requestGeneration { 0 };
        int servedGeneration = 0;                       // service thread only
        // service -> processor (called on the service thread, under 'lock', must be quick and lock-free inside)
        std::function<void (Instrument::Ptr, const juce::String& id, const juce::String& error)> deliver;
        std::atomic<float> progress { 1.0f };
        std::atomic<bool> loading { false };
        // audio thread -> service : instruments no longer used, released (deleted) off the audio thread
        juce::AbstractFifo retireFifo { 32 };
        std::array<Instrument*, 32> retired {};
        bool retire (Instrument* i) noexcept            // audio thread
        {
            auto scope = retireFifo.write (1);
            if (scope.blockSize1 > 0) { retired[(size_t) scope.startIndex1] = i; return true; }
            return false;
        }
        void releaseRetired() noexcept                  // any non-audio thread (one reader at a time)
        {
            auto scope = retireFifo.read (retireFifo.getNumReady());
            for (int i = 0; i < scope.blockSize1; ++i) retired[(size_t) (scope.startIndex1 + i)]->decReferenceCount();
            for (int i = 0; i < scope.blockSize2; ++i) retired[(size_t) (scope.startIndex2 + i)]->decReferenceCount();
        }
        // The last owner (processor or service, never the audio thread) releases what is still queued.
        ~Client() { releaseRetired(); }
    };

    LibraryService();
    ~LibraryService() override;

    std::shared_ptr<const LibraryModel> model() const;
    bool isScanning() const noexcept { return scanning.load(); }
    bool hasScanned() const noexcept { return scannedOnce.load(); }
    void rescan();                                     // async; ChangeBroadcaster fires when done
    void relocate (const juce::File& newRoot);         // remembers the new root and rescans
    juce::File root() const;

    void registerClient (std::shared_ptr<Client>);
    void unregisterClient (const std::shared_ptr<Client>&);
    void request (Client&, const juce::String& instrumentId);   // message thread (or any non-audio thread)
    void wake() { notify(); }

    size_t cachedBytes() const noexcept { return cacheBytes.load(); }   // lock-free (UI timer)
    void setCacheBudget (size_t bytes) noexcept { cacheBudget.store (bytes); }
    LoadOptions loadOptions() const { return options; }
    void setLoadOptions (const LoadOptions& o);        // affects the next loads (tests / tools)
    void setManualRoot (const juce::String& relativePath, int midiNote);   // mapping correction, then rescan
    void saveIndexNow();

private:
    void run() override;
    void handleAsyncUpdate() override { sendChangeMessage(); }
    void doScan();
    void serveClients();
    void drainRetired();
    void trimCache();
    void updateCacheBytes();   // with cacheLock held

    // cacheLock: cache + options (held briefly). indexLock: the persistent index (held during a scan,
    // never by the UI). Order when both are needed: cacheLock, then indexLock.
    mutable juce::CriticalSection modelLock, clientsLock, cacheLock, indexLock;
    std::shared_ptr<const LibraryModel> current;
    LibraryIndex index;
    DisplayNames names;
    std::vector<std::shared_ptr<Client>> clients;
    struct CacheEntry { Instrument::Ptr instrument; juce::uint32 lastUsed = 0; };
    std::map<juce::String, CacheEntry> cache;
    std::atomic<size_t> cacheBytes { 0 };
    std::atomic<size_t> cacheBudget { (size_t) 1024 * 1024 * 1024 };   // 1 GB of decoded instruments kept for instant recall
    std::atomic<bool> scanRequested { true }, scanning { false }, scannedOnce { false };
    LoadOptions options;
    juce::uint32 lastIndexSave = 0;
};
}
