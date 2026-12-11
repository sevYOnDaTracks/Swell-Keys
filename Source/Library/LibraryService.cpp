#include "LibraryService.h"
#include "../Utilities/AppPaths.h"

namespace swellkeys
{
LibraryService::LibraryService() : juce::Thread ("Swell Keys library")
{
    names.loadBuiltIn();
    index.load (paths::indexCacheFile());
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
    if (index.isDirty()) index.save (paths::indexCacheFile());
}

std::shared_ptr<const LibraryModel> LibraryService::model() const
{
    const juce::ScopedLock sl (modelLock);
    return current;
}

juce::File LibraryService::root() const { return paths::libraryRoot(); }

void LibraryService::rescan() { scanRequested = true; notify(); }

void LibraryService::relocate (const juce::File& newRoot)
{
    paths::setLibraryRoot (newRoot);
    rescan();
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
        index.setManualRoot (path, note);
    }
    rescan();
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

void LibraryService::updateCacheBytes()
{
    size_t b = 0;
    for (auto& [id, e] : cache) b += e.instrument->memoryBytes();
    cacheBytes = b;
}

void LibraryService::saveIndexNow()
{
    const juce::ScopedLock sl (indexLock);
    index.save (paths::indexCacheFile());
}

void LibraryService::doScan()
{
    scanning = true;
    scanRequested = false;
    const auto rootDir = paths::libraryRoot();
    DisplayNames n = names;
    n.loadOverrides (rootDir);
    LibraryModel m;
    {
        // Only the index lock is held while scanning (seconds on a cold disk): the UI never takes it.
        const juce::ScopedLock sl (indexLock);
        m = LibraryScanner::scan (rootDir, n, &index, [this] { return threadShouldExit(); });
        if (! threadShouldExit() && rootDir.isDirectory())
        {
            index.setFrom (m);
            index.save (paths::indexCacheFile());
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
        {
            const juce::ScopedLock sl (c->lock);
            id = c->requestedId;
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
        {
            const juce::ScopedLock sl (cacheLock);
            auto it = cache.find (id);
            if (it != cache.end()) { inst = it->second.instrument; it->second.lastUsed = juce::Time::getMillisecondCounter(); }
            else c->loading = true;   // a re-serve after a rescan also shows (and waits for) the load
        }
        if (inst == nullptr)
        {
            const auto* entry = modelNow->find (id);
            if (entry == nullptr) error = "Instrument not found in the library: " + id;
            else
            {
                LoadOptions opt;
                { const juce::ScopedLock sl (cacheLock); opt = options; }
                auto result = loadInstrument (*entry, modelNow->root, opt,
                                              [this, c, gen] { return threadShouldExit() || c->requestGeneration.load() != gen; },
                                              &c->progress);
                if (result.error == "cancelled") continue;   // a newer request arrived: serve it on the next pass
                error = result.error;
                inst = result.instrument;
                {
                    const juce::ScopedLock sl (indexLock);
                    for (auto& [path, a] : result.analyses) index.updateAnalysis (path, a);
                }
                const juce::ScopedLock sl (cacheLock);
                if (inst != nullptr) { cache[id] = { inst, juce::Time::getMillisecondCounter() }; updateCacheBytes(); }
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
            if (index.isDirty()) index.save (paths::indexCacheFile());
            lastIndexSave = juce::Time::getMillisecondCounter();
        }
        wait (100);
    }
}
}
