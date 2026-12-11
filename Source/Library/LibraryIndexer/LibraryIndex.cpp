#include "LibraryIndex.h"

namespace swellkeys
{
namespace
{
juce::var infoToVar (const SampleFileInfo& i)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("container", i.container);
    o->setProperty ("channels", i.numChannels);
    o->setProperty ("bits", i.bitsPerSample);
    o->setProperty ("float", i.isFloat);
    o->setProperty ("rate", i.sampleRate);
    o->setProperty ("frames", i.numFrames);
    o->setProperty ("unity", i.unityNote);
    o->setProperty ("fine", i.fineTuneCents);
    o->setProperty ("keys", juce::Array<juce::var> { i.lowKey, i.highKey });
    o->setProperty ("vels", juce::Array<juce::var> { i.lowVel, i.highVel });
    if (i.hasLoop) o->setProperty ("loop", juce::Array<juce::var> { i.loopStart, i.loopEnd, i.loopType });
    return o;
}

// Element i of a JSON array, or void if 'v' is not an array or is too short (a hand-edited or corrupted
// index must never crash the plugin: juce::var's operator[] asserts and dereferences null in that case).
juce::var at (const juce::var& v, int i)
{
    if (auto* a = v.getArray()) if (juce::isPositiveAndBelow (i, a->size())) return a->getReference (i);
    return {};
}

SampleFileInfo infoFromVar (const juce::var& v)
{
    SampleFileInfo i;
    i.container = v["container"].toString();
    i.numChannels = v["channels"]; i.bitsPerSample = v["bits"]; i.isFloat = v["float"];
    i.sampleRate = v["rate"]; i.numFrames = (juce::int64) v["frames"];
    i.unityNote = v["unity"]; i.fineTuneCents = v["fine"];
    if (! v.isObject()) return i;
    i.lowKey = at (v["keys"], 0); i.highKey = at (v["keys"], 1); i.lowVel = at (v["vels"], 0); i.highVel = at (v["vels"], 1);
    if (auto* loop = v["loop"].getArray(); loop != nullptr && loop->size() >= 3)
    {
        i.loopStart = (juce::int64) loop->getReference (0); i.loopEnd = (juce::int64) loop->getReference (1); i.loopType = loop->getReference (2);
        i.hasLoop = i.loopEnd > i.loopStart + 1 && i.loopStart >= 0;
    }
    i.ok = i.numChannels > 0 && i.sampleRate > 0 && i.numFrames > 0;
    return i;
}
}

juce::var LibraryIndex::analysisToVar (const SampleAnalysis& a)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("onset", a.onsetFrame);
    o->setProperty ("peakDb", a.peakDb);
    o->setProperty ("rmsDb", a.attackRmsDb);
    o->setProperty ("tail", a.tailEndFrame);
    o->setProperty ("hz", a.detectedHz);
    o->setProperty ("conf", a.pitchConfidence);
    o->setProperty ("cents", a.centsFromRoot);
    o->setProperty ("oct", a.octaveOffset);
    // Additive key (phase 5): the format version stays 1, older builds ignore it. Absent while unknown.
    if (a.usefulEndFrame > 0) o->setProperty ("uend", a.usefulEndFrame);
    return o;
}

SampleAnalysis LibraryIndex::analysisFromVar (const juce::var& v)
{
    SampleAnalysis a;
    if (! v.isObject()) return a;
    a.done = true;
    a.onsetFrame = (juce::int64) v["onset"]; a.peakDb = v["peakDb"]; a.attackRmsDb = v["rmsDb"];
    a.tailEndFrame = (juce::int64) v["tail"]; a.detectedHz = v["hz"]; a.pitchConfidence = v["conf"];
    a.centsFromRoot = v["cents"]; a.octaveOffset = v["oct"];
    a.usefulEndFrame = v.hasProperty ("uend") ? juce::jmax<juce::int64> (0, (juce::int64) v["uend"]) : 0;   // 0 = unknown
    return a;
}

bool LibraryIndex::load (const juce::File& file)
{
    samples.clear(); manualRoots.clear(); missing.clear(); unsavedManualRoots.clear(); libraryRoot = juce::File();
    const auto json = juce::JSON::parse (file);
    if (! json.isObject() || (int) json["formatVersion"] != formatVersion) return false;
    libraryRoot = juce::File (json["root"].toString());
    if (auto* m = json["manualRoots"].getDynamicObject())
        for (auto& p : m->getProperties()) manualRoots[p.name.toString()] = p.value;
    if (auto* arr = json["samples"].getArray())
        for (auto& v : *arr)
        {
            if (! v.isObject() || v["path"].toString().isEmpty()) continue;
            SampleEntry s;
            s.relativePath = v["path"].toString();
            s.fileSize = (juce::int64) v["size"]; s.modTime = (juce::int64) v["mtime"];
            s.info = infoFromVar (v["info"]);
            s.analysis = analysisFromVar (v["analysis"]);
            auto mr = manualRoots.find (s.relativePath);
            s.manualRoot = mr != manualRoots.end() ? mr->second : -1;
            samples[s.relativePath] = s;
            if ((bool) v["missing"]) missing.insert (s.relativePath);
        }
    dirty = false;
    return true;
}

