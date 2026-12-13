#include "PresetManager.h"
#include "SwellLang.h"
#include <algorithm>
#include <set>

namespace swellkeys
{
namespace
{
const juce::String kInstPrefix ("inst:"), kLibPrefix ("lib:"), kUserPrefix ("user:");

juce::String generator() { return juce::String ("Swell Keys ") + SWELL_KEYS_VERSION; }

// Latin letters with diacritics -> plain ASCII (Latin-1 Supplement and Latin Extended-A, both cases).
struct Fold { juce::juce_wchar from, to; const char* ascii; };
constexpr Fold kFolds[] = {
    { 0xC0, 0xC5, "a" }, { 0xC6, 0xC6, "ae" }, { 0xC7, 0xC7, "c" }, { 0xC8, 0xCB, "e" }, { 0xCC, 0xCF, "i" },
    { 0xD0, 0xD0, "d" }, { 0xD1, 0xD1, "n" }, { 0xD2, 0xD6, "o" }, { 0xD8, 0xD8, "o" }, { 0xD9, 0xDC, "u" },
    { 0xDD, 0xDD, "y" }, { 0xDE, 0xDE, "th" }, { 0xDF, 0xDF, "ss" },
    { 0xE0, 0xE5, "a" }, { 0xE6, 0xE6, "ae" }, { 0xE7, 0xE7, "c" }, { 0xE8, 0xEB, "e" }, { 0xEC, 0xEF, "i" },
    { 0xF0, 0xF0, "d" }, { 0xF1, 0xF1, "n" }, { 0xF2, 0xF6, "o" }, { 0xF8, 0xF8, "o" }, { 0xF9, 0xFC, "u" },
    { 0xFD, 0xFD, "y" }, { 0xFE, 0xFE, "th" }, { 0xFF, 0xFF, "y" },
    { 0x100, 0x105, "a" }, { 0x106, 0x10D, "c" }, { 0x10E, 0x111, "d" }, { 0x112, 0x11B, "e" }, { 0x11C, 0x123, "g" },
    { 0x124, 0x127, "h" }, { 0x128, 0x131, "i" }, { 0x132, 0x133, "ij" }, { 0x134, 0x135, "j" }, { 0x136, 0x138, "k" },
    { 0x139, 0x142, "l" }, { 0x143, 0x14B, "n" }, { 0x14C, 0x151, "o" }, { 0x152, 0x153, "oe" }, { 0x154, 0x159, "r" },
    { 0x15A, 0x161, "s" }, { 0x162, 0x167, "t" }, { 0x168, 0x173, "u" }, { 0x174, 0x175, "w" }, { 0x176, 0x178, "y" },
    { 0x179, 0x17E, "z" }, { 0x17F, 0x17F, "s" },
};

int compareNames (const juce::String& foldedA, const juce::String& a, const juce::String& foldedB, const juce::String& b)
{
    int c = foldedA.compareNatural (foldedB);
    if (c == 0) c = a.compareNatural (b, true);   // "Éa" and "ea" still get a fixed order
    return c;
}

juce::StringArray mergeTags (const juce::StringArray& a, const juce::StringArray& b)
{
    juce::StringArray all (a);
    all.addArray (b);
    return UserData::cleanTags (all);
}

// Hidden files, AppleDouble "._x" and anything inside a hidden folder (".Trashes", ".git"...) are not presets.
bool isHiddenPath (const juce::String& relativePath)
{
    for (auto& part : juce::StringArray::fromTokens (relativePath.replaceCharacter ('\\', '/'), "/", ""))
        if (part.startsWithChar ('.'))
            return true;
    return false;
}

juce::String pathHash (const juce::String& relativePath)
{
    // juce::String::hashCode64 is a fixed algorithm, so the key is the same at every restart.
    return juce::String::toHexString (relativePath.replaceCharacter ('\\', '/').toLowerCase().hashCode64()).paddedLeft ('0', 16);
}
}

juce::String PresetManager::foldForSearch (const juce::String& s)
{
    juce::String out;
    out.preallocateBytes (s.getNumBytesAsUTF8() + 8);
    for (auto p = s.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        if (c >= 0x300 && c <= 0x36F) continue;   // combining accents (decomposed names, as macOS file names often are)
        const char* ascii = nullptr;
        if (c >= 0xC0 && c <= 0x17F)
            for (auto& f : kFolds)
                if (c >= f.from && c <= f.to) { ascii = f.ascii; break; }
        if (ascii != nullptr) out << ascii;
        else                  out << juce::String::charToString (juce::CharacterFunctions::toLowerCase (c));
    }
    return out;
}

//==============================================================================
PresetManager::PresetManager() = default;

juce::File PresetManager::userPresetFolder() const
{
    if (userFolderOverride != juce::File())
        return userFolderOverride;
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory)
               .getChildFile ("Swell Audio").getChildFile ("Swell Keys").getChildFile ("User Presets");
}

