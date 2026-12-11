#pragma once
#include "LibraryScanner/LibraryScanner.h"
#include "LibraryIndexer/LibraryIndex.h"
#include "../Engine/SampleEngine/InstrumentLoader.h"
#include "../Utilities/AppPaths.h"
#include <juce_events/juce_events.h>
#include <memory>

namespace swellkeys
{
// One per process (juce::SharedResourcePointer), shared by every Swell Keys instance:
//  - scans every library folder (main + imported, see paths::libraryRoots) on a background thread and keeps the model,
//  - loads instruments for each plugin instance (latest request wins), never on the audio thread,
//  - shares loaded instruments between instances and keeps a small LRU cache within a memory budget,
//  - releases instruments retired by the audio threads (so nothing is ever freed on an audio thread),
//  - persists one versioned index per library folder (LibraryIndex*.json, see paths::indexCacheFile),
//  - persists the cache budget and the streaming settings (Settings.json).
class LibraryService : public juce::ChangeBroadcaster, private juce::Thread, private juce::AsyncUpdater
{
public:
    // Per plugin instance. The processor owns one through a shared_ptr; the service holds another while working.
    struct Client
    {
        // message thread -> service
        juce::CriticalSection lock;
        juce::String requestedId;
        // Sample Reverse (phase 5): ask for the reverse-resident version of the instrument (streamed samples keep
        // LoadOptions::reverseResidentSeconds in RAM). Read with requestedId at the next request().
        std::atomic<bool> reverseResident { false };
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
    int scanCount() const noexcept { return scansDone.load(); }   // completed scans (lets a caller wait for a rescan)
    void rescan();                                     // async; ChangeBroadcaster fires when done
    void relocate (const juce::File& newRoot);         // main library: relocateLibrary ("", newRoot)
    juce::File root() const;                           // main library folder

    // Libraries (message thread). Each change is saved in Settings.json, then a rescan starts. When one fails,
    // lastError() says why (English, for the UI). Library files are never touched.
    juce::String importLibrary (const juce::File& folder);                      // label of the new library, or ""
    bool removeLibrary (const juce::String& label);                             // imported library; its index is deleted
    bool relocateLibrary (const juce::String& label, const juce::File& folder); // "" = main; label and ids kept
    juce::String lastError() const { return lastErrorText; }
    // Missing samples are reported until their file comes back or until this is called (see LibraryIndex):
    // forgets the missing samples of every available library, then rescans.
    void forgetMissing();

    void registerClient (std::shared_ptr<Client>);
    void unregisterClient (const std::shared_ptr<Client>&);
    void request (Client&, const juce::String& instrumentId);   // message thread (or any non-audio thread)
    // True when loading 'entry' with these options streams it (the instrument-level decision of loadInstrument).
    // Only such an instrument gets a separate reverse-resident version (cache key id + "#reverse").
    static bool wouldStream (const InstrumentEntry&, const LoadOptions&);
    static constexpr double kReverseResidentSeconds = 8.0;   // asked for by a reverse-resident request
    void wake() { notify(); }

    size_t cachedBytes() const noexcept { return cacheBytes.load(); }   // lock-free (UI timer)
    size_t cacheBudgetBytes() const noexcept { return cacheBudget.load(); }
    void setCacheBudget (size_t bytes);                // not persisted (tests / tools); trims at once
    // Persisted cache budget (Settings.json "cacheBudgetMB", 128..8192, default 1024). Trims at once: instruments
    // no instance uses are dropped, least recently used first, until the cache fits.
    static constexpr int minCacheMB = 128, maxCacheMB = 8192, defaultCacheMB = 1024;
    int cacheBudgetMB() const noexcept { return cacheMB.load(); }
    void setCacheBudgetMB (int megabytes);
    // Persisted streaming settings (Settings.json "streamingMode" off|auto|always, "preloadFrames" 8192..262144,
    // default 65536), passed to the loader in LoadOptions. A change drops the cached instruments so the next
    // loads use it (instruments in use stay alive in their instances until replaced).
    static constexpr int minPreloadFrames = 8192, maxPreloadFrames = 262144, defaultPreloadFrames = 65536;
    StreamingMode streamingMode() const;
    int preloadFrames() const;
    void setStreaming (StreamingMode, int preloadFrames);
    static juce::String streamingModeName (StreamingMode);           // "off", "auto", "always"
    static StreamingMode streamingModeFromName (const juce::String&); // unknown -> automatic

    LoadOptions loadOptions() const { const juce::ScopedLock sl (cacheLock); return options; }
    void setLoadOptions (const LoadOptions& o);        // affects the next loads (tests / tools), not persisted
    void setManualRoot (const juce::String& relativePath, int midiNote);   // main library: mapping correction, then rescan
    // Any library: 'relativePath' is relative to the library of 'instrumentId' (as in SampleEntry::relativePath).
    void setManualRoot (const juce::String& instrumentId, const juce::String& relativePath, int midiNote);
    void saveIndexNow();                               // writes every index with unsaved changes

private:
    void run() override;
    void handleAsyncUpdate() override { sendChangeMessage(); }
    void doScan();
    void serveClients();
    void drainRetired();
    void trimCache();
    void updateCacheBytes();   // with cacheLock held
    LibraryIndex& indexFor (const juce::String& label);   // with indexLock held; loads the index file on first use
    void saveDirtyIndexes();   // with indexLock held

    // cacheLock: cache + options (held briefly). indexLock: the persistent indexes (held during a scan,
    // never by the UI except for setManualRoot). stateLock: pending removals (held briefly).
    // Order when several are needed: cacheLock, then indexLock.
    mutable juce::CriticalSection modelLock, clientsLock, cacheLock, indexLock, stateLock;
    std::shared_ptr<const LibraryModel> current;
    std::map<juce::String, LibraryIndex> indexes;      // by library label ("" = main)
    // Size and date of each index file when this process last read or wrote it: a different stamp means another
    // process (host, standalone app) wrote it since, and it is merged in before this copy is used or saved.
    struct FileStamp
    {
        juce::int64 size = -1, modTime = 0;
        bool operator== (const FileStamp& o) const { return size == o.size && modTime == o.modTime; }
        static FileStamp of (const juce::File&);
    };
    std::map<juce::String, FileStamp> indexStamps;
    void mergeIfChangedOnDisk (const juce::String& label, LibraryIndex&);   // with indexLock held
    void saveIndex (const juce::String& label, LibraryIndex&);              // with indexLock held
    juce::StringArray removedLabels;                   // removed libraries whose index file must go (stateLock)
    DisplayNames names;
    std::vector<std::shared_ptr<Client>> clients;
    struct CacheEntry { Instrument::Ptr instrument; juce::uint32 lastUsed = 0; };
    std::map<juce::String, CacheEntry> cache;
    std::atomic<size_t> cacheBytes { 0 };
    std::atomic<size_t> cacheBudget { (size_t) defaultCacheMB * 1024 * 1024 };   // decoded instruments kept for instant recall
    std::atomic<int> cacheMB { defaultCacheMB };
    std::atomic<bool> scanRequested { true }, scanning { false }, scannedOnce { false }, forgetRequested { false };
    std::atomic<int> scansDone { 0 };
    LoadOptions options;
    juce::String lastErrorText;                        // message thread
    juce::uint32 lastIndexSave = 0;
};
}
