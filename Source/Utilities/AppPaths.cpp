#include "AppPaths.h"
#include <filesystem>
#include "SwellLang.h"

namespace swellkeys::paths
{
namespace
{
juce::CriticalSection& settingsLock() { static juce::CriticalSection l; return l; }
juce::File& overrideRoot() { static juce::File f; return f; }
juce::File& overrideSupport() { static juce::File f; return f; }


// Resolves symbolic links and "..", so /tmp/x and /private/tmp/x, or a link to a library, compare as the same
// folder. Works for folders that do not exist (any more): the existing part of the path is resolved.
juce::File canonical (const juce::File& f)
{
    std::error_code ec;
    const auto p = std::filesystem::weakly_canonical (std::filesystem::u8path (f.getFullPathName().toStdString()), ec);
    if (ec) return f;
    auto s = juce::String::fromUTF8 (p.u8string().c_str());
    while (s.length() > 1 && s.endsWithChar ('/')) s = s.dropLastCharacters (1);
    return juce::File (s);
}

std::vector<LibraryRootSetting> extrasFrom (const juce::var& settings)
{
    std::vector<LibraryRootSetting> out;
    juce::StringArray seen;
    if (auto* arr = settings.getProperty ("extraLibraryRoots", {}).getArray())
        for (auto& v : *arr)
        {
            // A hand-edited or corrupted file: malformed entries are skipped, never fatal.
            const auto path = v.getProperty ("path", {}).toString();
            const auto label = v.getProperty ("label", {}).toString();
            if (! v.isObject() || label.isEmpty() || label.containsChar ('/') || ! juce::File::isAbsolutePath (path)
                || seen.contains (label, true))
                continue;
            seen.add (label);
            out.push_back ({ juce::File (path), label });
        }
    return out;
}

juce::var extrasToVar (const std::vector<LibraryRootSetting>& extras)
{
    juce::Array<juce::var> arr;
    for (auto& e : extras)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("path", e.folder.getFullPathName());
        o->setProperty ("label", e.label);
        arr.add (o);
    }
    return arr;
}

juce::String describe (const LibraryRootSetting& r)
{
    return r.label.isEmpty() ? swell::tr ("the main library", "la bibliothèque principale", "la biblioteca principal") : swell::tr ("\"", "« ", "«") + r.label + swell::tr ("\"", " »", "»");
}

// Empty if 'folder' can become a library next to 'others', else the reason (English, shown as is in the UI).
juce::String checkFolder (const juce::File& folder, const std::vector<LibraryRootSetting>& others)
{
    if (! folder.isDirectory()) return swell::tr ("This folder cannot be found or is not a folder.", "Ce dossier est introuvable ou n'est pas un dossier.", "Esta carpeta no se encuentra o no es una carpeta.");
    const auto f = canonical (folder);
    for (auto& o : others)
    {
        if (o.folder == juce::File()) continue;   // main library not chosen yet
        const auto g = canonical (o.folder);
        if (f == g) return swell::tr ("This folder is already in the library.", "Ce dossier est déjà dans la bibliothèque.", "Esta carpeta ya está en la biblioteca.");
        if (f.isAChildOf (g)) return swell::tr ("This folder is already in the library: it is inside ", "Ce dossier est déjà dans la bibliothèque : il est dans ", "Esta carpeta ya está en la biblioteca: está dentro de ") + describe (o) + ".";
        if (g.isAChildOf (f)) return swell::tr ("This folder already contains ", "Ce dossier contient déjà ", "Esta carpeta ya contiene ") + describe (o)
                                     + swell::tr (": choose a folder that does not contain another library.", " : choisis un dossier qui ne contient pas d'autre bibliothèque.", ": elige una carpeta que no contenga otra biblioteca.");
    }
    return {};
}
}

juce::File supportFolder()
{
    if (overrideSupport() != juce::File()) { overrideSupport().createDirectory(); return overrideSupport(); }
    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("Application Support").getChildFile ("Swell Audio").getChildFile ("Swell Keys");
   #if ! JUCE_MAC
    dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Swell Audio").getChildFile ("Swell Keys");
   #endif
    dir.createDirectory();
    return dir;
}

juce::File settingsFile()   { return supportFolder().getChildFile ("Settings.json"); }
juce::File indexCacheFile() { return supportFolder().getChildFile ("LibraryIndex.json"); }

juce::File indexCacheFile (const juce::String& label)
{
    if (label.isEmpty()) return indexCacheFile();
    // FNV-1a 64: defined here, so the name never depends on a library's hash implementation or on the run.
    juce::uint64 h = 14695981039346656037ull;
    for (auto p = label.toRawUTF8(); *p != 0; ++p) { h ^= (juce::uint8) *p; h *= 1099511628211ull; }
    return supportFolder().getChildFile ("LibraryIndex-" + juce::String::toHexString ((juce::int64) h).paddedLeft ('0', 16) + ".json");
}

juce::var loadSettings()
{
    const juce::ScopedLock sl (settingsLock());
    auto parsed = juce::JSON::parse (settingsFile());
    if (! parsed.isObject())
        parsed = juce::var (new juce::DynamicObject());
    return parsed;
}