void PresetManager::setUserPresetFolderOverride (const juce::File& folder)
{
    userFolderOverride = folder;
    rescanUserPresets();
}

void PresetManager::setLibraryModel (std::shared_ptr<const LibraryModel> newModel)
{
    model = std::move (newModel);
    scanLibraryPresets();
    if (! userScanned)
        scanUserPresets();
    rebuild();
    sendChangeMessage();
}

void PresetManager::rescanUserPresets()
{
    // Keys of files without an id of their own (no id, copied file) can change when other files come or go:
    // favourites, recents and tags follow the file, not the old key.
    auto pathKey = [] (const juce::File& f)
    {
        return juce::File::areFileNamesCaseSensitive() ? f.getFullPathName() : f.getFullPathName().toLowerCase();
    };
    std::map<juce::String, juce::String> before;
    if (userScanned)
        for (auto& p : userPresets) before[pathKey (p.file)] = p.key;

    scanUserPresets();

    std::vector<std::pair<juce::String, juce::String>> moved;
    std::set<juce::String> afterPaths;
    for (auto& p : userPresets)
    {
        afterPaths.insert (pathKey (p.file));
        auto it = before.find (pathKey (p.file));
        if (it != before.end() && it->second != p.key)
            moved.emplace_back (it->second, p.key);
    }
    // Files gone since the last scan: their key is gone too, unless a file that was not there before now has it
    // (the same preset renamed or moved in the Finder: same id, so the same key).
    std::vector<std::pair<juce::String, juce::String>> gone;
    for (auto& [path, key] : before)
    {
        if (afterPaths.count (path) > 0) continue;
        const PresetInfo* owner = nullptr;
        for (auto& p : userPresets) if (p.key == key) { owner = &p; break; }
        if (owner == nullptr || before.count (pathKey (owner->file)) > 0)
            gone.emplace_back (key, juce::String());
    }
    if (! moved.empty() || ! gone.empty())
    {
        ++generation;
        for (auto* list : { &moved, &gone })
            for (auto& [from, to] : *list) keyMoves.push_back ({ generation, from, to });
        constexpr size_t kMaxLoggedMoves = 1000;
        if (keyMoves.size() > kMaxLoggedMoves)
            keyMoves.erase (keyMoves.begin(), keyMoves.begin() + (std::ptrdiff_t) (keyMoves.size() - kMaxLoggedMoves));
    }
    if (moved.size() == 1)
        data.renameKey (moved[0].first, moved[0].second);
    else if (moved.size() > 1)
    {
        // Keys may swap (a copy takes the plain key of its original): go through temporary keys.
        const auto tag = juce::Uuid().toString();
        for (size_t i = 0; i < moved.size(); ++i) data.renameKey (moved[i].first, "tmp:" + tag + ":" + juce::String ((int) i));
        for (size_t i = 0; i < moved.size(); ++i) data.renameKey ("tmp:" + tag + ":" + juce::String ((int) i), moved[i].second);
    }
    rebuild();
    sendChangeMessage();
}

