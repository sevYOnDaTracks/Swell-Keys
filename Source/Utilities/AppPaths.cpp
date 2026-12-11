#include "AppPaths.h"

namespace swellkeys::paths
{
namespace
{
juce::CriticalSection& settingsLock() { static juce::CriticalSection l; return l; }
juce::File& overrideRoot() { static juce::File f; return f; }
juce::File& overrideSupport() { static juce::File f; return f; }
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
    auto s = loadSettings();
    if (auto* o = s.getDynamicObject())
        o->setProperty ("libraryRoot", root.getFullPathName());
    saveSettings (s);
}

void setSupportFolderOverride (const juce::File& folder) { overrideSupport() = folder; }

void setLibraryRootOverride (const juce::File& root)
{
    const juce::ScopedLock sl (settingsLock());
    overrideRoot() = root;
}
}
