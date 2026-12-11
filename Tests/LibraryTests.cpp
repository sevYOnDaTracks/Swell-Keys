// Library work package: several library folders, per-folder indexes, missing samples, settings, rescans.
// Every library used here is built in a temporary folder and deleted; the real library is only read.
#include <juce_audio_formats/juce_audio_formats.h>
#include "TestCommon.h"
#include "Library/LibraryService.h"
#include "Utilities/AppPaths.h"

using namespace swellkeys;

namespace
{
juce::String u8 (const char* s) { return juce::String (juce::CharPointer_UTF8 (s)); }

bool waitUntil (const std::function<bool()>& cond, int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (! cond())
    {
        if (juce::Time::getMillisecondCounter() > end) return false;
        pumpMessages (5);
    }
    return true;
}

// Short 48 kHz 16-bit stereo sine, like the FL Studio renders of the real library (no smpl chunk: the root
// note comes from the file name).
bool writeWav (const juce::File& f, int midiNote, double seconds = 0.15)
{
    f.getParentDirectory().createDirectory();
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
    if (out == nullptr) return false;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (16));
    if (writer == nullptr) return false;
    const int n = (int) (seconds * 48000.0);
    juce::AudioBuffer<float> b (2, n);
    const double hz = 440.0 * std::pow (2.0, (midiNote - 69) / 12.0);
    for (int i = 0; i < n; ++i)
    {
        const auto v = 0.4f * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / 48000.0);
        b.setSample (0, i, v); b.setSample (1, i, v);
    }
    return writer->writeFromAudioSampleBuffer (b, 0, n);
}

void writeMetadata (const juce::File& root, const juce::String& json) { root.getChildFile ("swellkeys_metadata.json").replaceWithText (json); }

struct Snapshot   // a support file restored at the end (other test files run after this one)
{
    juce::File file;
    bool existed = false;
    juce::MemoryBlock data;
    explicit Snapshot (const juce::File& f) : file (f), existed (f.existsAsFile()) { if (existed) f.loadFileAsData (data); }
    void restore() const { if (existed) file.replaceWithData (data.getData(), data.getSize()); else file.deleteFile(); }
};

// A plug-in instance as the service sees it: requests an instrument, receives it.
struct TestClient
{
    LibraryService& svc;
    std::shared_ptr<LibraryService::Client> c = std::make_shared<LibraryService::Client>();
    juce::CriticalSection lock;
    Instrument::Ptr inst;
    juce::String id, error;
    std::atomic<int> deliveries { 0 };

    explicit TestClient (LibraryService& s) : svc (s)
    {
        c->deliver = [this] (Instrument::Ptr i, const juce::String& d, const juce::String& e)
        {
            const juce::ScopedLock sl (lock);
            inst = i; id = d; error = e; ++deliveries;
        };
        svc.registerClient (c);
    }
    ~TestClient()
    {
        { const juce::ScopedLock sl (c->lock); c->deliver = nullptr; }
        svc.unregisterClient (c);
        const juce::ScopedLock sl (lock);
        inst = nullptr;
    }
    // Requests 'instrumentId' and waits for its delivery. Returns the instrument (null on error, see 'error').
    Instrument::Ptr load (const juce::String& instrumentId)
    {
        const int before = deliveries.load();
        svc.request (*c, instrumentId);
        const bool ok = waitUntil ([&] { return deliveries.load() > before && ! c->loading.load(); }, 30000);
        const juce::ScopedLock sl (lock);
        if (! ok) { error = "timeout"; return nullptr; }
        return id == instrumentId ? inst : nullptr;
    }
    void release()   // the instance no longer uses its instrument
    {
        svc.request (*c, {});
        waitUntil ([&] { return ! c->loading.load(); }, 5000);
        const juce::ScopedLock sl (lock);
        inst = nullptr;
    }
};

// Waits for the scan started after 'before' completed scans.
bool waitScan (LibraryService& s, int before)
{
    return waitUntil ([&] { return s.scanCount() > before && ! s.isScanning(); }, 60000);
}

bool rescanAndWait (LibraryService& s)
{
    const int before = s.scanCount();
    s.rescan();
    return waitScan (s, before);
}

juce::StringArray idsOf (const LibraryModel& m)
{
    juce::StringArray ids;
    for (auto& i : m.instruments) ids.add (i.id);
    ids.sort (false);
    return ids;
}

const CategoryEntry* categoryOf (const LibraryModel& m, const juce::String& folder)
{
    for (auto& c : m.categories) if (c.folder == folder) return &c;
    return nullptr;
}

juce::String fileState (const juce::File& f) { return f.existsAsFile() ? f.loadFileAsString() + "@" + juce::String (f.getLastModificationTime().toMilliseconds()) : juce::String ("absent"); }

//==============================================================================
// Synthetic libraries
void buildMainLibrary (const juce::File& main)
{
    auto bell = main.getChildFile ("Keys").getChildFile ("Bell");
    writeWav (bell.getChildFile ("Bell C5.wav"), 60);
    writeWav (bell.getChildFile ("Bell F#5.wav"), 66);
    writeWav (bell.getChildFile ("Bell C6.wav"), 72);
    bell.getChildFile ("._Bell C5.wav").replaceWithText ("AppleDouble resource fork, not audio");
    bell.getChildFile ("notes.txt").replaceWithText ("not audio");
    auto wurli = main.getChildFile ("Keys").getChildFile ("Vintage").getChildFile ("Wurli");   // instrument in a sub-folder
    writeWav (wurli.getChildFile ("Wurli C5.wav"), 60);
    writeWav (wurli.getChildFile ("Wurli G5.wav"), 67);
    auto pad = main.getChildFile ("Pads").getChildFile ("Warm Pad");
    writeWav (pad.getChildFile ("Pad C4.wav"), 48);
    writeWav (pad.getChildFile ("Pad C5.wav"), 60);
    pad.getChildFile ("loop.mp3").replaceWithText ("not a real mp3");
    pad.getChildFile ("Soft.skpreset").replaceWithText (R"({ "format": "swellkeys.preset", "formatVersion": 1, "name": "Soft" })");
    pad.getChildFile ("._Soft.skpreset").replaceWithText ("AppleDouble");
    main.getChildFile ("Pads").getChildFile ("Broken").createDirectory();
    main.getChildFile ("Pads").getChildFile ("Broken").getChildFile ("Broken C5.wav").replaceWithText ("RIFF garbage, not a wave file");
    main.getChildFile ("Welcome.skpreset").replaceWithText (R"({ "format": "swellkeys.preset", "formatVersion": 1, "name": "Welcome" })");
    main.getChildFile ("readme.txt").replaceWithText ("library readme");
    writeMetadata (main, R"({ "categories": { "Keys": "Claviers" }, "instruments": { "Keys/Bell": "Main Bell" } })");
}