juce::String PresetManager::followKey (const juce::String& key, juce::uint64 sinceGeneration) const
{
    // The moves of one generation happen at once (keys may swap): at most one step per generation.
    auto k = key;
    for (size_t i = 0; i < keyMoves.size() && k.isNotEmpty();)
    {
        const auto gen = keyMoves[i].generation;
        size_t end = i;
        while (end < keyMoves.size() && keyMoves[end].generation == gen) ++end;
        if (gen > sinceGeneration)
            for (size_t j = i; j < end; ++j)
                if (keyMoves[j].from == k) { k = keyMoves[j].to; break; }
        i = end;
    }
    return k;
}

PresetInfo PresetManager::infoFromFile (const PresetData& d, PresetSource source, const juce::String& key, const juce::File& file) const
{
    PresetInfo p;
    p.key = key;
    p.source = source;
    p.name = d.name.trim().isNotEmpty() ? d.name.trim() : file.getFileNameWithoutExtension();
    p.instrumentId = d.instrumentId;
    p.categoryFolder = p.categoryDisplay = d.category.trim();   // resolved against the model by rebuild()
    p.description = d.description;
    p.illustration = d.illustration;
    p.tags = d.tags;
    p.file = file;
    return p;
}

void PresetManager::scanLibraryPresets()
{
    libraryPresets.clear();
    libraryProblems.clear();
    if (model == nullptr) return;

    for (auto& pf : model->presetFiles)
    {
        juce::String rootId, idPrefix;
        juce::File file = pf.file;
        if (pf.rootIndex >= 0 && pf.rootIndex < (int) model->roots.size())
        {
            const auto& root = model->roots[(size_t) pf.rootIndex];
            rootId = root.label.isEmpty() ? juce::String() : "+" + root.label;
            idPrefix = root.idPrefix();
            if (file == juce::File()) file = root.folder.getChildFile (pf.relativePath);
        }
        else if (pf.rootIndex != 0)
        {
            libraryProblems.add (pf.relativePath + ": unknown library root " + juce::String (pf.rootIndex));
            continue;
        }
        if (file == juce::File()) file = model->root.getChildFile (pf.relativePath);

        PresetData d;
        juce::String err;
        if (! presetio::read (file, d, err))
        {
            libraryProblems.add (err.isNotEmpty() ? err : pf.relativePath);
            continue;
        }
        // A preset shipped in an imported library names its instrument portably ("Keys/Wurli"): the pack's author
        // cannot know the label given at import. Its own library comes first; otherwise the id is used as written.
        if (idPrefix.isNotEmpty() && ! d.instrumentId.startsWithChar ('+'))
            for (auto& folder : { d.instrumentFolder, d.instrumentId })
                if (folder.isNotEmpty() && model->find (idPrefix + folder) != nullptr) { d.instrumentId = idPrefix + folder; break; }
        const auto key = kLibPrefix + rootId + "/" + pf.relativePath.replaceCharacter ('\\', '/');
        libraryPresets.push_back (infoFromFile (d, PresetSource::library, key, file));
    }
}

void PresetManager::scanUserPresets()
{
    userScanned = true;
    userPresets.clear();
    userProblems.clear();
    userFileIds.clear();

    const auto folder = userPresetFolder();
    if (! folder.isDirectory()) return;   // created on the first save

    struct Found { juce::File file; juce::String rel; PresetData data; juce::Time created; };
    std::vector<Found> found;
    for (auto& f : folder.findChildFiles (juce::File::findFiles, true, "*", juce::File::FollowSymlinks::noCycles))
    {
        if (! f.getFileExtension().equalsIgnoreCase (presetio::kExtension)) continue;
        const auto rel = f.getRelativePathFrom (folder).replaceCharacter ('\\', '/');
        if (isHiddenPath (rel)) continue;
        Found x { f, rel, {}, f.getCreationTime() };
        juce::String err;
        if (! presetio::read (f, x.data, err))
        {
            userProblems.add (err);
            continue;
        }
        found.push_back (std::move (x));
    }
    // A fixed order makes the keys of files without id / with duplicated ids the same at every restart.
    std::sort (found.begin(), found.end(), [] (const Found& a, const Found& b)
    {
        if (a.created != b.created) return a.created < b.created;   // the original before its copies
        return a.rel.compareNatural (b.rel, true) < 0;
    });

    std::set<juce::String> usedIds;
    for (auto& x : found)
    {
        juce::String key;
        const auto idLower = x.data.id.toLowerCase();
        if (x.data.id.isEmpty())
            key = kUserPrefix + "file-" + pathHash (x.rel);              // never rewrite the user's file to add one
        else if (usedIds.count (idLower) > 0)
            key = kUserPrefix + x.data.id + "-" + pathHash (x.rel);      // a copied file: same id, other path
        else
            key = kUserPrefix + x.data.id;
        if (idLower.isNotEmpty()) usedIds.insert (idLower);
        userFileIds[key] = x.data.id;
        userPresets.push_back (infoFromFile (x.data, PresetSource::user, key, x.file));
    }
}

