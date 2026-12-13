#include "LibraryScanner.h"
#include "SwellLang.h"
#include "../LibraryIndexer/LibraryIndex.h"
#include <set>

namespace swellkeys
{
OctaveConvention LibraryScanner::detectConvention (const std::vector<juce::File>& files, const std::vector<SampleFileInfo>& infos)
{
    const OctaveConvention options[] = { OctaveConvention::c5is60, OctaveConvention::c4is60, OctaveConvention::c3is60 };
    int best = 0, bestScore = -1;
    for (int o = 0; o < 3; ++o)
    {
        int score = 0;
        for (size_t i = 0; i < files.size(); ++i)
            if (infos[i].unityNote >= 0)
                if (auto p = parseSampleName (files[i].getFileNameWithoutExtension(), options[o]))
                    if (p->midiNote == infos[i].unityNote) ++score;
        if (score > bestScore) { bestScore = score; best = o; }
    }
    return options[best];   // ties (no chunks at all) -> C5 = 60, the convention of the Swell libraries
}

void LibraryScanner::resolveMapping (InstrumentEntry& inst)
{
    std::set<int> layers;
    inst.lowestRoot = 127; inst.highestRoot = 0; inst.maxRoundRobin = 1;
    for (auto& s : inst.samples)
    {
        const auto parsed = parseSampleName (s.relativePath.fromLastOccurrenceOf ("/", false, false)   // relative paths always use '/'
                                                       .upToLastOccurrenceOf (".", false, false), inst.octaveConvention);
        s.nameNote = parsed ? parsed->midiNote : -1;
        if (parsed) { s.velocity = parsed->velocity; s.roundRobin = parsed->roundRobin; s.isRelease = parsed->isRelease; }
        const int chunk = (s.info.unityNote >= 0 && s.info.unityNote < 128) ? s.info.unityNote : -1;
        s.nameChunkConflict = chunk >= 0 && s.nameNote >= 0 && chunk != s.nameNote;
        if (s.manualRoot >= 0)          { s.rootNote = s.manualRoot; s.mappingSource = "manual"; }
        else if (chunk >= 0 && s.nameNote == chunk) { s.rootNote = chunk; s.mappingSource = "smpl chunk + name"; }
        else if (chunk >= 0)            { s.rootNote = chunk; s.mappingSource = "smpl chunk"; }
        else if (s.nameNote >= 0)       { s.rootNote = s.nameNote; s.mappingSource = "file name"; }
        else                            { s.rootNote = -1; s.mappingSource = "unmapped"; }
        if (s.rootNote >= 0 && ! s.isRelease)
        {
            inst.lowestRoot = juce::jmin (inst.lowestRoot, s.rootNote);
            inst.highestRoot = juce::jmax (inst.highestRoot, s.rootNote);
        }
        if (s.velocity > 0) layers.insert (s.velocity);
        if (s.roundRobin > 0) inst.maxRoundRobin = juce::jmax (inst.maxRoundRobin, s.roundRobin);
    }
    inst.velocityLayers.clear();
    for (auto v : layers) inst.velocityLayers.add (v);
}

juce::String LibraryScanner::labelOfId (const juce::String& id)
{
    return id.startsWithChar ('+') && id.containsChar ('/') ? id.substring (1, id.indexOfChar ('/')) : juce::String();
}

juce::String LibraryScanner::relativeOfId (const juce::String& id)
{
    return id.startsWithChar ('+') && id.containsChar ('/') ? id.fromFirstOccurrenceOf ("/", false, false) : id;
}

LibraryModel LibraryScanner::scan (const juce::File& root, const DisplayNames& names, const LibraryIndex* cache, std::function<bool()> shouldCancel)
{
    return scan (std::vector<Root> { { root, {}, names, cache } }, std::move (shouldCancel));
}

namespace
{
// Scans one library folder into 'model' (instruments appended, categories built later by the caller).
// Returns false when cancelled.
bool scanRoot (LibraryModel& model, int rootIndex, const LibraryScanner::Root& r, const std::function<bool()>& shouldCancel)
{
    const auto& root = r.folder;
    auto& info = model.roots[(size_t) rootIndex];
    const auto prefix = info.idPrefix();

    // Every folder (recursive) that directly contains audio files or an SFZ is an instrument.
    std::map<juce::String, std::vector<juce::File>> audioByFolder;
    std::map<juce::String, juce::StringArray> otherByFolder, sfzByFolder;
    std::set<juce::String> audioOnDisk;   // relative paths of every audio file found (readable or not)
    for (const auto& entry : juce::RangedDirectoryIterator (root, true, "*", juce::File::findFiles, juce::File::FollowSymlinks::noCycles))
    {
        if (shouldCancel && shouldCancel()) return false;
        const auto f = entry.getFile();
        const auto name = f.getFileName();
        if (name.startsWith (".")) continue;   // .DS_Store, ._ AppleDouble files on exFAT drives: never read as audio or presets
        if (f.hasFileExtension ("skpreset"))
        {
            model.presetFiles.push_back ({ rootIndex, f.getRelativePathFrom (root).replaceCharacter ('\\', '/'), f });
            continue;
        }
        const auto folder = f.getParentDirectory().getRelativePathFrom (root).replaceCharacter ('\\', '/');
        if (folder == ".") continue;           // files at the root itself (metadata, readme) are not instruments
        if (isSupportedAudioFile (f))
        {
            audioByFolder[folder].push_back (f);
            audioOnDisk.insert (f.getRelativePathFrom (root).replaceCharacter ('\\', '/'));
        }
        else if (f.hasFileExtension ("sfz")) sfzByFolder[folder].add (name);
        else if (f.hasFileExtension ("nki;nkm;nkx;nkc;nkr;ncw;exs;dwp;fst;sf2;ksd;kmp;rx2;rex;mp3;m4a;ogg"))
            otherByFolder[folder].add (name);
    }
    for (auto& [folder, files] : sfzByFolder) if (audioByFolder.find (folder) == audioByFolder.end()) audioByFolder[folder] = {};

    const auto* cache = r.cache;
    std::map<juce::String, size_t> instrumentById;
    for (auto& [folder, files] : audioByFolder)
    {
        std::sort (files.begin(), files.end(), [] (auto& a, auto& b) { return a.getFileName().compareNatural (b.getFileName()) < 0; });
        InstrumentEntry inst;
        inst.id = prefix + folder;
        inst.rootIndex = rootIndex;
        inst.libraryRoot = root;
        auto parts = juce::StringArray::fromTokens (folder, "/", "");
        inst.folderName = parts[parts.size() - 1];
        inst.categoryFolder = parts.size() > 1 ? parts[0] : juce::String ("Instruments");
        if (parts.size() > 2) { auto mid = parts; mid.removeRange (0, 1); mid.remove (mid.size() - 1); inst.subPath = mid.joinIntoString ("/"); }
        // Metadata keys are relative to the library that ships them, so they survive an import under any label.
        inst.displayName = r.names.instrument (folder, inst.folderName);
        inst.categoryDisplay = r.names.category (inst.categoryFolder);
        inst.tags = r.names.tags (folder);
        inst.description = r.names.description (folder);
        inst.sfzFiles = sfzByFolder[folder];
        inst.unsupportedFiles = otherByFolder[folder];

        std::vector<SampleFileInfo> infos;
        for (auto& f : files)
        {
            if (shouldCancel && shouldCancel()) return false;
            SampleEntry s;
            s.relativePath = f.getRelativePathFrom (root).replaceCharacter ('\\', '/');
            s.fileSize = f.getSize();
            s.modTime = f.getLastModificationTime().toMilliseconds();
            const SampleEntry* cached = cache != nullptr ? cache->findSample (s.relativePath) : nullptr;
            if (cached != nullptr && cached->fileSize == s.fileSize && cached->modTime == s.modTime && cached->info.ok)
            {
                s.info = cached->info;
                s.analysis = cached->analysis;
                s.manualRoot = cached->manualRoot;
            }
            else
                s.info = readSampleFileInfo (f);
            if (! s.info.ok)
            {
                inst.unsupportedFiles.add (f.getFileName() + " (" + s.info.error + ")");
                model.problems.add (prefix + s.relativePath + ": " + s.info.error);
                continue;
            }
            // Manual root corrections survive a rescan even when the file changed.
            if (s.manualRoot < 0 && cache != nullptr) s.manualRoot = cache->manualRootFor (s.relativePath);
            inst.totalBytes += s.fileSize;
            infos.push_back (s.info);
            inst.samples.push_back (std::move (s));
        }
        std::vector<juce::File> kept;
        for (auto& s : inst.samples) kept.push_back (root.getChildFile (s.relativePath));
        inst.octaveConvention = LibraryScanner::detectConvention (kept, infos);
        LibraryScanner::resolveMapping (inst);
        for (auto& s : inst.samples)
        {
            if (s.rootNote < 0) model.problems.add (prefix + s.relativePath + ": no root note (name and chunks unreadable)");
            if (s.nameChunkConflict) model.problems.add (prefix + s.relativePath + ": file name says " + juce::String (s.nameNote)
                                                         + " but smpl chunk says " + juce::String (s.info.unityNote) + " (chunk used)");
        }
        if (inst.samples.empty() && inst.sfzFiles.isEmpty()) continue;

        info.instrumentCount++;
        info.sampleCount += (int) inst.samples.size();
        info.totalBytes += inst.totalBytes;
        instrumentById[inst.id] = model.instruments.size();
        model.instruments.push_back (std::move (inst));
    }

    // Missing samples: known by this folder's index (previous scans) but gone from the disk. An index made for
    // another folder (relocated library) says nothing about this one.
    if (cache != nullptr && cache->root() == root)
        for (auto& path : cache->knownPaths())
        {
            if (audioOnDisk.count (path) > 0) continue;
            const auto id = prefix + path.upToLastOccurrenceOf ("/", false, false);
            auto it = instrumentById.find (id);
            if (it != instrumentById.end()) model.instruments[it->second].missingFiles.add (path);
            model.missingFiles.add (id + ": " + path);
        }
    return true;
}
}

LibraryModel LibraryScanner::scan (const std::vector<Root>& roots, std::function<bool()> shouldCancel)
{
    LibraryModel model;
    model.root = roots.empty() ? juce::File() : roots.front().folder;
    model.scannedAt = juce::Time::getCurrentTime();
    for (size_t i = 0; i < roots.size(); ++i)
    {
        const auto& r = roots[i];
        LibraryRoot info;
        info.folder = r.folder;
        info.label = r.label;
        info.available = r.folder != juce::File() && r.folder.isDirectory();
        model.roots.push_back (info);
        if (! info.available)
        {
            // One line for the whole folder (disk unplugged, folder moved): not one "missing" line per sample.
            model.problems.add (r.label.isEmpty() ? swell::tr ("Library folder not found: ", "Dossier de bibliothèque introuvable : ", "Carpeta de biblioteca no encontrada: ") + r.folder.getFullPathName()
                                                  : swell::tr ("Library \"", "Bibliothèque « ", "Biblioteca «") + r.label + swell::tr ("\" not available: ", " » indisponible : ", "» no disponible: ") + r.folder.getFullPathName()
                                                        + swell::tr (" (disk unplugged or folder moved: use Relocate)", " (disque débranché ou dossier déplacé : utilise Déplacer)", " (disco desconectado o carpeta movida: usa Reubicar)"));
            continue;
        }
        if (! scanRoot (model, (int) i, r, shouldCancel)) return model;
    }

    // Categories: first-level folder names, merged across libraries.
    std::map<juce::String, int> categoryIndex;
    for (size_t idx = 0; idx < model.instruments.size(); ++idx)
    {
        const auto& inst = model.instruments[idx];
        model.totalBytes += inst.totalBytes;
        model.totalSamples += (int) inst.samples.size();
        auto it = categoryIndex.find (inst.categoryFolder);
        if (it == categoryIndex.end())
        {
            it = categoryIndex.emplace (inst.categoryFolder, (int) model.categories.size()).first;
            model.categories.push_back ({ inst.categoryFolder, inst.categoryDisplay, {} });
        }
        model.categories[(size_t) it->second].instruments.push_back ((int) idx);
    }

    std::sort (model.categories.begin(), model.categories.end(), [] (auto& a, auto& b) { return a.display.compareNatural (b.display) < 0; });
    for (auto& c : model.categories)
        std::sort (c.instruments.begin(), c.instruments.end(), [&] (int a, int b)
                   {
                       const auto& ia = model.instruments[(size_t) a];
                       const auto& ib = model.instruments[(size_t) b];
                       const int byName = ia.displayName.compareNatural (ib.displayName);
                       return byName != 0 ? byName < 0 : ia.id < ib.id;   // same name in two libraries: stable order
                   });
    return model;
}
}