void buildExtraLibrary (const juce::File& extra)
{
    auto bell = extra.getChildFile ("Keys").getChildFile ("Bell");
    writeWav (bell.getChildFile ("Bell C5.wav"), 60);
    writeWav (bell.getChildFile ("Bell C6.wav"), 72);
    auto choir = extra.getChildFile ("Voix").getChildFile (u8 ("Ch\xc5\x93ur \xc3\x89th\xc3\xa9r\xc3\xa9"));   // "Chœur Éthéré"
    writeWav (choir.getChildFile (u8 ("Ch\xc5\x93ur C5.wav")), 60);
    choir.getChildFile ("Hit.skpreset").replaceWithText (R"({ "format": "swellkeys.preset", "formatVersion": 1, "name": "Hit" })");
    // Keys relative to this library: they apply under whatever label it gets at import.
    writeMetadata (extra, R"({ "categories": { "Keys": "Touches" }, "instruments": { "Keys/Bell": "Extra Bell" } })");
}

//==============================================================================
void testPathsAndIndex (const juce::File& base)
{
    section ("Library settings: roots, labels, rejections (Settings.json)");
    check (LibraryScanner::labelOfId ("+My Bank/Keys/Wurli") == "My Bank" && LibraryScanner::relativeOfId ("+My Bank/Keys/Wurli") == "Keys/Wurli"
           && LibraryScanner::labelOfId ("Keys/Rhodes").isEmpty() && LibraryScanner::relativeOfId ("Keys/Rhodes") == "Keys/Rhodes",
           "instrument ids split into library label and relative path");

    auto main = base.getChildFile ("PathsMain");
    auto bankA = base.getChildFile ("A").getChildFile ("Bank");
    auto bankB = base.getChildFile ("B").getChildFile ("Bank");
    auto bankC = base.getChildFile ("C").getChildFile ("bank");
    for (auto f : { main, bankA, bankB, bankC }) f.createDirectory();
    paths::setLibraryRootOverride (main);

    auto roots = paths::libraryRoots();
    check (roots.size() == 1 && roots[0].label.isEmpty() && roots[0].folder == main, "main library listed first, label \"\"");
    juce::String error;
    const auto la = paths::addExtraLibraryRoot (bankA, error);
    const auto lb = paths::addExtraLibraryRoot (bankB, error);
    const auto lc = paths::addExtraLibraryRoot (bankC, error);
    check (la == "Bank" && lb == "Bank 2" && lc == "bank 3", "labels: folder name made unique (case insensitive)", la + ", " + lb + ", " + lc);
    roots = paths::libraryRoots();
    check (roots.size() == 4 && roots[1].label == la && roots[1].folder == bankA && roots[3].label == lc, "imported libraries listed in import order");

    auto rejected = [&] (const juce::File& f, const juce::String& what)
    {
        juce::String err;
        const auto l = paths::addExtraLibraryRoot (f, err);
        check (l.isEmpty() && err.isNotEmpty() && (err.contains ("folder") || err.contains ("library")),
               "rejected: " + what, err);
        return err;
    };
    const auto sameErr = rejected (bankA, "same folder as an imported library");
    check (sameErr == "This folder is already in the library.", "clear English message for a duplicate", sameErr);
    rejected (main, "the main library itself");
    rejected (main.getChildFile ("Keys").getChildFile ("Sub"), "a folder that does not exist");
    main.getChildFile ("Inside").createDirectory();
    rejected (main.getChildFile ("Inside"), "a folder inside the main library");
    bankA.getChildFile ("Deep").createDirectory();
    rejected (bankA.getChildFile ("Deep"), "a folder inside an imported library");
    rejected (base.getChildFile ("A"), "a folder containing an imported library");
    rejected (base, "a folder containing every library");
    base.getChildFile ("file.txt").replaceWithText ("x");
    rejected (base.getChildFile ("file.txt"), "a file, not a folder");
    auto link = base.getChildFile ("LinkToBank");
    if (bankA.createSymbolicLink (link, true))
        rejected (link, "a symbolic link to an imported library (same folder once resolved)");
    check (paths::libraryRoots().size() == 4, "rejections leave the settings unchanged");

    // Relocate: same checks, label kept.
    auto moved = base.getChildFile ("Moved Bank");
    moved.createDirectory();
    check (! paths::relocateLibraryRoot (lb, bankA, error), "relocate onto another library is refused", error);
    check (! paths::relocateLibraryRoot (lb, main.getChildFile ("Inside"), error), "relocate inside the main library is refused", error);
    check (! paths::relocateLibraryRoot ("Nope", moved, error), "relocate of an unknown label is refused", error);
    check (paths::relocateLibraryRoot (lb, bankB, error), "relocate onto its own folder is accepted (no change)", error);
    check (paths::relocateLibraryRoot (lb, moved, error), "relocate an imported library", error);
    roots = paths::libraryRoots();
    check (roots.size() == 4 && roots[2].label == lb && roots[2].folder == moved, "relocated library keeps its label and position");

    // Removal.
    check (! paths::removeExtraLibraryRoot ("Unknown") && ! paths::removeExtraLibraryRoot ({}), "remove: unknown label and main library refused");
    check (paths::removeExtraLibraryRoot (la) && paths::removeExtraLibraryRoot (lb) && paths::removeExtraLibraryRoot (lc)
           && paths::libraryRoots().size() == 1, "remove every imported library");
    check (bankA.isDirectory() && moved.isDirectory(), "removing a library touches none of its files");

    // Concurrency: the check and the write are one step for every thread.
    {
        std::vector<juce::File> folders;
        for (int i = 0; i < 8; ++i) { folders.push_back (base.getChildFile ("Conc").getChildFile ("Lib" + juce::String (i))); folders.back().createDirectory(); }
        juce::StringArray labels[8];
        std::atomic<int> sameOk { 0 };
        juce::OwnedArray<juce::Thread> threads;
        struct T : juce::Thread
        {
            std::function<void()> f;
            explicit T (std::function<void()> fn) : juce::Thread ("lib test"), f (std::move (fn)) {}
            void run() override { f(); }
        };
        for (int i = 0; i < 8; ++i)
            threads.add (new T ([&, i]
            {
                juce::String e;
                labels[i].add (paths::addExtraLibraryRoot (folders[(size_t) i], e));
                if (paths::addExtraLibraryRoot (bankB, e).isNotEmpty()) ++sameOk;   // all threads race for the same folder
            }));
        for (auto* t : threads) t->startThread();
        for (auto* t : threads) t->waitForThreadToExit (10000);
        juce::StringArray unique;
        for (auto& l : labels) if (l[0].isNotEmpty()) unique.addIfNotAlreadyThere (l[0]);
        roots = paths::libraryRoots();
        check (unique.size() == 8 && sameOk.load() == 1 && roots.size() == 10,
               "8 threads importing at once: no lost write, the same folder imported only once",
               juce::String (unique.size()) + " labels, " + juce::String (sameOk.load()) + " imports of the shared folder, " + juce::String ((int) roots.size()) + " roots");
        for (size_t i = 1; i < roots.size(); ++i) paths::removeExtraLibraryRoot (roots[i].label);
        check (paths::libraryRoots().size() == 1, "concurrent imports removed");
    }

    // Hand-edited / corrupted Settings.json.
    {
        auto s = paths::loadSettings();
        juce::Array<juce::var> bad;
        bad.add ("not an object");
        auto entry = [] (const juce::String& path, const juce::String& label)
        { auto* o = new juce::DynamicObject(); o->setProperty ("path", path); o->setProperty ("label", label); return juce::var (o); };
        bad.add (entry (bankA.getFullPathName(), ""));               // no label
        bad.add (entry (bankA.getFullPathName(), "a/b"));            // label with the id separator
        bad.add (entry ("relative/path", "Rel"));                    // not absolute
        bad.add (entry (bankA.getFullPathName(), "Good"));
        bad.add (entry (bankB.getFullPathName(), "good"));           // duplicate label (case insensitive)
        s.getDynamicObject()->setProperty ("extraLibraryRoots", bad);
        paths::saveSettings (s);
        roots = paths::libraryRoots();
        check (roots.size() == 2 && roots[1].label == "Good", "malformed library entries are ignored", juce::String ((int) roots.size()) + " roots");
        paths::removeExtraLibraryRoot ("Good");
        paths::settingsFile().replaceWithText ("{ this is not json");
        roots = paths::libraryRoots();
        check (roots.size() == 1, "corrupted Settings.json: main library only, no crash");
        check (paths::addExtraLibraryRoot (bankA, error).isNotEmpty() && juce::JSON::parse (paths::settingsFile()).isObject(),
               "corrupted Settings.json is rewritten as valid JSON by the next change");
        paths::removeExtraLibraryRoot ("Bank");
    }

    section ("Library index: stable file names, missing flags");
    check (paths::indexCacheFile ({}) == paths::indexCacheFile() && paths::indexCacheFile ("My Bank") == paths::indexCacheFile ("My Bank")
           && paths::indexCacheFile ("My Bank") != paths::indexCacheFile ("my bank")
           && paths::indexCacheFile (u8 ("Banque \xc3\x89t\xc3\xa9")).getFileName().startsWith ("LibraryIndex-")
           && paths::indexCacheFile ("X").getParentDirectory() == paths::supportFolder(),
           "index file per library: LibraryIndex.json, LibraryIndex-<hash>.json", paths::indexCacheFile ("My Bank").getFileName());
    {
        auto lib = base.getChildFile ("IndexLib");
        writeWav (lib.getChildFile ("Keys/Organ/Organ C5.wav"), 60);
        writeWav (lib.getChildFile ("Keys/Organ/Organ C6.wav"), 72);
        DisplayNames names; names.loadBuiltIn();
        LibraryIndex idx;
        auto m = LibraryScanner::scan (lib, names, &idx);
        idx.setFrom (m);
        lib.getChildFile ("Keys/Organ/Organ C6.wav").deleteFile();
        m = LibraryScanner::scan (lib, names, &idx);
        idx.setFrom (m);
        check (idx.isMissing ("Keys/Organ/Organ C6.wav") && idx.missingCount() == 1 && idx.findSample ("Keys/Organ/Organ C6.wav") != nullptr,
               "a vanished sample stays in the index, flagged missing");
        auto file = base.getChildFile ("index.json");
        LibraryIndex back;
        check (idx.save (file) && back.load (file) && back.isMissing ("Keys/Organ/Organ C6.wav") && ! back.isMissing ("Keys/Organ/Organ C5.wav")
               && back.root() == lib, "missing flag survives save / load");
        check (back.forgetMissing() == 1 && back.missingCount() == 0 && back.findSample ("Keys/Organ/Organ C6.wav") == nullptr
               && back.findSample ("Keys/Organ/Organ C5.wav") != nullptr, "forgetMissing drops only the missing samples");
        LibraryIndex other;
        auto relocatedModel = LibraryScanner::scan (lib, names, &idx);
        relocatedModel.roots[0].folder = base.getChildFile ("ElsewhereLib");
        other = idx;
        other.setFrom (relocatedModel, 0);
        check (other.missingCount() == 0 && other.root() == base.getChildFile ("ElsewhereLib"), "index of another folder (relocation): no missing flags carried over");
        for (auto text : { juce::String ("{ broken"), juce::String (), juce::String (R"({ "formatVersion": 1, "samples": [ 3, { "path": "" }, { "path": "a.wav", "missing": "yes", "info": 7 } ] })") })
        {
            file.replaceWithText (text);
            LibraryIndex bad;
            const bool loaded = bad.load (file);
            check (! loaded || bad.missingCount() <= 1, "corrupt index file handled without crash", loaded ? "loaded with " + juce::String (bad.knownPaths().size()) + " samples" : "refused");
        }
    }
}

