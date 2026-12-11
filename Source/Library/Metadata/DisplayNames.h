#pragma once
#include <juce_core/juce_core.h>

namespace swellkeys
{
// Display names, tags and descriptions are metadata: folders on disk are never renamed.
// Sources, later ones override earlier ones: the built-in Assets/Metadata/display_names.json, then an optional
// "swellkeys_metadata.json" at the root of the library (same format, lets a sound designer fix names without a rebuild).
class DisplayNames
{
public:
    void loadBuiltIn();
    void loadOverrides (const juce::File& libraryRoot);

    juce::String category (const juce::String& folderName) const;
    juce::String instrument (const juce::String& relativeId, const juce::String& folderName) const;
    juce::StringArray tags (const juce::String& relativeId) const;
    juce::String description (const juce::String& relativeId) const;

private:
    void merge (const juce::var& json);
    juce::StringPairArray categories { false }, instruments { false }, descriptions { false };
    std::map<juce::String, juce::StringArray> tagMap;
};

// "Classic marimba" -> "Classic Marimba"; leaves words already capitalised or with digits alone.
juce::String titleCase (const juce::String&);
}
