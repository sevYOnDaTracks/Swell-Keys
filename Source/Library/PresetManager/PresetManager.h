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
    const std::shared_ptr<const LibraryModel>& libraryModel() const noexcept { return model; }   // last one given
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
    // existing user preset (same UUID). Both return an empty key on failure. A file with no id of its own (none, or
    // shared with a copy) gets a new UUID when it is overwritten or renamed: overwrite returns the new key,
    // keyForFile() finds it after rename(); favourites, recents and tags follow. Presets written by a newer format
    // version are never overwritten or renamed (Save As only).
    juce::String saveNew (PresetData);
    juce::String overwrite (const juce::String& userKey, PresetData);
    // 'newKey' (optional) receives the key of the renamed preset (a new one when its file had no id of its own).
    bool rename (const juce::String& userKey, const juce::String& newName, juce::String* newKey = nullptr);
    bool remove (const juce::String& userKey);          // deletes the user preset file (moved to the trash)
    juce::String importFile (const juce::File& skpreset); // copies a preset file into the user folder, returns key

    UserData& userData() noexcept { return data; }

    // Preset files that could not be read (skipped), one human readable line each.
    const juce::StringArray& problems() const noexcept { return problemList; }
    // Why the last saveNew / overwrite / rename / remove / importFile failed (empty after a success).
    const juce::String& lastError() const noexcept { return error; }
    // Key of the library or user preset stored in this file (empty if none). A user preset whose file had no usable
    // id gets a new UUID (so a new key) the first time it is overwritten or renamed: this finds it again.
    juce::String keyForFile (const juce::File&) const;

    // User preset keys can move from one file to another: a file that shared its id with a copy gets a new UUID when
    // it is rewritten, and the copy then takes the plain key; a deleted original hands its key to its copy. Every
    // rescan that moves keys logs the moves (old key -> new key, "" when the file is gone) under a new generation.
    // Whoever holds a key (each processor's current preset) follows its FILE with followKey().
    juce::uint64 keyGeneration() const noexcept { return generation; }
    // What 'key' became after the moves logged since 'sinceGeneration' ("" = its file is gone).
    juce::String followKey (const juce::String& key, juce::uint64 sinceGeneration) const;

    // Tests: delete removed presets directly; true (default) moves them to the trash, as the user expects.
    void setMoveToTrash (bool shouldMove) noexcept { moveToTrash = shouldMove; }

    // Lower case, accents removed ("Électrique" -> "electrique"): what search and sorting compare.
    static juce::String foldForSearch (const juce::String&);

private:
    void rebuild();
    void scanLibraryPresets();
    void scanUserPresets();
    PresetInfo infoFromFile (const PresetData&, PresetSource, const juce::String& key, const juce::File&) const;
    void resolveCategory (PresetInfo&) const;
    juce::File uniqueUserFile (const juce::String& presetName, const juce::File& currentFile) const;
    juce::String storeUserPreset (const PresetInfo&, PresetData);
    juce::String fail (const juce::String& message);
    const PresetInfo* findUser (const juce::String& key);
    std::shared_ptr<const LibraryModel> model;
    std::vector<PresetInfo> presets;
    std::map<juce::String, size_t> byKey;
    std::vector<PresetInfo> userPresets, libraryPresets;   // parsed files, merged by rebuild()
    juce::File userFolderOverride;
    UserData data;
    std::map<juce::String, juce::String> userFileIds;     // user key -> id stored in its file ("" when none)
    juce::StringArray libraryProblems, userProblems, problemList;
    juce::String error;
    struct KeyMove { juce::uint64 generation; juce::String from, to; };
    std::vector<KeyMove> keyMoves;                        // oldest first, bounded
    juce::uint64 generation = 0;
    bool userScanned = false;
    bool moveToTrash = true;
};
}