//==============================================================================
void testService (const juce::File& base)
{
    auto main = base.getChildFile ("Main Library");
    auto extra = base.getChildFile (u8 ("Banque \xc3\x89t\xc3\xa9"));   // "Banque Été"
    buildMainLibrary (main);
    buildExtraLibrary (extra);
    paths::setLibraryRootOverride ({});
    paths::setLibraryRoot (main);   // so the service never starts on a default location of this machine

    section ("LibraryService: main + imported library");
    auto svc = std::make_unique<LibraryService>();
    check (svc->relocateLibrary ({}, main) && svc->root() == main, "main library chosen through relocateLibrary (\"\")");
    check (waitUntil ([&] { return svc->hasScanned() && ! svc->isScanning(); }, 30000) && rescanAndWait (*svc), "first scan");
    int before = svc->scanCount();
    const auto label = svc->importLibrary (extra);
    check (label == extra.getFileName() && label.contains ("Banque"), "importLibrary returns the folder name as label (unicode kept)", label);
    check (waitScan (*svc, before), "import triggers a rescan");
    auto m = svc->model();
    const auto prefix = "+" + label + "/";
    check (m->roots.size() == 2 && m->roots[0].label.isEmpty() && m->roots[0].folder == main && m->roots[1].label == label
           && m->roots[1].available && m->roots[0].available && m->root == main, "model lists both libraries, main first");
    check (m->roots[0].instrumentCount == 3 && m->roots[0].sampleCount == 7 && m->roots[1].instrumentCount == 2 && m->roots[1].sampleCount == 3
           && m->totalSamples == 10 && (int) m->instruments.size() == 5 && m->roots[0].totalBytes + m->roots[1].totalBytes == m->totalBytes,
           "per-library counts and totals", juce::String (m->roots[0].instrumentCount) + "/" + juce::String (m->roots[0].sampleCount) + " + "
               + juce::String (m->roots[1].instrumentCount) + "/" + juce::String (m->roots[1].sampleCount));
    const auto* mainBell = m->find ("Keys/Bell");
    const auto* extraBell = m->find (prefix + "Keys/Bell");
    const auto choirId = prefix + u8 ("Voix/Ch\xc5\x93ur \xc3\x89th\xc3\xa9r\xc3\xa9");
    const auto* choir = m->find (choirId);
    check (mainBell != nullptr && mainBell->rootIndex == 0 && mainBell->libraryRoot == main && mainBell->samples.size() == 3,
           "main library ids unchanged (relative path), AppleDouble junk ignored");
    check (extraBell != nullptr && extraBell->rootIndex == 1 && extraBell->libraryRoot == extra && extraBell->samples.size() == 2
           && extraBell->samples[0].relativePath == "Keys/Bell/Bell C5.wav", "imported ids prefixed with +label/, sample paths relative to their library");
    check (choir != nullptr && choir->samples.size() == 1 && choir->categoryFolder == "Voix", "unicode instrument and file names", choirId);
    check (mainBell != nullptr && extraBell != nullptr && mainBell->displayName == "Main Bell" && extraBell->displayName == "Extra Bell",
           "each library's swellkeys_metadata.json applies to its own instruments");
    const auto* keys = categoryOf (*m, "Keys");
    check (keys != nullptr && keys->instruments.size() == 3 && keys->display == "Claviers" && m->categories.size() == 3,
           "categories with the same folder merge across libraries (display from the main library)",
           juce::String ((int) m->categories.size()) + " categories");
    const auto* wurli = m->find ("Keys/Vintage/Wurli");
    check (wurli != nullptr && wurli->subPath == "Vintage" && wurli->categoryFolder == "Keys", "instrument in a sub-folder");
    const auto* pad = m->find ("Pads/Warm Pad");
    check (pad != nullptr && pad->unsupportedFiles.contains ("loop.mp3") && pad->samples.size() == 2, "non-audio file listed as not playable, never read as a sample");
    check (m->find ("Pads/Broken") == nullptr && m->problems.joinIntoString ("\n").contains ("Pads/Broken/Broken C5.wav") && m->missingFiles.isEmpty(),
           "corrupt WAV reported as a problem, not as missing",
           (m->find ("Pads/Broken") != nullptr ? "listed as instrument; " : "") + m->problems.joinIntoString ("; ") + " | missing: " + m->missingFiles.joinIntoString ("; "));
    {
        juce::StringArray presets;
        bool junk = false;
        for (auto& p : m->presetFiles)
        {
            presets.add (juce::String (p.rootIndex) + ":" + p.relativePath);
            junk |= p.file.getFileName().startsWith (".");
            junk |= ! p.file.existsAsFile();
        }
        presets.sort (false);
        check (presets.joinIntoString ("|") == "0:Pads/Warm Pad/Soft.skpreset|0:Welcome.skpreset|1:" + choir->id.fromFirstOccurrenceOf ("/", false, false) + "/Hit.skpreset"
               && ! junk, "every .skpreset found in both libraries, AppleDouble copies skipped", presets.joinIntoString (", "));
    }
    check (paths::indexCacheFile().existsAsFile() && paths::indexCacheFile (label).existsAsFile(), "one index file per library after the scan");

    {
        TestClient client (*svc);
        auto inst = client.load (prefix + "Keys/Bell");
        check (inst != nullptr && inst->samples.size() == 2 && inst->missingFiles.isEmpty(), "imported instrument loads through LibraryService", client.error);
        inst = client.load (choirId);
        check (inst != nullptr && inst->samples.size() == 1, "unicode instrument loads", client.error);
        inst = client.load ("Keys/Bell");
        check (inst != nullptr && inst->samples.size() == 3, "main instrument loads", client.error);
        inst = nullptr;
        client.release();
    }

    section ("Label uniqueness, rejections through the service");
    auto twin = base.getChildFile ("Twin").getChildFile (extra.getFileName());
    twin.createDirectory();
    writeWav (twin.getChildFile ("Keys/Bell/Bell C5.wav"), 60);
    before = svc->scanCount();
    const auto twinLabel = svc->importLibrary (twin);
    check (twinLabel == label + " 2", "a second folder with the same name gets \"<name> 2\"", twinLabel);
    check (waitScan (*svc, before) && svc->model()->find ("+" + twinLabel + "/Keys/Bell") != nullptr, "both libraries with the same folder name coexist");
    for (auto& [f, what] : std::vector<std::pair<juce::File, juce::String>> { { extra, "same folder" }, { main.getChildFile ("Keys"), "nested in the main library" },
                                                                             { base, "containing the libraries" }, { base.getChildFile ("missing"), "missing folder" } })
    {
        const auto l = svc->importLibrary (f);
        check (l.isEmpty() && svc->lastError().isNotEmpty(), "importLibrary refuses: " + what, svc->lastError());
    }
    check (! svc->relocateLibrary (label, main.getChildFile ("Keys")) && svc->lastError().isNotEmpty(), "relocateLibrary refuses a nested folder", svc->lastError());
    check (! svc->removeLibrary ("Nope") && svc->lastError().isNotEmpty(), "removeLibrary refuses an unknown label", svc->lastError());
    const auto twinIndex = paths::indexCacheFile (twinLabel);
    check (twinIndex.existsAsFile(), "imported library has its index file");
    before = svc->scanCount();
    check (svc->removeLibrary (twinLabel) && waitScan (*svc, before), "removeLibrary");
    m = svc->model();
    bool twinGone = true;
    for (auto& i : m->instruments) twinGone &= ! i.id.startsWith ("+" + twinLabel + "/");
    check (twinGone && m->roots.size() == 2 && ! twinIndex.existsAsFile() && twin.getChildFile ("Keys/Bell/Bell C5.wav").existsAsFile(),
           "removed library: instruments and index gone, its files untouched");

    section ("Rescan picks up new samples, instruments and presets");
    writeWav (main.getChildFile ("Keys/Bell/Bell G5.wav"), 67);
    writeWav (main.getChildFile ("Pads/New Pad/New Pad C5.wav"), 60);
    main.getChildFile ("Pads/New Pad/Airy.skpreset").replaceWithText ("{}");
    writeWav (extra.getChildFile ("Mallets/Marimba/Marimba C5.wav"), 60);
    const auto presetsBefore = m->presetFiles.size();
    auto t0 = juce::Time::getMillisecondCounterHiRes();
    check (rescanAndWait (*svc), "rescan");
    auto t1 = juce::Time::getMillisecondCounterHiRes();
    m = svc->model();
    check (m->find ("Keys/Bell") != nullptr && m->find ("Keys/Bell")->samples.size() == 4 && m->find ("Pads/New Pad") != nullptr
           && m->find (prefix + "Mallets/Marimba") != nullptr && m->presetFiles.size() == presetsBefore + 1 && m->totalSamples == 13,
           "new sample, new instruments (both libraries) and new preset found without restart",
           "scan " + juce::String (t1 - t0, 1) + " ms (incl. service wake-up), " + juce::String (m->totalSamples) + " samples");

    section ("Missing samples");
    main.getChildFile ("Keys/Bell/Bell F#5.wav").deleteFile();
    check (rescanAndWait (*svc), "rescan after deleting a sample");
    m = svc->model();
    mainBell = m->find ("Keys/Bell");
    check (mainBell != nullptr && mainBell->samples.size() == 3 && mainBell->missingFiles.size() == 1 && mainBell->missingFiles[0] == "Keys/Bell/Bell F#5.wav"
           && m->missingFiles.size() == 1 && m->missingFiles[0] == "Keys/Bell: Keys/Bell/Bell F#5.wav",
           "deleted sample reported on the instrument and on the library", m->missingFiles.joinIntoString ("; "));
    {
        TestClient client (*svc);
        auto inst = client.load ("Keys/Bell");
        check (inst != nullptr && inst->samples.size() == 3, "instrument with a missing sample still loads its other samples", client.error);
        inst = nullptr;
        client.release();
    }
    check (rescanAndWait (*svc) && svc->model()->missingFiles.size() == 1, "still reported after another rescan (not forgotten by a scan)");
    svc.reset();
    svc = std::make_unique<LibraryService>();
    check (waitUntil ([&] { return svc->hasScanned() && ! svc->isScanning(); }, 30000) && svc->model()->missingFiles.size() == 1
           && svc->model()->roots.size() == 2, "still reported after a restart (flag kept in the index), libraries restored from the settings");
    writeWav (main.getChildFile ("Keys/Bell/Bell F#5.wav"), 66);
    check (rescanAndWait (*svc) && svc->model()->missingFiles.isEmpty() && svc->model()->find ("Keys/Bell")->missingFiles.isEmpty()
           && svc->model()->find ("Keys/Bell")->samples.size() == 4, "file back: no longer reported");
    main.getChildFile ("Keys/Bell/Bell F#5.wav").deleteFile();
    main.getChildFile ("Keys/Vintage/Wurli").deleteRecursively();
    extra.getChildFile ("Mallets/Marimba/Marimba C5.wav").deleteFile();
    check (rescanAndWait (*svc), "rescan after deleting a sample, a whole instrument folder and an imported sample");
    m = svc->model();
    check (m->missingFiles.size() == 4 && m->missingFiles.contains ("Keys/Vintage/Wurli: Keys/Vintage/Wurli/Wurli C5.wav")
           && m->missingFiles.contains (prefix + "Mallets/Marimba: Mallets/Marimba/Marimba C5.wav") && m->find ("Keys/Vintage/Wurli") == nullptr,
           "vanished instrument folders are reported at the library level, imported libraries too", m->missingFiles.joinIntoString ("; "));
    before = svc->scanCount();
    svc->forgetMissing();
    check (waitScan (*svc, before) && svc->model()->missingFiles.isEmpty() && svc->model()->find ("Keys/Bell")->missingFiles.isEmpty(),
           "forgetMissing clears the reports");
    check (rescanAndWait (*svc) && svc->model()->missingFiles.isEmpty(), "and they do not come back on the next rescan");

    section ("Index shared by two processes (two hosts, or a host and the standalone app)");
    {
        writeWav (main.getChildFile ("Keys/Bell/Bell F#5.wav"), 66);
        check (rescanAndWait (*svc) && svc->model()->missingFiles.isEmpty(), "sample back, nothing missing");
        main.getChildFile ("Keys/Bell/Bell F#5.wav").deleteFile();
        check (rescanAndWait (*svc) && svc->model()->missingFiles.size() == 1, "a deleted sample is reported");
        auto other = std::make_unique<LibraryService>();   // its own copy of the indexes, read from the same files
        check (waitUntil ([&] { return other->hasScanned() && ! other->isScanning(); }, 30000) && other->model()->missingFiles.size() == 1,
               "the other process reports it too");
        before = svc->scanCount();
        svc->forgetMissing();
        check (waitScan (*svc, before) && svc->model()->missingFiles.isEmpty(), "'Forget missing' in the first process");
        check (rescanAndWait (*other) && other->model()->missingFiles.isEmpty(),
               "a rescan in the other process keeps it forgotten (index re-read before use)", other->model()->missingFiles.joinIntoString ("; "));
        LibraryIndex onDisk;
        check (onDisk.load (paths::indexCacheFile()) && onDisk.missingCount() == 0 && onDisk.findSample ("Keys/Bell/Bell F#5.wav") == nullptr,
               "the index file keeps it forgotten (not overwritten by the other process's stale copy)");
        // A manual root set in one process survives a save by the other one.
        before = svc->scanCount();
        svc->setManualRoot ("Keys/Bell/Bell C5.wav", 62);
        check (waitScan (*svc, before), "manual root set in the first process");
        check (rescanAndWait (*other) && other->model()->find ("Keys/Bell")->samples[0].rootNote == 62,
               "the other process sees it at its next scan");
        other->saveIndexNow();
        other.reset();
        LibraryIndex afterOther;
        check (afterOther.load (paths::indexCacheFile()) && afterOther.manualRootFor ("Keys/Bell/Bell C5.wav") == 62,
               "and does not drop it when it saves");
        before = svc->scanCount();
        svc->setManualRoot ("Keys/Bell/Bell C5.wav", -1);
        check (waitScan (*svc, before) && svc->model()->find ("Keys/Bell")->samples[0].rootNote == 60, "manual root removed again");
    }
    writeWav (main.getChildFile ("Keys/Bell/Bell F#5.wav"), 66);
    check (rescanAndWait (*svc), "rescan");

    section ("Unavailable library (disk unplugged, folder moved)");
    m = svc->model();
    const auto allIds = idsOf (*m);
    svc->saveIndexNow();   // pending analysis results written now, so any later write would be the scan's
    const auto extraIndex = paths::indexCacheFile (label);
    const auto extraIndexState = fileState (extraIndex);
    auto away = base.getChildFile ("Unplugged");
    check (extra.moveFileTo (away), "imported library folder moved away");
    check (rescanAndWait (*svc), "rescan");
    m = svc->model();
    int extraInstruments = 0, problemLines = 0;
    for (auto& i : m->instruments) extraInstruments += i.rootIndex == 1;
    for (auto& p : m->problems) problemLines += p.contains (label);
    check (m->roots.size() == 2 && ! m->roots[1].available && m->roots[1].label == label && m->roots[0].available && extraInstruments == 0
           && m->missingFiles.isEmpty() && problemLines == 1,
           "unavailable library: listed, its instruments absent, one problem line, no missing-sample flood", juce::String (m->missingFiles.size()) + " missing");
    juce::Thread::sleep (50);
    check (rescanAndWait (*svc) && fileState (extraIndex) == extraIndexState, "its index file is not rewritten while it is unavailable");
    {
        TestClient client (*svc);
        auto inst = client.load (prefix + "Keys/Bell");
        check (inst == nullptr && client.error.isNotEmpty(), "an instrument of an unavailable library reports an error", client.error);
        client.release();
    }
    check (away.moveFileTo (extra) && rescanAndWait (*svc), "folder back, rescan");
    m = svc->model();
    check (m->roots[1].available && idsOf (*m) == allIds && m->missingFiles.isEmpty(), "everything back, nothing reported missing");

    section ("Relocate the main library and an imported one");
    {
        auto movedMain = base.getChildFile (u8 ("Main Library d\xc3\xa9plac\xc3\xa9" "e"));
        auto movedExtra = base.getChildFile ("Elsewhere").getChildFile ("Bank Moved");
        movedExtra.getParentDirectory().createDirectory();
        svc->saveIndexNow();
        const auto mainIndexState = fileState (paths::indexCacheFile());
        check (main.moveFileTo (movedMain) && rescanAndWait (*svc), "main library moved away, rescan");
        m = svc->model();
        int mainInstruments = 0;
        for (auto& i : m->instruments) mainInstruments += i.rootIndex == 0;
        check (! m->roots[0].available && mainInstruments == 0 && m->missingFiles.isEmpty() && fileState (paths::indexCacheFile()) == mainIndexState,
               "main library unavailable: no missing flood, index untouched");
        before = svc->scanCount();
        svc->relocate (movedMain);
        check (waitScan (*svc, before) && svc->root() == movedMain && svc->model()->roots[0].available, "relocate (main) and rescan");
        check (extra.moveFileTo (movedExtra), "imported library moved");
        before = svc->scanCount();
        check (svc->relocateLibrary (label, movedExtra) && waitScan (*svc, before), "relocateLibrary (imported)", svc->lastError());
        m = svc->model();
        check (idsOf (*m) == allIds && m->missingFiles.isEmpty() && m->roots[0].folder == movedMain && m->roots[1].folder == movedExtra
               && m->roots[1].label == label, "relocated: same ids, same label, nothing missing");
        check (m->find (prefix + "Keys/Bell") != nullptr && m->find (prefix + "Keys/Bell")->libraryRoot == movedExtra, "entries point to the new folders");
        TestClient client (*svc);
        auto inst = client.load (prefix + "Keys/Bell");
        check (inst != nullptr && inst->samples.size() == 2, "imported instrument loads from its new folder", client.error);
        inst = client.load ("Keys/Bell");
        check (inst != nullptr && inst->samples.size() == 4, "main instrument loads from its new folder", client.error);
        inst = nullptr;
        client.release();
        main = movedMain;
        extra = movedExtra;
    }

    section ("Manual root per library");
    {
        before = svc->scanCount();
        svc->setManualRoot (prefix + "Keys/Bell", "Keys/Bell/Bell C5.wav", 61);
        check (waitScan (*svc, before), "rescan after a manual root");
        m = svc->model();
        const auto* e = m->find (prefix + "Keys/Bell");
        const auto* mb = m->find ("Keys/Bell");
        check (e != nullptr && mb != nullptr && e->samples[0].rootNote == 61 && e->samples[0].mappingSource == "manual"
               && mb->samples[0].rootNote == 60, "manual root applies to the imported library only (same relative path in main untouched)");
        before = svc->scanCount();
        svc->setManualRoot (prefix + "Keys/Bell", "Keys/Bell/Bell C5.wav", -1);
        check (waitScan (*svc, before) && svc->model()->find (prefix + "Keys/Bell")->samples[0].rootNote == 60, "manual root removed");
    }

    section ("Cache budget and streaming settings");
    {
        TestClient a (*svc), b (*svc);
        auto i1 = a.load ("Keys/Bell");
        auto i2 = b.load (prefix + "Keys/Bell");
        auto i3 = a.load ("Pads/Warm Pad");
        check (i1 != nullptr && i2 != nullptr && i3 != nullptr && svc->cachedBytes() >= i1->memoryBytes() + i2->memoryBytes() + i3->memoryBytes(),
               "three instruments cached", juce::File::descriptionOfSizeInBytes ((juce::int64) svc->cachedBytes()));
        // 'b' still plays i2; a tiny budget evicts only what no instance uses.
        i1 = nullptr; i3 = nullptr;
        a.release();
        // (the service thread may hold its own reference for a moment after a delivery)
        check (waitUntil ([&] { svc->setCacheBudget (1); return svc->cachedBytes() == i2->memoryBytes(); }, 3000), "budget below one instrument: unused instruments dropped, the one in use kept",
               juce::String ((juce::int64) svc->cachedBytes()) + " bytes");
        i2 = nullptr;
        b.release();
        check (waitUntil ([&] { svc->setCacheBudget (1); return svc->cachedBytes() == 0; }, 3000), "nothing in use: cache empty within the budget");

        svc->setCacheBudgetMB (1);
        check (svc->cacheBudgetMB() == 128 && svc->cacheBudgetBytes() == (size_t) 128 * 1024 * 1024, "cache budget clamped to 128 MB");
        svc->setCacheBudgetMB (1000000);
        check (svc->cacheBudgetMB() == 8192, "cache budget clamped to 8192 MB");
        svc->setCacheBudgetMB (300);

        auto i4 = a.load ("Keys/Bell");
        check (i4 != nullptr && svc->cachedBytes() > 0, "instrument cached");
        i4 = nullptr;
        a.release();
        const auto cachedBefore = svc->cachedBytes();
        svc->setStreaming (svc->streamingMode(), svc->preloadFrames());
        check (svc->cachedBytes() == cachedBefore && cachedBefore > 0, "same streaming settings: cache kept");
        svc->setStreaming (StreamingMode::off, 10);
        check (svc->streamingMode() == StreamingMode::off && svc->preloadFrames() == 8192 && svc->cachedBytes() == 0
               && svc->loadOptions().streaming == StreamingMode::off && svc->loadOptions().preloadFrames == 8192,
               "streaming change: preload clamped to 8192, passed in LoadOptions, cached instruments dropped");
        svc->setStreaming (StreamingMode::automatic, 100000000);
        check (svc->preloadFrames() == 262144, "preload clamped to 262144");
        svc->setStreaming (StreamingMode::always, 100000);
        auto i5 = a.load ("Keys/Bell");
        check (i5 != nullptr, "loads after a streaming change", a.error);
        i5 = nullptr;
        a.release();
    }

    section ("Settings persistence");
    svc.reset();
    {
        const auto json = juce::JSON::parse (paths::settingsFile());
        check (json["streamingMode"].toString() == "always" && (int) json["preloadFrames"] == 100000 && (int) json["cacheBudgetMB"] == 300
               && json["extraLibraryRoots"].getArray() != nullptr && json["extraLibraryRoots"].getArray()->size() == 1,
               "Settings.json keys: cacheBudgetMB, streamingMode, preloadFrames, extraLibraryRoots");
        LibraryService again;
        check (again.cacheBudgetMB() == 300 && again.cacheBudgetBytes() == (size_t) 300 * 1024 * 1024 && again.streamingMode() == StreamingMode::always
               && again.preloadFrames() == 100000 && again.loadOptions().streaming == StreamingMode::always && again.loadOptions().preloadFrames == 100000,
               "a new LibraryService reads the saved settings");
        check (waitUntil ([&] { return again.hasScanned() && ! again.isScanning(); }, 30000) && again.model()->roots.size() == 2
               && again.model()->roots[1].folder == extra && idsOf (*again.model()) == allIds, "libraries and relocations restored after a restart");
    }
    {
        paths::updateSettings ([] (juce::DynamicObject& o)
        {
            o.setProperty ("cacheBudgetMB", "lots");
            o.setProperty ("streamingMode", "sometimes");
            o.setProperty ("preloadFrames", -5);
        });
        LibraryService bad;
        check (bad.cacheBudgetMB() == 1024 && bad.streamingMode() == StreamingMode::automatic && bad.preloadFrames() == 8192,
               "invalid settings: defaults / clamped values");
    }
}

