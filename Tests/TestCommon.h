#pragma once
#include <juce_core/juce_core.h>

// Shared by every test file of SwellKeysTests (implemented in EngineTests.cpp).
void check (bool ok, const juce::String& what, const juce::String& detail = {});
void section (const juce::String&);
void pumpMessages (int ms);   // lets queued JUCE messages (async updates, change broadcasts) run
// Root of every temporary file of this run: unique to the process (created on first use, deleted when main returns),
// so two test processes at once (e.g. an ASan and a Release run) never delete or rewrite each other's files.
juce::File testTempFolder();
// Inside its scope, failed checks are counted here instead of failing the run, and passing checks are not counted:
// to test that a test copes with broken input (e.g. a library deleted by someone else) instead of crashing.
class ExpectedFailures
{
public:
    ExpectedFailures();
    ~ExpectedFailures();
    int count() const;
private:
    int before = 0;
    JUCE_DECLARE_NON_COPYABLE (ExpectedFailures)
};

// Each work package owns one file. 'libraryRoot' is the real library (empty / missing = synthetic tests only).
// The support folder is already redirected to a temporary folder (paths::setSupportFolderOverride).
void runPresetTests (const juce::File& libraryRoot, bool quick);     // Tests/PresetTests.cpp
void runLibraryTests (const juce::File& libraryRoot, bool quick);    // Tests/LibraryTests.cpp
void runStreamingTests (const juce::File& libraryRoot, bool quick);  // Tests/StreamingTests.cpp
void runFxTests (const juce::File& libraryRoot, bool quick);        // Tests/FxTests.cpp (reverb, delay)
void runIllustrationTests (const juce::File& libraryRoot, bool quick);   // Tests/IllustrationTests.cpp (artwork, banner)
void runLevelTests (const juce::File& libraryRoot, bool quick);      // Tests/LevelTests.cpp (headroom, loudness matching, limiter)
// Phase 5, Reverse (Documentation/PHASE5_DESIGN.md §8).
void runReverseTests (const juce::File& libraryRoot, bool quick);         // Tests/ReverseTests.cpp (integration, scaffold)
void runReverseSampleTests (const juce::File& libraryRoot, bool quick);   // Tests/ReverseSampleTests.cpp (package A)
void runReverseFxTests (const juce::File& libraryRoot, bool quick);       // Tests/ReverseFxTests.cpp (package B)
void runReverseReverbTests (const juce::File& libraryRoot, bool quick);   // Tests/ReverseReverbTests.cpp (package C)
void runReversePageTests (const juce::File& libraryRoot, bool quick);     // Tests/ReversePageTests.cpp (package D)