bool LibraryIndex::save (const juce::File& file)
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("formatVersion", formatVersion);
    root->setProperty ("generator", "Swell Keys " SWELL_KEYS_VERSION);
    root->setProperty ("root", libraryRoot.getFullPathName());
    auto* mr = new juce::DynamicObject();
    for (auto& [k, v] : manualRoots) mr->setProperty (k, v);
    root->setProperty ("manualRoots", mr);
    juce::Array<juce::var> arr;
    for (auto& [k, s] : samples)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("path", s.relativePath);
        o->setProperty ("size", s.fileSize);
        o->setProperty ("mtime", s.modTime);
        o->setProperty ("info", infoToVar (s.info));
        if (s.analysis.done) o->setProperty ("analysis", analysisToVar (s.analysis));
        if (missing.count (k) > 0) o->setProperty ("missing", true);   // additive field: older readers ignore it
        arr.add (o);
    }
    root->setProperty ("samples", arr);
    // Unique temporary name (several hosts may save at once), then an atomic replace: a reader never sees
    // a half-written or missing index.
    auto tmp = file.getSiblingFile (file.getFileName() + "." + juce::String::toHexString (juce::Random().nextInt64()) + ".tmp");
    if (! tmp.replaceWithText (juce::JSON::toString (juce::var (root), true))) return false;
    const bool ok = tmp.replaceFileIn (file);
    if (! ok) tmp.deleteFile();
    if (ok) { dirty = false; unsavedManualRoots.clear(); }
    return ok;
}

void LibraryIndex::setFrom (const LibraryModel& model) { setFrom (model, 0); }

void LibraryIndex::setFrom (const LibraryModel& model, int rootIndex)
{
    const auto folder = juce::isPositiveAndBelow (rootIndex, (int) model.roots.size()) ? model.roots[(size_t) rootIndex].folder
                                                                                        : model.root;
    const bool sameFolder = folder == libraryRoot;
    std::map<juce::String, SampleEntry> fresh;
    for (auto& inst : model.instruments)
    {
        if (inst.rootIndex != rootIndex && ! model.roots.empty()) continue;
        for (auto& s : inst.samples)
        {
            auto copy = s;
            auto old = samples.find (s.relativePath);
            // Analysis is reused when the file is unchanged (also after a relocation: same relative path, size, date).
            if (! copy.analysis.done && old != samples.end() && old->second.fileSize == s.fileSize && old->second.modTime == s.modTime)
                copy.analysis = old->second.analysis;
            fresh[s.relativePath] = copy;
        }
    }
    std::set<juce::String> stillMissing;
    if (sameFolder)
        for (auto& [path, s] : samples)
            if (fresh.find (path) == fresh.end() && ! folder.getChildFile (path).exists())
            {
                fresh[path] = s;   // keeps size / date / analysis: if the same file comes back, nothing is re-read
                stillMissing.insert (path);
            }
    libraryRoot = folder;
    samples.swap (fresh);
    missing.swap (stillMissing);
    dirty = true;
}

void LibraryIndex::updateAnalysis (const juce::String& path, const SampleAnalysis& a)
{
    auto it = samples.find (path);
    if (it != samples.end()) { it->second.analysis = a; dirty = true; }
}

void LibraryIndex::setManualRoot (const juce::String& path, int note)
{
    if (note < 0) manualRoots.erase (path); else manualRoots[path] = note;
    unsavedManualRoots[path] = note < 0 ? -1 : note;
    auto it = samples.find (path);
    if (it != samples.end()) it->second.manualRoot = note;
    dirty = true;
}

void LibraryIndex::mergeNewerFile (LibraryIndex&& newer)
{
    bool changedHere = ! unsavedManualRoots.empty();
    for (auto& [path, note] : unsavedManualRoots)
    {
        if (note < 0) newer.manualRoots.erase (path); else newer.manualRoots[path] = note;
    }
    for (auto& [path, s] : newer.samples)
    {
        auto mr = newer.manualRoots.find (path);
        s.manualRoot = mr != newer.manualRoots.end() ? mr->second : -1;
        auto mine = samples.find (path);
        if (! s.analysis.done && mine != samples.end() && mine->second.analysis.done
            && mine->second.fileSize == s.fileSize && mine->second.modTime == s.modTime)
        {
            s.analysis = mine->second.analysis;
            changedHere = true;
        }
    }
    libraryRoot = newer.libraryRoot;
    samples.swap (newer.samples);
    manualRoots.swap (newer.manualRoots);
    missing.swap (newer.missing);
    dirty = changedHere;   // unsaved changes stay unsaved
}

const SampleEntry* LibraryIndex::findSample (const juce::String& path) const
{
    auto it = samples.find (path);
    return it != samples.end() ? &it->second : nullptr;
}