void PresetManager::resolveCategory (PresetInfo& p) const
{
    const auto raw = p.categoryFolder;
    const auto* inst = model != nullptr ? model->find (p.instrumentId) : nullptr;
    p.instrumentAvailable = inst != nullptr;

    // An explicit category wins (shown with the library's display name when it is one of its categories);
    // without one the preset goes with its instrument.
    if (raw.isNotEmpty())
    {
        if (model != nullptr)
            for (auto& c : model->categories)
                if (c.folder.equalsIgnoreCase (raw) || c.display.equalsIgnoreCase (raw))
                {
                    p.categoryFolder = c.folder;
                    p.categoryDisplay = c.display;
                    return;
                }
        p.categoryFolder = p.categoryDisplay = raw;
    }
    else if (inst != nullptr)
    {
        p.categoryFolder = inst->categoryFolder;
        p.categoryDisplay = inst->categoryDisplay;
    }
}

void PresetManager::rebuild()
{
    presets.clear();
    byKey.clear();
    problemList = libraryProblems;
    problemList.addArray (userProblems);

    auto add = [this] (PresetInfo p)
    {
        if (byKey.count (p.key) > 0)
        {
            problemList.add ("duplicate preset key ignored: " + p.key);
            return;
        }
        p.tags = mergeTags (p.tags, data.tagsFor (p.key));
        byKey[p.key] = presets.size();
        presets.push_back (std::move (p));
    };

    if (model != nullptr)
    {
        auto order = model->browseOrder();
        std::vector<bool> listed (model->instruments.size(), false);
        for (int i : order) if (i >= 0 && i < (int) listed.size()) listed[(size_t) i] = true;
        for (size_t i = 0; i < listed.size(); ++i) if (! listed[i]) order.push_back ((int) i);   // not in a category

        for (int i : order)
        {
            if (i < 0 || i >= (int) model->instruments.size()) continue;
            const auto& e = model->instruments[(size_t) i];
            PresetInfo p;
            p.key = kInstPrefix + e.id;
            p.source = PresetSource::instrument;
            p.name = e.displayName.isNotEmpty() ? e.displayName : e.folderName;
            p.instrumentId = e.id;
            p.categoryFolder = e.categoryFolder;
            p.categoryDisplay = e.categoryDisplay;
            p.description = e.description;
            p.tags = e.tags;
            p.instrumentAvailable = true;
            add (std::move (p));
        }
    }
    for (auto p : libraryPresets) { resolveCategory (p); add (std::move (p)); }
    for (auto p : userPresets)    { resolveCategory (p); add (std::move (p)); }
}

const PresetInfo* PresetManager::find (const juce::String& key) const
{
    auto it = byKey.find (key);
    return it != byKey.end() ? &presets[it->second] : nullptr;
}

juce::String PresetManager::keyForFile (const juce::File& file) const
{
    for (auto& p : presets)
        if (p.source != PresetSource::instrument && p.file == file)
            return p.key;
    return {};
}