bool saveSettings (const juce::var& settings)
{
    const juce::ScopedLock sl (settingsLock());
    auto tmp = settingsFile().getSiblingFile ("Settings.json." + juce::String::toHexString (juce::Random().nextInt64()) + ".tmp");
    if (! tmp.replaceWithText (juce::JSON::toString (settings)))
        return false;
    if (tmp.replaceFileIn (settingsFile())) return true;   // atomic where the file system allows it
    tmp.deleteFile();
    return false;
}

bool updateSettings (const std::function<void (juce::DynamicObject&)>& change)
{
    const juce::ScopedLock sl (settingsLock());   // recursive: loadSettings / saveSettings take it again
    auto s = loadSettings();
    auto* o = s.getDynamicObject();
    if (o == nullptr) return false;
    change (*o);
    return saveSettings (s);
}

juce::Array<juce::File> defaultLibraryLocations()
{
    const auto music = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    return { music.getChildFile ("Swell Audio").getChildFile ("Swell Keys Library"),
             juce::File ("/Users/Shared/Swell Audio/Swell Keys Library"),
             supportFolder().getChildFile ("Library") };
}

juce::File libraryRoot()
{
    {
        const juce::ScopedLock sl (settingsLock());
        if (overrideRoot() != juce::File())
            return overrideRoot();
    }
    const auto chosen = loadSettings().getProperty ("libraryRoot", {}).toString();
    if (chosen.isNotEmpty() && juce::File::isAbsolutePath (chosen))
        return juce::File (chosen);   // may be missing (disk unplugged): the UI then offers Relocate
    for (auto& f : defaultLibraryLocations())
        if (f.isDirectory())
            return f;
    return {};
}

void setLibraryRoot (const juce::File& root)
{
    updateSettings ([&] (juce::DynamicObject& o) { o.setProperty ("libraryRoot", root.getFullPathName()); });
}

void setSupportFolderOverride (const juce::File& folder) { overrideSupport() = folder; }

void setLibraryRootOverride (const juce::File& root)
{
    const juce::ScopedLock sl (settingsLock());
    overrideRoot() = root;
}

juce::File libraryRootOverride()
{
    const juce::ScopedLock sl (settingsLock());
    return overrideRoot();
}

std::vector<LibraryRootSetting> libraryRoots()
{
    const juce::ScopedLock sl (settingsLock());
    std::vector<LibraryRootSetting> roots { { libraryRoot(), {} } };
    for (auto& e : extrasFrom (loadSettings())) roots.push_back (e);
    return roots;
}

juce::String addExtraLibraryRoot (const juce::File& folder, juce::String& error)
{
    const juce::ScopedLock sl (settingsLock());   // the check and the write are one step for every thread
    const auto roots = libraryRoots();
    error = checkFolder (folder, roots);
    if (error.isNotEmpty()) return {};

    // Label = folder name, unique (ids are "+label/..."), without '/' (the id separator).
    auto base = folder.getFileName().replaceCharacter ('/', '-').trim();
    if (base.isEmpty()) base = "Library";
    auto label = base;
    auto taken = [&] (const juce::String& l) { for (auto& r : roots) if (r.label.equalsIgnoreCase (l)) return true; return false; };
    for (int n = 2; taken (label); ++n) label = base + " " + juce::String (n);

    auto extras = extrasFrom (loadSettings());
    extras.push_back ({ folder, label });
    if (! updateSettings ([&] (juce::DynamicObject& o) { o.setProperty ("extraLibraryRoots", extrasToVar (extras)); }))
    {
        error = swell::tr ("The settings could not be saved (Settings.json).", "Les réglages n'ont pas pu être enregistrés (Settings.json).", "No se pudieron guardar los ajustes (Settings.json).");
        return {};
    }
    return label;
}

bool removeExtraLibraryRoot (const juce::String& label)
{
    const juce::ScopedLock sl (settingsLock());
    auto extras = extrasFrom (loadSettings());
    const auto before = extras.size();
    extras.erase (std::remove_if (extras.begin(), extras.end(), [&] (auto& e) { return e.label == label; }), extras.end());
    if (label.isEmpty() || extras.size() == before) return false;
    return updateSettings ([&] (juce::DynamicObject& o) { o.setProperty ("extraLibraryRoots", extrasToVar (extras)); });
}

bool relocateLibraryRoot (const juce::String& label, const juce::File& folder, juce::String& error)
{
    const juce::ScopedLock sl (settingsLock());
    auto roots = libraryRoots();
    auto self = std::find_if (roots.begin(), roots.end(), [&] (auto& r) { return r.label == label; });
    if (self == roots.end()) { error = swell::tr ("Unknown library: ", "Bibliothèque inconnue : ", "Biblioteca desconocida: ") + label; return false; }
    roots.erase (self);
    error = checkFolder (folder, roots);
    if (error.isNotEmpty()) return false;

    bool ok;
    if (label.isEmpty())
        ok = updateSettings ([&] (juce::DynamicObject& o) { o.setProperty ("libraryRoot", folder.getFullPathName()); });
    else
    {
        auto extras = extrasFrom (loadSettings());
        for (auto& e : extras) if (e.label == label) e.folder = folder;
        ok = updateSettings ([&] (juce::DynamicObject& o) { o.setProperty ("extraLibraryRoots", extrasToVar (extras)); });
    }
    if (! ok) error = swell::tr ("The settings could not be saved (Settings.json).", "Les réglages n'ont pas pu être enregistrés (Settings.json).", "No se pudieron guardar los ajustes (Settings.json).");
    return ok;
}
}
