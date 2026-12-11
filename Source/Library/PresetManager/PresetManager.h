#pragma once
#include "Preset.h"
#include "UserData.h"
#include "../LibraryScanner/LibraryModel.h"
#include <juce_events/juce_events.h>
#include <memory>

namespace swellkeys
{
enum class PresetSource { instrument, library, user };

// One entry of the preset browser.
struct PresetInfo
{
    juce::String key;                // "inst:<instrumentId>", "lib:<root id>/<relative path>", "user:<uuid>"
    PresetSource source = PresetSource::instrument;
    juce::String name;
    juce::String instrumentId;
    juce::String categoryFolder, categoryDisplay;
    juce::String description, illustration;
    juce::StringArray tags;          // tags of the preset / metadata, plus the user's own tags (merged, unique)
    juce::File file;                 // library or user preset file (empty for instrument presets)
    bool instrumentAvailable = true; // false when the instrument is not in the scanned libraries
};

// The preset list of the whole plug-in. One per process (juce::SharedResourcePointer), message thread only.
// Built from the scanned library (one preset per instrument + *.skpreset shipped in the libraries) and the
// user preset folder. Sends a change message whenever the list, the favourites, the recents or the tags change.
class PresetManager : public juce::ChangeBroadcaster
{
public:
    PresetManager();

    void setLibraryModel (std::shared_ptr<const LibraryModel>);   // rebuilds the list
    void rescanUserPresets();
    juce::File userPresetFolder() const;
    // Tests: keep user presets elsewhere. Empty = default (~/Music/Swell Audio/Swell Keys/User Presets).
    void setUserPresetFolderOverride (const juce::File&);

    const std::vector<PresetInfo>& all() const noexcept { return presets; }
    const PresetInfo* find (const juce::String& key) const;
    int count() const noexcept { return (int) presets.size(); }

    enum class View { library, favourites, recent, user };
    struct Filter
    {
        View view = View::library;
        juce::String text;             // instant search: every word must appear in name, category, instrument or tags
        juce::String category;         // category display name, empty = all
        juce::StringArray tags;        // every tag must be present (case insensitive), empty = all
    };
    // Sorted alphabetically by name (case and accent insensitive); recent view: most recent first.
    std::vector<const PresetInfo*> query (const Filter&) const;
    juce::StringArray allTags() const;         // sorted, unique
    juce::StringArray categories() const;      // category display names in library order

    // Previous / next inside the filtered list, wrapping. Unknown current key: first (delta > 0) or last.
    juce::String relative (const juce::String& currentKey, int delta, const Filter&) const;
    // A random preset of the filtered list, different from the current one when the list has more than one.
    juce::String random (const juce::String& currentKey, const Filter&, juce::Random&) const;

    // Favourites, recents, user tags (persisted in UserData.json, shared by every instance and every host).
    bool isFavourite (const juce::String& key) const;
    void setFavourite (const juce::String& key, bool);
    void pushRecent (const juce::String& key);
    juce::StringArray recents() const;
    juce::StringArray userTags (const juce::String& key) const;
    void setUserTags (const juce::String& key, const juce::StringArray&);

    // Reads a preset. Instrument presets give the instrument with an empty parameter map (= defaults).
    bool load (const juce::String& key, PresetData& out, juce::String& error) const;

    // User presets. saveNew writes a new file (new UUID) and returns its key; overwrite replaces the file of an
    // existing user preset (same UUID). Both return an empty key on failure.
    juce::String saveNew (PresetData);
    juce::String overwrite (const juce::String& userKey, PresetData);
    bool rename (const juce::String& userKey, const juce::String& newName);
    bool remove (const juce::String& userKey);          // deletes the user preset file (moved to the trash)
    juce::String importFile (const juce::File& skpreset); // copies a preset file into the user folder, returns key

    UserData& userData() noexcept { return data; }

private:
    void rebuild();
    std::shared_ptr<const LibraryModel> model;
    std::vector<PresetInfo> presets;
    std::map<juce::String, size_t> byKey;
    std::vector<PresetInfo> userPresets, libraryPresets;   // parsed files, merged by rebuild()
    juce::File userFolderOverride;
    UserData data;
};
}
