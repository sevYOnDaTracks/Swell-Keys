#pragma once
#include <juce_core/juce_core.h>
#include <functional>
#include <vector>

// Where Swell Keys keeps its own files. Nothing is ever written inside the sample library.
namespace swellkeys::paths
{
// ~/Library/Application Support/Swell Audio/Swell Keys  (created on demand)
juce::File supportFolder();
// Settings.json : library locations and other machine-wide preferences.
juce::File settingsFile();
// LibraryIndex.json : versioned scan + analysis cache of the main library, so a restart does not re-read every sample.
juce::File indexCacheFile();
// Index of one library: LibraryIndex.json for the main one (label ""), LibraryIndex-<hash of the label>.json for
// an imported one. The hash is stable (FNV-1a of the UTF-8 label), so the file survives restarts and relocations.
juce::File indexCacheFile (const juce::String& rootLabel);

// Machine-wide settings (all instances share them). Thread-safe, read/written on the message or loader thread.
juce::var loadSettings();
bool saveSettings (const juce::var& settings);
// Read-modify-write under the settings lock (re-reads the file first, so changes made by another instance or
// another thread are kept), then an atomic save. Returns false if the file could not be written.
bool updateSettings (const std::function<void (juce::DynamicObject&)>& change);

// Library root chosen by the user (Relocate Library), or the first default location that exists.
juce::File libraryRoot();
void setLibraryRoot (const juce::File& root);
// Override used by the tests and tools (takes precedence over the settings file). Empty = no override.
void setLibraryRootOverride (const juce::File& root);
juce::File libraryRootOverride();
// Tests and tools: keep settings / index in another folder so they never touch the user's files.
void setSupportFolderOverride (const juce::File& folder);
// Default locations searched when nothing was chosen yet.
juce::Array<juce::File> defaultLibraryLocations();

// Every library folder: the main one first (label "", listed even when it does not exist yet or is unplugged,
// folder empty when nothing was chosen), then the imported ones ("extraLibraryRoots" in Settings.json) in import order.
struct LibraryRootSetting
{
    juce::File folder;
    juce::String label;   // "" = main library; imported ones: unique (case insensitive), never contains '/'
};
std::vector<LibraryRootSetting> libraryRoots();
// Import Library: adds 'folder' as an extra library and returns its label (the folder name, made unique with
// " 2", " 3"...). Returns "" and an English message in 'error' if the folder is not a directory, is already a
// library, or is inside / contains another library.
juce::String addExtraLibraryRoot (const juce::File& folder, juce::String& error);
// Removes an imported library from the list (no file of the library is touched). False if the label is unknown.
bool removeExtraLibraryRoot (const juce::String& label);
// Points a library ("" = main) to a new folder; the label, hence every instrument id, is kept.
bool relocateLibraryRoot (const juce::String& label, const juce::File& folder, juce::String& error);
}