//==============================================================================
std::vector<const PresetInfo*> PresetManager::query (const Filter& filter) const
{
    std::vector<const PresetInfo*> list;
    switch (filter.view)
    {
        case View::library:
            for (auto& p : presets) if (p.source != PresetSource::user) list.push_back (&p);
            break;
        case View::user:
            for (auto& p : presets) if (p.source == PresetSource::user) list.push_back (&p);
            break;
        case View::favourites:
            for (auto& p : presets) if (data.isFavourite (p.key)) list.push_back (&p);
            break;
        case View::recent:
            for (auto& k : data.recents()) if (auto* p = find (k)) list.push_back (p);
            break;
    }

    juce::StringArray words;
    words.addTokens (foldForSearch (filter.text), " \t\r\n", "");
    words.removeEmptyStrings();
    juce::StringArray wantedTags;
    for (auto& t : filter.tags) if (t.trim().isNotEmpty()) wantedTags.add (t.trim());
    const auto category = filter.category.trim();

    auto matches = [&] (const PresetInfo& p)
    {
        if (category.isNotEmpty() && ! p.categoryDisplay.equalsIgnoreCase (category))
            return false;
        for (auto& t : wantedTags)
            if (! p.tags.contains (t, true))
                return false;
        if (words.isEmpty())
            return true;
        const auto haystack = foldForSearch (p.name + "\n" + p.categoryDisplay + "\n" + p.instrumentId + "\n"
                                             + p.tags.joinIntoString ("\n"));
        for (auto& w : words)
            if (! haystack.contains (w))
                return false;
        return true;
    };
    list.erase (std::remove_if (list.begin(), list.end(), [&] (const PresetInfo* p) { return ! matches (*p); }), list.end());

    if (filter.view != View::recent)
    {
        // Fold each name once, not at every comparison.
        std::vector<std::pair<juce::String, const PresetInfo*>> keyed;
        keyed.reserve (list.size());
        for (auto* p : list) keyed.emplace_back (foldForSearch (p->name), p);
        std::sort (keyed.begin(), keyed.end(), [] (const auto& a, const auto& b)
        {
            const int c = compareNames (a.first, a.second->name, b.first, b.second->name);
            return c != 0 ? c < 0 : a.second->key < b.second->key;   // ties: stable, same order every time
        });
        for (size_t i = 0; i < keyed.size(); ++i) list[i] = keyed[i].second;
    }
    return list;
}

juce::StringArray PresetManager::allTags() const
{
    juce::StringArray all;
    for (auto& p : presets) all.addArray (p.tags);
    all = UserData::cleanTags (all);
    std::vector<juce::String> sorted (all.begin(), all.end());
    std::sort (sorted.begin(), sorted.end(), [] (const juce::String& a, const juce::String& b)
    {
        return compareNames (foldForSearch (a), a, foldForSearch (b), b) < 0;
    });
    return juce::StringArray (sorted.data(), (int) sorted.size());
}

juce::StringArray PresetManager::categories() const
{
    juce::StringArray result, extra;
    if (model != nullptr)
        for (auto& c : model->categories)
            if (c.display.isNotEmpty() && ! result.contains (c.display, true))
                result.add (c.display);
    // Categories that only exist in preset files (instrument not installed...) come after, sorted.
    for (auto& p : presets)
        if (p.categoryDisplay.isNotEmpty() && ! result.contains (p.categoryDisplay, true) && ! extra.contains (p.categoryDisplay, true))
            extra.add (p.categoryDisplay);
    extra.sortNatural();
    result.addArray (extra);
    return result;
}

juce::String PresetManager::relative (const juce::String& currentKey, int delta, const Filter& filter) const
{
    const auto list = query (filter);
    if (list.empty()) return {};
    const int n = (int) list.size();
    int index = -1;
    for (int i = 0; i < n; ++i) if (list[(size_t) i]->key == currentKey) { index = i; break; }
    if (index < 0)
        return list[delta < 0 ? (size_t) (n - 1) : 0]->key;
    const int next = (int) (((juce::int64) index + delta) % n + n) % n;
    return list[(size_t) next]->key;
}

