#include "UserData.h"
#include "Preset.h"
#include "../../Utilities/AppPaths.h"

namespace swellkeys
{
namespace
{
// Serialises the read-modify-write cycles of every UserData of this process (several plug-in instances).
// The inter-process lock does the same between hosts; on POSIX it does not exclude threads of one process.
juce::CriticalSection& processLock() { static juce::CriticalSection l; return l; }

juce::StringArray uniqueKeys (const juce::var& v, int maxCount)
{
    juce::StringArray out;
    if (auto* arr = v.getArray())
        for (auto& k : *arr)
            if (k.isString() && k.toString().isNotEmpty() && ! out.contains (k.toString()) && out.size() < maxCount)
                out.add (k.toString());
    return out;
}

juce::Array<juce::var> toArray (const juce::StringArray& a)
{
    juce::Array<juce::var> out;
    for (auto& s : a) out.add (s);
    return out;
}
}

UserData::UserData (juce::File f) : file (std::move (f)) { reload(); }

void UserData::setFile (const juce::File& f)
{
    file = f;
    reload();
}

juce::File UserData::location() const
{
    return file != juce::File() ? file : paths::supportFolder().getChildFile ("UserData.json");
}

juce::StringArray UserData::cleanTags (const juce::StringArray& in)
{
    juce::StringArray out;
    for (auto& t : in)
    {
        auto s = t.trim();
        if (s.isNotEmpty() && ! out.contains (s, true))
            out.add (s);
    }
    return out;
}

void UserData::reload()
{
    const juce::ScopedLock sl (processLock());
    loadFromDisk();
}

bool UserData::loadFromDisk()
{
    const auto f = location();
    if (! f.existsAsFile())
    {
        readFrom ({});
        return false;
    }
    juce::var parsed;
    const bool ok = juce::JSON::parse (f.loadFileAsString(), parsed).wasOk() && parsed.isObject();
    // A corrupt file must not crash nor block the plug-in: start empty, the file stays until the next save.
    readFrom (ok ? parsed : juce::var());
    return ! ok;
}

void UserData::readFrom (const juce::var& v)
{
    favs = uniqueKeys (v["favourites"], std::numeric_limits<int>::max());
    recent = uniqueKeys (v["recents"], kMaxRecents);
    tags.clear();
    extra.clear();
    if (auto* t = v["tags"].getDynamicObject())
        for (auto& nv : t->getProperties())
        {
            juce::StringArray list;
            if (auto* arr = nv.value.getArray())
                for (auto& s : *arr)
                    if (s.isString()) list.add (s.toString());
            list = cleanTags (list);
            if (nv.name.toString().isNotEmpty() && ! list.isEmpty())
                tags[nv.name.toString()] = list;
        }
    if (auto* obj = v.getDynamicObject())
        for (auto& nv : obj->getProperties())
            if (! juce::StringArray { "formatVersion", "favourites", "recents", "tags" }.contains (nv.name.toString()))
                extra.set (nv.name, nv.value);
}

juce::var UserData::toVar() const
{
    auto* obj = new juce::DynamicObject();
    juce::var result (obj);
    obj->setProperty ("formatVersion", kFormatVersion);
    obj->setProperty ("favourites", toArray (favs));
    obj->setProperty ("recents", toArray (recent));
    auto* t = new juce::DynamicObject();
    for (auto& [key, list] : tags)
        t->setProperty (key, toArray (list));
    obj->setProperty ("tags", juce::var (t));
    for (auto& nv : extra)
        obj->setProperty (nv.name, nv.value);
    return result;
}

template <typename Fn>
void UserData::modify (Fn&& apply)
{
    const juce::ScopedLock sl (processLock());
    const auto f = location();
    juce::InterProcessLock hostLock ("SwellKeys-UserData-" + juce::String::toHexString (f.getFullPathName().hashCode64()));
    const bool locked = hostLock.enter (3000);   // never block forever on a stale lock: best effort after that

    // Re-read first: another instance (or another host) may have changed the file since we last read it.
    const bool wasCorrupt = loadFromDisk();
    apply();
    if (wasCorrupt)
        f.copyFileTo (f.getSiblingFile (f.getFileName() + ".corrupt"));   // keep what we could not read
    presetio::writeAtomically (f, juce::JSON::toString (toVar()));

    if (locked)
        hostLock.exit();
}

bool UserData::isFavourite (const juce::String& key) const { return favs.contains (key); }
juce::StringArray UserData::favourites() const { return favs; }
juce::StringArray UserData::recents() const { return recent; }

void UserData::setFavourite (const juce::String& key, bool shouldBe)
{
    if (key.isEmpty()) return;
    modify ([&]
    {
        if (shouldBe) favs.addIfNotAlreadyThere (key);
        else          favs.removeString (key);
    });
}

void UserData::pushRecent (const juce::String& key)
{
    if (key.isEmpty()) return;
    modify ([&]
    {
        recent.removeString (key);
        recent.insert (0, key);
        while (recent.size() > kMaxRecents)
            recent.remove (recent.size() - 1);
    });
}

juce::StringArray UserData::tagsFor (const juce::String& key) const
{
    auto it = tags.find (key);
    return it != tags.end() ? it->second : juce::StringArray();
}

void UserData::setTags (const juce::String& key, const juce::StringArray& newTags)
{
    if (key.isEmpty()) return;
    const auto clean = cleanTags (newTags);
    modify ([&]
    {
        if (clean.isEmpty()) tags.erase (key);
        else                 tags[key] = clean;
    });
}

void UserData::renameKey (const juce::String& from, const juce::String& to)
{
    if (from.isEmpty() || to.isEmpty() || from == to) return;
    modify ([&]
    {
        const int fav = favs.indexOf (from);
        if (fav >= 0)
        {
            if (favs.contains (to)) favs.remove (fav);
            else                    favs.set (fav, to);
        }
        const int rec = recent.indexOf (from);
        if (rec >= 0)
        {
            recent.removeString (to);   // the renamed entry keeps the position of 'from'
            recent.set (recent.indexOf (from), to);
        }
        auto it = tags.find (from);
        if (it != tags.end())
        {
            auto merged = tags[to];
            merged.addArray (it->second);
            tags.erase (from);
            tags[to] = cleanTags (merged);
        }
    });
}

void UserData::forgetKey (const juce::String& key)
{
    if (key.isEmpty()) return;
    modify ([&]
    {
        favs.removeString (key);
        recent.removeString (key);
        tags.erase (key);
    });
}
}
