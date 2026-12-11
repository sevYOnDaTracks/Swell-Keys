#pragma once
#include "../LibraryScanner/LibraryModel.h"

namespace swellkeys
{
// Versioned on-disk cache of the library scan and of the per-sample analysis (LibraryIndex.json), plus the
// manual root-note corrections. Lets a restart skip re-reading headers and re-analysing audio.
class LibraryIndex
{
public:
    static constexpr int formatVersion = 1;

    bool load (const juce::File& file);              // false if missing, unreadable or from another format version
    bool save (const juce::File& file) const;
    void setFrom (const LibraryModel&);              // keeps manual roots already known
    void updateAnalysis (const juce::String& relativePath, const SampleAnalysis&);
    void setManualRoot (const juce::String& relativePath, int midiNote);   // -1 removes the correction

    const SampleEntry* findSample (const juce::String& relativePath) const;
    int manualRootFor (const juce::String& relativePath) const;
    juce::File root() const { return libraryRoot; }
    bool isDirty() const { return dirty; }

    // Mapping report (Markdown) for a scanned library: one table per instrument + all problems.
    static juce::String mappingReport (const LibraryModel&);
    static juce::var analysisToVar (const SampleAnalysis&);
    static SampleAnalysis analysisFromVar (const juce::var&);

private:
    juce::File libraryRoot;
    std::map<juce::String, SampleEntry> samples;
    std::map<juce::String, int> manualRoots;
    mutable bool dirty = false;
};
}