juce::String PresetManager::random (const juce::String& currentKey, const Filter& filter, juce::Random& rng) const
{
    const auto list = query (filter);
    if (list.empty()) return {};
    const int n = (int) list.size();
    int current = -1;
    for (int i = 0; i < n; ++i) if (list[(size_t) i]->key == currentKey) { current = i; break; }
    if (current < 0 || n == 1)
        return list[(size_t) rng.nextInt (n)]->key;
    // Draw among the n - 1 others: uniform and never the current one.
    int pick = rng.nextInt (n - 1);
    if (pick >= current) ++pick;
    return list[(size_t) pick]->key;
}

//==============================================================================
bool PresetManager::isFavourite (const juce::String& key) const { return data.isFavourite (key); }

void PresetManager::setFavourite (const juce::String& key, bool shouldBe)
{
    data.setFavourite (key, shouldBe);
    sendChangeMessage();
}

void PresetManager::pushRecent (const juce::String& key)
{
    data.pushRecent (key);
    sendChangeMessage();
}

juce::StringArray PresetManager::recents() const { return data.recents(); }
juce::StringArray PresetManager::userTags (const juce::String& key) const { return data.tagsFor (key); }

void PresetManager::setUserTags (const juce::String& key, const juce::StringArray& newTags)
{
    data.setTags (key, newTags);
    rebuild();   // the merged tags of the preset change
    sendChangeMessage();
}

//==============================================================================
bool PresetManager::load (const juce::String& key, PresetData& out, juce::String& err) const
{
    const auto* p = find (key);
    if (p == nullptr)
    {
        err = swell::tr ("unknown preset: ", "preset inconnu : ", "preset desconocido: ") + key;
        return false;
    }
    if (p->source == PresetSource::user)
        return presetio::read (p->file, out, err);
    if (p->source == PresetSource::library)
    {
        if (! presetio::read (p->file, out, err)) return false;
        out.instrumentId = p->instrumentId;   // resolved against the preset's own library (scanLibraryPresets)
        return true;
    }

    const auto* e = model != nullptr ? model->find (p->instrumentId) : nullptr;
    if (e == nullptr)
    {
        err = swell::tr ("instrument not found: ", "instrument introuvable : ", "instrumento no encontrado: ") + p->instrumentId;
        return false;
    }
    PresetData d;
    d.name = p->name;
    d.instrumentId = e->id;
    d.instrumentFolder = e->id;
    if (e->rootIndex >= 0 && e->rootIndex < (int) model->roots.size())
    {
        const auto prefix = model->roots[(size_t) e->rootIndex].idPrefix();
        if (prefix.isNotEmpty() && d.instrumentFolder.startsWith (prefix))
            d.instrumentFolder = d.instrumentFolder.substring (prefix.length());
    }
    d.category = e->categoryFolder;
    d.description = e->description;
    d.tags = e->tags;
    // Sample snapshot, so a preset saved from here can report missing samples later.
    for (auto& s : e->samples)
        d.mapping.push_back ({ s.relativePath, s.rootNote, s.velocity, s.roundRobin, s.isRelease });
    out = std::move (d);
    err.clear();
    return true;
}

juce::String PresetManager::fail (const juce::String& message)
{
    error = message;
    return {};
}

const PresetInfo* PresetManager::findUser (const juce::String& key)
{
    const auto* p = find (key);
    return p != nullptr && p->source == PresetSource::user ? p : nullptr;
}

juce::File PresetManager::uniqueUserFile (const juce::String& presetName, const juce::File& currentFile) const
{
    const auto folder = userPresetFolder();
    const auto base = presetio::safeFileName (presetName);
    for (int n = 1;; ++n)
    {
        const auto candidate = folder.getChildFile (n == 1 ? base + presetio::kExtension
                                                           : base + " " + juce::String (n) + presetio::kExtension);
        // The preset's own file is free for it (File == follows the file system's case rules).
        if ((currentFile != juce::File() && candidate == currentFile) || ! candidate.exists())
            return candidate;
    }
}

