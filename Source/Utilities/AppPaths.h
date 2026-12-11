#pragma once
#include <juce_core/juce_core.h>

// Where SWELL KEYS keeps its own files. Nothing is ever written inside the sample library.
namespace swellkeys::paths
{
// ~/Library/Application Support/Swell Audio/Swell Keys  (created on demand)
juce::File supportFolder();
// Settings.json : library location and other machine-wide preferences.
juce::File settingsFile();
// LibraryIndex.json : versioned scan + analysis cache, so a restart does not re-read every sample.
juce::File indexCacheFile();

// Machine-wide settings (all instances share them). Thread-safe, read/written on the message or loader thread.
juce::var loadSettings();
bool saveSettings (const juce::var& settings);

// Library root chosen by the user (Relocate Library), or the first default location that exists.
juce::File libraryRoot();
void setLibraryRoot (const juce::File& root);
// Override used by the tests and tools (takes precedence over the settings file). Empty = no override.
void setLibraryRootOverride (const juce::File& root);
// Tests and tools: keep settings / index in another folder so they never touch the user's files.
void setSupportFolderOverride (const juce::File& folder);
// Default locations searched when nothing was chosen yet.
juce::Array<juce::File> defaultLibraryLocations();
}
