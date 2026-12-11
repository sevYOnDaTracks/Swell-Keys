#include "LibraryService.h"

namespace swellkeys
{
namespace
{
// A number from Settings.json, or 'fallback' when the key is absent or not a number (hand-edited file).
int settingInt (const juce::var& settings, const char* key, int fallback, int lo, int hi)
{
    const auto v = settings.getProperty (key, {});
    if (! (v.isInt() || v.isInt64() || v.isDouble())) return fallback;
    return juce::jlimit (lo, hi, (int) v);
}
}

LibraryService::LibraryService() : juce::Thread ("Swell Keys library")
{
    names.loadBuiltIn();
    // Machine-wide preferences, shared by every instance (indexes are loaded by the first scan).
    const auto s = paths::loadSettings();
    const int mb = settingInt (s, "cacheBudgetMB", defaultCacheMB, minCacheMB, maxCacheMB);
    cacheMB = mb;
    cacheBudget = (size_t) mb * 1024 * 1024;
    options.streaming = streamingModeFromName (s.getProperty ("streamingMode", "auto").toString());
    options.preloadFrames = settingInt (s, "preloadFrames", defaultPreloadFrames, minPreloadFrames, maxPreloadFrames);
    current = std::make_shared<LibraryModel>();
    startThread (juce::Thread::Priority::normal);
}

LibraryService::~LibraryService()
{
    cancelPendingUpdate();
    signalThreadShouldExit();
    notify();
    stopThread (10000);
    drainRetired();
    const juce::ScopedLock sl (indexLock);
    saveDirtyIndexes();
}

std::shared_ptr<const LibraryModel> LibraryService::model() const
{
    const juce::ScopedLock sl (modelLock);
    return current;
}

juce::File LibraryService::root() const { return paths::libraryRoot(); }

void LibraryService::rescan() { scanRequested = true; notify(); }

void LibraryService::relocate (const juce::File& newRoot) { relocateLibrary ({}, newRoot); }

juce::String LibraryService::importLibrary (const juce::File& folder)
{
    juce::String error;
    const auto label = paths::addExtraLibraryRoot (folder, error);
    lastErrorText = error;
    if (label.isNotEmpty()) rescan();
    return label;
}

bool LibraryService::removeLibrary (const juce::String& label)
{
    if (! paths::removeExtraLibraryRoot (label))
    {
        lastErrorText = "Unknown library: " + label;
        return false;
    }
    lastErrorText = {};
    {
        // The scan thread owns the indexes: it drops this one (and deletes its file) at the next scan.
        const juce::ScopedLock sl (stateLock);
        removedLabels.addIfNotAlreadyThere (label);
    }
    rescan();
    return true;
}

bool LibraryService::relocateLibrary (const juce::String& label, const juce::File& folder)
{
    juce::String error;
    const bool ok = paths::relocateLibraryRoot (label, folder, error);
    lastErrorText = error;
    if (ok) rescan();
    return ok;
}

void LibraryService::forgetMissing()
{
    forgetRequested = true;
    rescan();
}

juce::String LibraryService::streamingModeName (StreamingMode m)
{
    return m == StreamingMode::off ? "off" : m == StreamingMode::always ? "always" : "auto";
}

StreamingMode LibraryService::streamingModeFromName (const juce::String& n)
{
    if (n == "off") return StreamingMode::off;
    if (n == "always") return StreamingMode::always;
    return StreamingMode::automatic;
}

StreamingMode LibraryService::streamingMode() const { const juce::ScopedLock sl (cacheLock); return options.streaming; }
int LibraryService::preloadFrames() const            { const juce::ScopedLock sl (cacheLock); return options.preloadFrames; }

void LibraryService::setStreaming (StreamingMode mode, int frames)
{
    frames = juce::jlimit ((int) minPreloadFrames, (int) maxPreloadFrames, frames);
    paths::updateSettings ([&] (juce::DynamicObject& o)
    {
        o.setProperty ("streamingMode", streamingModeName (mode));
        o.setProperty ("preloadFrames", frames);
    });
    const juce::ScopedLock sl (cacheLock);
    if (options.streaming == mode && options.preloadFrames == frames) return;
    options.streaming = mode;
    options.preloadFrames = frames;
    // Cached instruments were built with the old settings: the next request reloads. Instances playing one
    // keep their own reference, so nothing in use is freed here.
    cache.clear();
    updateCacheBytes();
}

void LibraryService::setCacheBudget (size_t bytes)
{
    cacheBudget.store (bytes);
    trimCache();
}

void LibraryService::setCacheBudgetMB (int mb)
{
    mb = juce::jlimit ((int) minCacheMB, (int) maxCacheMB, mb);
    paths::updateSettings ([&] (juce::DynamicObject& o) { o.setProperty ("cacheBudgetMB", mb); });
    cacheMB = mb;
    setCacheBudget ((size_t) mb * 1024 * 1024);
}

void LibraryService::setLoadOptions (const LoadOptions& o)
{
    const juce::ScopedLock sl (cacheLock);
    options = o;
    cache.clear();
    updateCacheBytes();
}

void LibraryService::setManualRoot (const juce::String& path, int note)
{
    {
        const juce::ScopedLock sl (indexLock);
        indexFor ({}).setManualRoot (path, note);
    }
    rescan();
}

void LibraryService::setManualRoot (const juce::String& instrumentId, const juce::String& path, int note)
{
    // The scanned entry knows its library (a main-library folder may itself start with '+'); the id is parsed
    // only for an instrument that is not in the current model.
    auto label = LibraryScanner::labelOfId (instrumentId);
    const auto m = model();
    if (const auto* e = m->find (instrumentId); e != nullptr && juce::isPositiveAndBelow (e->rootIndex, (int) m->roots.size()))
        label = m->roots[(size_t) e->rootIndex].label;
    {
        const juce::ScopedLock sl (indexLock);
        indexFor (label).setManualRoot (path, note);
    }
    rescan();
}

LibraryService::FileStamp LibraryService::FileStamp::of (const juce::File& f)
{
    if (! f.existsAsFile()) return {};
    return { f.getSize(), f.getLastModificationTime().toMilliseconds() };
}

LibraryIndex& LibraryService::indexFor (const juce::String& label)
{
    auto it = indexes.find (label);
    if (it == indexes.end())
    {
        const auto file = paths::indexCacheFile (label);
        it = indexes.emplace (label, LibraryIndex()).first;
        indexStamps[label] = FileStamp::of (file);
        it->second.load (file);   // missing / other format: starts empty
    }
    else
        mergeIfChangedOnDisk (label, it->second);
    return it->second;
}

void LibraryService::mergeIfChangedOnDisk (const juce::String& label, LibraryIndex& idx)
{
    // Several processes share the index files: re-read before use or write, never write a stale copy over another
    // process's work (its 'Forget missing', its manual roots, its analyses).
    const auto file = paths::indexCacheFile (label);
    const auto stamp = FileStamp::of (file);
    auto& known = indexStamps[label];
    if (stamp == known || stamp.size < 0) return;   // unchanged, or deleted (library removed elsewhere: next scan)
    LibraryIndex newer;
    if (newer.load (file)) idx.mergeNewerFile (std::move (newer));
    known = stamp;
}

void LibraryService::saveIndex (const juce::String& label, LibraryIndex& idx)
{
    const auto file = paths::indexCacheFile (label);
    if (idx.save (file)) indexStamps[label] = FileStamp::of (file);
}

void LibraryService::saveDirtyIndexes()
{
    for (auto& [label, idx] : indexes)
    {
        if (! idx.isDirty()) continue;
        mergeIfChangedOnDisk (label, idx);
        if (idx.isDirty()) saveIndex (label, idx);
    }
}

void LibraryService::registerClient (std::shared_ptr<Client> c)
{
    const juce::ScopedLock sl (clientsLock);
    clients.push_back (std::move (c));
}

void LibraryService::unregisterClient (const std::shared_ptr<Client>& c)
{
    const juce::ScopedLock sl (clientsLock);
    clients.erase (std::remove (clients.begin(), clients.end(), c), clients.end());
}

void LibraryService::request (Client& c, const juce::String& id)
{
    {
        // Same lock as the service's "done" check, so 'loading' can never be cleared for a newer request.
        const juce::ScopedLock sl (c.lock);
        c.requestedId = id;
        c.progress = 0.0f;
        ++c.requestGeneration;
        c.loading = true;
    }
    notify();
}

bool LibraryService::wouldStream (const InstrumentEntry& entry, const LoadOptions& o)
{
    // Same decision as loadInstrument (per instrument; per sample it then also needs a long, unlooped sample).
    return o.streaming == StreamingMode::always
        || (o.streaming == StreamingMode::automatic && estimateDecodedBytes (entry) > o.streamAboveBytes);
}

void LibraryService::updateCacheBytes()
{
    size_t b = 0;
    for (auto& [id, e] : cache) b += e.instrument->memoryBytes();
    cacheBytes = b;
}

void LibraryService::saveIndexNow()
{
    const juce::ScopedLock sl (indexLock);
    saveDirtyIndexes();
}

void LibraryService::doScan()
{
    scanning = true;
    scanRequested = false;
    const auto settings = paths::libraryRoots();
    const bool forget = forgetRequested.exchange (false);
    juce::StringArray removed;
    {
        const juce::ScopedLock sl (stateLock);
        removed.swapWith (removedLabels);
    }
    auto inSettings = [&] (const juce::String& label)
    {
        for (auto& r : settings) if (r.label == label) return true;
        return false;
    };
    LibraryModel m;
    {
        // Only the index lock is held while scanning (seconds on a cold disk): the UI never takes it.
        const juce::ScopedLock sl (indexLock);
        for (auto& label : removed)
            if (! inSettings (label))   // not re-imported in the meantime
            {
                indexes.erase (label);
                indexStamps.erase (label);
                paths::indexCacheFile (label).deleteFile();
            }
        for (auto it = indexes.begin(); it != indexes.end();)   // removed by another instance
        {
            if (inSettings (it->first)) { ++it; continue; }
            indexStamps.erase (it->first);
            it = indexes.erase (it);
        }

        std::vector<LibraryScanner::Root> roots;
        for (auto& r : settings)
        {
            auto& idx = indexFor (r.label);
            const bool available = r.folder != juce::File() && r.folder.isDirectory();
            // An unavailable library keeps its index untouched (the disk may come back).
            if (forget && available) idx.forgetMissing();
            LibraryScanner::Root root { r.folder, r.label, names, &idx };
            if (available) root.names.loadOverrides (r.folder);
            roots.push_back (std::move (root));
        }
        m = LibraryScanner::scan (roots, [this] { return threadShouldExit(); });
        if (! threadShouldExit())
            for (size_t i = 0; i < m.roots.size(); ++i)
                if (m.roots[i].available)
                {
                    // Merged with the file just before the scan (indexFor above): not re-read now, or a write by
                    // another process during the scan would undo this scan's own 'Forget missing'.
                    auto& idx = indexes[m.roots[i].label];
                    idx.setFrom (m, (int) i);
                    saveIndex (m.roots[i].label, idx);
                }
    }
    {
        const juce::ScopedLock sl (cacheLock);
        cache.clear();   // a rescan may have changed samples: reload on next request
        updateCacheBytes();
    }
    {
        const juce::ScopedLock sl (modelLock);
        current = std::make_shared<LibraryModel> (std::move (m));
    }
    scanning = false;
    scannedOnce = true;
    ++scansDone;
    // Every client re-resolves its instrument against the new model.
    {
        const juce::ScopedLock sl (clientsLock);
        for (auto& c : clients) c->servedGeneration = -1;
    }
    triggerAsyncUpdate();
}

void LibraryService::drainRetired()
{
    std::vector<std::shared_ptr<Client>> snapshot;
    {
        const juce::ScopedLock sl (clientsLock);
        snapshot = clients;
    }
    for (auto& c : snapshot) c->releaseRetired();
}

void LibraryService::trimCache()
{
    const juce::ScopedLock sl (cacheLock);
    for (;;)
    {
        updateCacheBytes();
        if (cacheBytes.load() <= cacheBudget.load()) return;
        // Evict the least recently used instrument that no instance is using (refcount 1 = only the cache).
        auto victim = cache.end();
        for (auto it = cache.begin(); it != cache.end(); ++it)
            if (it->second.instrument->getReferenceCount() == 1 && (victim == cache.end() || it->second.lastUsed < victim->second.lastUsed))
                victim = it;
        if (victim == cache.end()) return;
        cache.erase (victim);
    }
}

void LibraryService::serveClients()
{
    std::vector<std::shared_ptr<Client>> snapshot;
    {
        const juce::ScopedLock sl (clientsLock);
        snapshot = clients;
    }
    auto modelNow = model();
    for (auto& c : snapshot)
    {
        if (threadShouldExit()) return;
        const int gen = c->requestGeneration.load();
        if (gen == c->servedGeneration) continue;
        juce::String id;
        bool reverseResident = false;
        {
            const juce::ScopedLock sl (c->lock);
            id = c->requestedId;
            reverseResident = c->reverseResident.load();
        }
        if (id.isEmpty())
        {
            c->servedGeneration = gen;
            const juce::ScopedLock sl (c->lock);
            if (c->requestGeneration.load() == gen) c->loading = false;
            continue;
        }
        if (! scannedOnce.load()) continue;   // wait for the first scan

        Instrument::Ptr inst;
        juce::String error;
        LoadOptions opt;
        { const juce::ScopedLock sl (cacheLock); opt = options; }
        const auto* entry = modelNow->find (id);
        // Sample Reverse: an instrument that streams gets its own reverse-resident version, cached separately; one
        // that would not stream is entirely in RAM already (no duplicate).
        const bool reverseVersion = reverseResident && entry != nullptr && wouldStream (*entry, opt);
        if (reverseVersion) opt.reverseResidentSeconds = kReverseResidentSeconds;
        const auto cacheKey = reverseVersion ? id + "#reverse" : id;
        {
            const juce::ScopedLock sl (cacheLock);
            auto it = cache.find (cacheKey);
            if (it != cache.end()) { inst = it->second.instrument; it->second.lastUsed = juce::Time::getMillisecondCounter(); }
            else c->loading = true;   // a re-serve after a rescan also shows (and waits for) the load
        }
        if (inst == nullptr)
        {
            if (entry == nullptr) error = "Instrument not found in the library: " + id;
            else
            {
                // Paths are relative to the instrument's own library folder (main or imported).
                auto result = loadInstrument (*entry, entry->libraryRoot, opt,
                                              [this, c, gen] { return threadShouldExit() || c->requestGeneration.load() != gen; },
                                              &c->progress);
                if (result.error == "cancelled") continue;   // a newer request arrived: serve it on the next pass
                error = result.error;
                inst = result.instrument;
                {
                    const juce::ScopedLock sl (indexLock);
                    auto& idx = indexFor (juce::isPositiveAndBelow (entry->rootIndex, (int) modelNow->roots.size())
                                              ? modelNow->roots[(size_t) entry->rootIndex].label : juce::String());
                    for (auto& [path, a] : result.analyses) idx.updateAnalysis (path, a);
                }
                const juce::ScopedLock sl (cacheLock);
                if (inst != nullptr) { cache[cacheKey] = { inst, juce::Time::getMillisecondCounter() }; updateCacheBytes(); }
            }
        }
        c->servedGeneration = gen;
        {
            const juce::ScopedLock sl (c->lock);
            if (c->requestGeneration.load() == gen)
            {
                if (c->deliver) c->deliver (inst, id, error);
                c->loading = false;
                c->progress = 1.0f;
            }
        }
        inst = nullptr;
        trimCache();
    }
}

void LibraryService::run()
{
    while (! threadShouldExit())
    {
        if (scanRequested.load()) doScan();
        serveClients();
        drainRetired();
        if (juce::Time::getMillisecondCounter() - lastIndexSave > 5000)
        {
            const juce::ScopedLock sl (indexLock);
            saveDirtyIndexes();
            lastIndexSave = juce::Time::getMillisecondCounter();
        }
        wait (100);
    }
}
}