juce::String PresetManager::saveNew (PresetData d)
{
    error.clear();
    const auto now = juce::Time::getCurrentTime();
    d.formatVersion = PresetData::kFormatVersion;
    d.id = juce::Uuid().toDashedString();
    d.createdAt = d.modifiedAt = now;
    d.generator = generator();
    d.name = d.name.trim();
    if (d.name.isEmpty()) d.name = "Preset";

    const auto file = uniqueUserFile (d.name, {});
    if (! presetio::write (file, d))
        return fail (swell::tr ("could not write ", "impossible d'écrire ", "no se pudo escribir ") + file.getFullPathName());
    rescanUserPresets();
    const auto key = kUserPrefix + d.id;
    return find (key) != nullptr ? key : fail (swell::tr ("the saved preset could not be read back: ", "le preset enregistré n'a pas pu être relu : ", "no se pudo volver a leer el preset guardado: ") + file.getFullPathName());
}

juce::String PresetManager::storeUserPreset (const PresetInfo& info, PresetData d)
{
    const auto oldKey = info.key;
    const auto oldFile = info.file;
    PresetData existing;
    juce::String err;
    if (! presetio::read (oldFile, existing, err))
    {
        rescanUserPresets();
        return fail (err);
    }
    // A preset written by a newer version could lose what this version does not understand: Save As only.
    if (existing.formatVersion > PresetData::kFormatVersion)
        return fail (oldFile.getFileName() + swell::tr (" was written by a newer version of Swell Keys (format ", " a été écrit par une version plus récente de Swell Keys (format ", " fue escrito por una versión más reciente de Swell Keys (formato ")
                     + juce::String (existing.formatVersion) + swell::tr ("): use Save As", ") : utilise Enregistrer sous", "): usa Guardar como"));

    // Keys are "user:" + the file's UUID. A file without one, or one sharing it with a copy, gets its own UUID now
    // (rewriting changes the file dates that decide which copy owns the shared key, so it must not stay shared).
    auto id = existing.id;
    bool shared = false;
    for (auto& [key, otherId] : userFileIds)
        shared |= key != oldKey && otherId.isNotEmpty() && otherId.equalsIgnoreCase (id);
    if (id.isEmpty() || shared || oldKey != kUserPrefix + id)
        id = juce::Uuid().toDashedString();

    d.formatVersion = PresetData::kFormatVersion;
    d.id = id;
    d.createdAt = existing.createdAt != juce::Time() ? existing.createdAt : juce::Time::getCurrentTime();
    d.modifiedAt = juce::Time::getCurrentTime();
    d.generator = generator();
    d.name = d.name.trim();
    if (d.name.isEmpty()) d.name = existing.name.isNotEmpty() ? existing.name : oldFile.getFileNameWithoutExtension();
    for (auto& nv : existing.unknownSections)
        if (! d.unknownSections.contains (nv.name))
            d.unknownSections.set (nv.name, nv.value);

    auto target = oldFile;
    if (d.name != existing.name)
        target = uniqueUserFile (d.name, oldFile);
    const bool sameFile = target == oldFile;   // case-insensitive on macOS / Windows

    if (! presetio::write (sameFile ? oldFile : target, d))
        return fail (swell::tr ("could not write ", "impossible d'écrire ", "no se pudo escribir ") + target.getFullPathName());

    if (! sameFile)
        oldFile.deleteFile();
    else if (target.getFullPathName() != oldFile.getFullPathName())
    {
        // Only the case of the name changed: rename through a temporary name, or the file system keeps the old case.
        const auto tmp = oldFile.getSiblingFile ("." + juce::Uuid().toString() + ".tmp");
        if (oldFile.moveFileTo (tmp) && ! tmp.moveFileTo (target))
            tmp.moveFileTo (oldFile);
    }

    // The rescan sees the file at its new place with its key and moves favourites, recents and tags to it.
    for (auto& p : userPresets)
        if (p.key == oldKey) p.file = target;
    const auto newKey = kUserPrefix + id;
    rescanUserPresets();
    return find (newKey) != nullptr ? newKey : fail (swell::tr ("the saved preset could not be read back: ", "le preset enregistré n'a pas pu être relu : ", "no se pudo volver a leer el preset guardado: ") + target.getFullPathName());
}