juce::StringArray LibraryIndex::knownPaths() const
{
    juce::StringArray a;
    for (auto& [path, s] : samples) a.add (path);
    return a;
}

int LibraryIndex::forgetMissing()
{
    const int n = (int) missing.size();
    for (auto& path : missing) samples.erase (path);
    missing.clear();
    if (n > 0) dirty = true;
    return n;
}

int LibraryIndex::manualRootFor (const juce::String& path) const
{
    auto it = manualRoots.find (path);
    return it != manualRoots.end() ? it->second : -1;
}

juce::String LibraryIndex::mappingReport (const LibraryModel& m)
{
    juce::String r;
    r << "# Swell Keys - Mapping report\n\n"
      << "Library: `" << m.root.getFullPathName() << "`  \n"
      << "Scanned: " << m.scannedAt.toString (true, true) << "  \n"
      << "Instruments: " << (int) m.instruments.size() << " in " << (int) m.categories.size() << " categories, "
      << m.totalSamples << " samples, " << juce::File::descriptionOfSizeInBytes (m.totalBytes) << "\n\n"
      << "Root notes are MIDI numbers (60 = middle C). `cents` = detected pitch minus mapped root, folded to the nearest "
         "octave; `oct` = octave difference reported by the detector (the YIN detector often locks one octave off on "
         "bells, organs and mallets, so a non-zero `oct` with small cents is not a mapping error). "
         "`conf` is the detector confidence (0..1).\n\n";
    for (auto& c : m.categories)
    {
        r << "## " << c.display << " (`" << c.folder << "`)\n\n";
        for (auto idx : c.instruments)
        {
            auto& inst = m.instruments[(size_t) idx];
            int analysed = 0, pitchOk = 0, lowConf = 0, outOfTune = 0;
            juce::String flagged;
            for (auto& s : inst.samples)
            {
                if (! s.analysis.done) continue;
                ++analysed;
                if (s.analysis.pitchConfidence < 0.5f) { ++lowConf; continue; }
                if (std::abs (s.analysis.centsFromRoot) <= 35.0f) ++pitchOk;
                else
                {
                    ++outOfTune;
                    flagged << "  - `" << juce::File::createFileWithoutCheckingPath (s.relativePath).getFileName() << "` root "
                            << s.rootNote << ", detected " << juce::String (s.analysis.detectedHz, 1) << " Hz ("
                            << juce::String (s.analysis.centsFromRoot, 0) << " cents, conf " << juce::String (s.analysis.pitchConfidence, 2) << ")\n";
                }
            }
            r << "### " << inst.displayName << " (`" << inst.id << "`)\n\n"
              << "- Samples: " << (int) inst.samples.size() << ", " << juce::File::descriptionOfSizeInBytes (inst.totalBytes)
              << ", roots " << inst.lowestRoot << "-" << inst.highestRoot
              << " (" << midiNoteName (inst.lowestRoot) << "-" << midiNoteName (inst.highestRoot) << " with C4 = 60)\n"
              << "- File-name octave convention: " << (inst.octaveConvention == OctaveConvention::c5is60 ? "C5 = 60 (FL Studio)" : inst.octaveConvention == OctaveConvention::c4is60 ? "C4 = 60" : "C3 = 60") << "\n"
              << "- Velocity layers: " << (inst.velocityLayers.isEmpty() ? juce::String ("1 (no velocity in names)") : juce::String (inst.velocityLayers.size()) + " (" + [&] { juce::StringArray a; for (auto v : inst.velocityLayers) a.add (juce::String (v)); return a.joinIntoString (", "); }() + ")")
              << ", round robins: " << inst.maxRoundRobin << "\n";
            if (inst.sfzFiles.size() > 0) r << "- SFZ files found (not used yet): " << inst.sfzFiles.joinIntoString (", ") << "\n";
            if (inst.unsupportedFiles.size() > 0) r << "- Not playable: " << inst.unsupportedFiles.joinIntoString (", ") << "\n";
            if (analysed > 0)
            {
                r << "- Pitch check: " << pitchOk << "/" << analysed << " within 35 cents of the root, " << lowConf << " low-confidence, " << outOfTune << " flagged\n";
                float maxOnset = 0, sumOnset = 0;
                for (auto& s : inst.samples) if (s.analysis.done && s.info.sampleRate > 0)
                { auto ms = (float) ((double) s.analysis.onsetFrame * 1000.0 / s.info.sampleRate); maxOnset = juce::jmax (maxOnset, ms); sumOnset += ms; }
                r << "- Leading silence skipped: mean " << juce::String (sumOnset / (float) juce::jmax (1, analysed), 1) << " ms, max " << juce::String (maxOnset, 1) << " ms\n";
            }
            if (flagged.isNotEmpty()) r << "- Flagged samples:\n" << flagged;
            r << "\n";
        }
    }
    if (m.problems.size() > 0)
    {
        r << "## Problems\n\n";
        for (auto& p : m.problems) r << "- " << p << "\n";
    }
    else r << "## Problems\n\nNone: every file was readable and every root note resolved.\n";
    return r;
}
}
