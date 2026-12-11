#pragma once
#include <juce_core/juce_core.h>

// Shared by every test file of SwellKeysTests (implemented in EngineTests.cpp).
void check (bool ok, const juce::String& what, const juce::String& detail = {});
void section (const juce::String&);
void pumpMessages (int ms);   // lets queued JUCE messages (async updates, change broadcasts) run

// Each work package owns one file. 'libraryRoot' is the real library (empty / missing = synthetic tests only).
// The support folder is already redirected to a temporary folder (paths::setSupportFolderOverride).
void runPresetTests (const juce::File& libraryRoot, bool quick);     // Tests/PresetTests.cpp
void runLibraryTests (const juce::File& libraryRoot, bool quick);    // Tests/LibraryTests.cpp
void runStreamingTests (const juce::File& libraryRoot, bool quick);  // Tests/StreamingTests.cpp
void runFxTests (const juce::File& libraryRoot, bool quick);        // Tests/FxTests.cpp (reverb, delay)
