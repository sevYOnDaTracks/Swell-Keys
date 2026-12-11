#pragma once
#include <juce_core/juce_core.h>

namespace swellkeys
{
// Favourites, recents and user tags, in UserData.json (support folder). Every change re-reads the file first and
// writes it atomically, so instances in other hosts do not lose each other's changes.
class UserData
{
public:
    static constexpr int kFormatVersion = 1;
    static constexpr int kMaxRecents = 30;

    explicit UserData (juce::File file = {});     // empty = support folder / UserData.json
    void setFile (const juce::File&);              // tests
    void reload();                                 // re-reads the file (getters use the last read / written state)
    juce::File getFile() const { return location(); }
    // Trimmed, without empty entries, unique ignoring case (the first spelling wins).
    static juce::StringArray cleanTags (const juce::StringArray&);

    bool isFavourite (const juce::String& key) const;
    void setFavourite (const juce::String& key, bool);
    juce::StringArray favourites() const;

    void pushRecent (const juce::String& key);     // most recent first, unique, at most kMaxRecents
    juce::StringArray recents() const;

    juce::StringArray tagsFor (const juce::String& key) const;
    void setTags (const juce::String& key, const juce::StringArray&);   // empty removes the entry

    // A user preset was renamed / deleted: favourites, recents and tags follow.
    void renameKey (const juce::String& from, const juce::String& to);
    void forgetKey (const juce::String& key);

private:
    template <typename Fn> void modify (Fn&&);     // reload, apply, save
    bool loadFromDisk();                           // true when the file exists but cannot be read (corrupt)
    void readFrom (const juce::var&);
    juce::var toVar() const;
    juce::File location() const;                   // 'file', or the default one in the support folder
    juce::File file;
    juce::NamedValueSet extra;                     // top-level keys of a newer version, written back untouched
    juce::StringArray favs, recent;
    std::map<juce::String, juce::StringArray> tags;
};
}