//==============================================================================
void testRealLibrary (const juce::File& root, const juce::File& base, bool quick)
{
    section ("Library service with the real library (" + root.getFullPathName() + ")");
    paths::setLibraryRootOverride (root);
    paths::updateSettings ([] (juce::DynamicObject& o) { o.removeProperty ("extraLibraryRoots"); o.removeProperty ("cacheBudgetMB"); });

    // Independent count: folders (below the root) that directly hold audio files, AppleDouble files ignored.
    std::map<juce::String, int> folders;
    int files = 0;
    for (const auto& e : juce::RangedDirectoryIterator (root, true, "*", juce::File::findFiles, juce::File::FollowSymlinks::noCycles))
    {
        const auto f = e.getFile();
        if (f.getFileName().startsWith ("._") || ! f.hasFileExtension ("wav;aif;aiff;flac") || f.getParentDirectory() == root) continue;
        ++folders[f.getParentDirectory().getFullPathName()];
        ++files;
    }

    auto t0 = juce::Time::getMillisecondCounterHiRes();
    LibraryService svc;
    check (waitUntil ([&] { return svc.hasScanned() && ! svc.isScanning(); }, 120000), "scanned");
    auto t1 = juce::Time::getMillisecondCounterHiRes();
    auto m = svc.model();
    check ((int) m->instruments.size() == (int) folders.size() && m->totalSamples == files,
           "instrument and sample counts match an independent walk of the folder",
           juce::String ((int) m->instruments.size()) + " instruments / " + juce::String ((int) folders.size()) + " folders, "
               + juce::String (m->totalSamples) + " / " + juce::String (files) + " samples, first scan " + juce::String (t1 - t0, 0) + " ms");
    check (m->roots.size() == 1 && m->roots[0].available && m->roots[0].instrumentCount == (int) m->instruments.size() && m->missingFiles.isEmpty(),
           "main library available, nothing missing", juce::String (m->missingFiles.size()) + " missing, " + juce::String ((int) m->presetFiles.size()) + " preset files");
    bool idsRelative = true;
    for (auto& i : m->instruments) idsRelative &= ! i.id.startsWith ("+") && i.libraryRoot == root && i.rootIndex == 0;
    check (idsRelative, "main library ids are relative folder paths");
    auto t2 = juce::Time::getMillisecondCounterHiRes();
    check (rescanAndWait (svc) && svc.model()->totalSamples == files && svc.model()->missingFiles.isEmpty(), "rescan with the index",
           juce::String (juce::Time::getMillisecondCounterHiRes() - t2, 0) + " ms");

    // An imported library next to the real one.
    auto extra = base.getChildFile ("Imported Next To Real");
    buildExtraLibrary (extra);
    const int before = svc.scanCount();
    const auto label = svc.importLibrary (extra);
    check (label.isNotEmpty() && waitScan (svc, before), "import a library next to the real one", svc.lastError());
    auto m2 = svc.model();
    check ((int) m2->instruments.size() == (int) m->instruments.size() + 2 && m2->totalSamples == files + 3 && m2->roots.size() == 2
           && m2->categories.size() >= m->categories.size(), "imported instruments added, real library unchanged",
           juce::String ((int) m2->categories.size()) + " categories");
    svc.removeLibrary (label);

    // Cache budget with real instruments (tens of MB each).
    svc.setCacheBudgetMB (128);
    {
        TestClient client (svc);
        const int count = quick ? 2 : 3;
        size_t peak = 0;
        for (int k = 0; k < count && k < (int) m->instruments.size(); ++k)
        {
            auto inst = client.load (m->instruments[(size_t) (k * (int) m->instruments.size() / count)].id);
            check (inst != nullptr, "load " + client.id, client.error);
            inst = nullptr;
            peak = juce::jmax (peak, svc.cachedBytes());
        }
        client.release();
        check (waitUntil ([&] { svc.setCacheBudgetMB (128); return svc.cachedBytes() <= (size_t) 128 * 1024 * 1024; }, 3000), "cache stays within a 128 MB budget once instruments are unused",
               juce::File::descriptionOfSizeInBytes ((juce::int64) svc.cachedBytes()) + ", peak " + juce::File::descriptionOfSizeInBytes ((juce::int64) peak));
    }
}
}

void runLibraryTests (const juce::File& libraryRoot, bool quick)
{
    const auto savedOverride = paths::libraryRootOverride();
    const Snapshot settings (paths::settingsFile()), mainIndex (paths::indexCacheFile());
    juce::Array<juce::File> indexesBefore;
    paths::supportFolder().findChildFiles (indexesBefore, juce::File::findFiles, false, "LibraryIndex-*.json");

    auto base = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("swellkeys-library-tests");
    base.deleteRecursively();
    base.createDirectory();

    testPathsAndIndex (base.getChildFile ("paths"));
    testService (base.getChildFile ("service"));
    if (libraryRoot.isDirectory())
        testRealLibrary (libraryRoot, base.getChildFile ("real"), quick);

    // Leave the support folder as found: later tests (processor, streaming) use it.
    base.deleteRecursively();
    juce::Array<juce::File> indexesAfter;
    paths::supportFolder().findChildFiles (indexesAfter, juce::File::findFiles, false, "LibraryIndex-*.json");
    for (auto& f : indexesAfter) if (! indexesBefore.contains (f)) f.deleteFile();
    settings.restore();
    mainIndex.restore();
    paths::setLibraryRootOverride (savedOverride);
}
