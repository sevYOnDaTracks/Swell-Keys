#pragma once
#include <juce_core/juce_core.h>
#include <map>

namespace swellkeys
{
// One preset as stored in a .skpreset file (versioned JSON, see Documentation/PHASE3_DESIGN.md §2).
struct PresetData
{
    static constexpr int kFormatVersion = 1;

    int formatVersion = kFormatVersion;   // version read from the file (written files always use kFormatVersion)
    juce::String id;                       // UUID for user presets
    juce::String name, author, category, description, illustration;
    juce::StringArray tags;
    juce::String instrumentId;             // see LibraryModel: "Keys/Classic Rhodes" or "+Label/Keys/..."
    juce::String instrumentFolder;         // relative folder, informational (portable)

    struct MappedSample { juce::String path; int root = -1, velocity = -1, roundRobin = -1; bool release = false; };
    std::vector<MappedSample> mapping;     // snapshot, used to report missing samples; samples are never copied

    // Parameter id -> real (not normalised) value. Absent = default value; unknown ids are ignored.
    std::map<juce::String, float> parameters;

    juce::Time createdAt, modifiedAt;
    juce::String generator;

    // Top-level sections this version does not know (written by a newer version): kept verbatim on re-save.
    juce::NamedValueSet unknownSections;
};

namespace presetio
{
inline constexpr const char* kFormatTag = "swellkeys.preset";
inline constexpr const char* kExtension = ".skpreset";

juce::var toVar (const PresetData&);
// false + error when the JSON is not a Swell Keys preset. Old versions are migrated in place.
bool fromVar (const juce::var&, PresetData& out, juce::String& error);
bool read (const juce::File&, PresetData& out, juce::String& error);
// Atomic write (temporary file, then replace). Creates the parent folder.
bool write (const juce::File&, const PresetData&);
// The same atomic write for any text (unique hidden temporary in the same folder, then replace; removed on failure).
bool writeAtomically (const juce::File&, const juce::String& text);
// A file name that is valid on macOS and Windows for this preset name (no extension).
juce::String safeFileName (const juce::String& presetName);
}
}