juce::String PresetManager::overwrite (const juce::String& userKey, PresetData d)
{
    error.clear();
    const auto* p = findUser (userKey);
    if (p == nullptr) return fail (swell::tr ("not a user preset: ", "ce n'est pas un preset utilisateur : ", "no es un preset de usuario: ") + userKey);
    const auto info = *p;   // rebuild() invalidates 'p'
    return storeUserPreset (info, std::move (d));
}

bool PresetManager::rename (const juce::String& userKey, const juce::String& newName, juce::String* newKey)
{
    if (newKey != nullptr) newKey->clear();
    error.clear();
    const auto* p = findUser (userKey);
    if (p == nullptr) { fail (swell::tr ("not a user preset: ", "ce n'est pas un preset utilisateur : ", "no es un preset de usuario: ") + userKey); return false; }
    if (newName.trim().isEmpty()) { fail (swell::tr ("a preset name cannot be empty", "le nom d'un preset ne peut pas être vide", "el nombre de un preset no puede estar vacío")); return false; }
    const auto info = *p;
    PresetData d;
    juce::String err;
    if (! presetio::read (info.file, d, err)) { fail (err); return false; }
    d.name = newName.trim();
    const auto key = storeUserPreset (info, std::move (d));
    if (newKey != nullptr) *newKey = key;
    return key.isNotEmpty();
}

bool PresetManager::remove (const juce::String& userKey)
{
    error.clear();
    const auto* p = findUser (userKey);
    if (p == nullptr) { fail (swell::tr ("not a user preset: ", "ce n'est pas un preset utilisateur : ", "no es un preset de usuario: ") + userKey); return false; }
    const auto file = p->file;
    if (! (moveToTrash && file.moveToTrash()) && file.exists())
        file.deleteFile();   // no trash on this volume (or tests)
    if (file.exists())
        { fail (swell::tr ("could not delete ", "impossible de supprimer ", "no se pudo eliminar ") + file.getFullPathName()); return false; }
    data.forgetKey (userKey);
    rescanUserPresets();
    return true;
}

juce::String PresetManager::importFile (const juce::File& source)
{
    error.clear();
    PresetData d;
    juce::String err;
    if (! presetio::read (source, d, err))
        return fail (err);
    if (! userScanned) scanUserPresets();

    bool idTaken = d.id.isEmpty();
    for (auto& [key, id] : userFileIds)
        if (id.isNotEmpty() && id.equalsIgnoreCase (d.id)) idTaken = true;

    const auto text = source.loadFileAsString();
    const auto target = uniqueUserFile (d.name.trim().isNotEmpty() ? d.name : source.getFileNameWithoutExtension(), {});
    juce::String key;
    bool ok = false;
    if (idTaken)
    {
        // Change only the id in the copy: the rest of the file (newer sections, version) stays as it was.
        juce::var raw;
        juce::JSON::parse (text, raw);
        const auto id = juce::Uuid().toDashedString();
        raw.getDynamicObject()->setProperty ("id", id);
        ok = presetio::writeAtomically (target, juce::JSON::toString (raw));
        key = kUserPrefix + id;
    }
    else
    {
        ok = presetio::writeAtomically (target, text);
        key = kUserPrefix + d.id;
    }
    if (! ok) return fail (swell::tr ("could not write ", "impossible d'écrire ", "no se pudo escribir ") + target.getFullPathName());
    rescanUserPresets();
    return find (key) != nullptr ? key : fail (swell::tr ("the imported preset could not be read back: ", "le preset importé n'a pas pu être relu : ", "no se pudo volver a leer el preset importado: ") + target.getFullPathName());
}
}
