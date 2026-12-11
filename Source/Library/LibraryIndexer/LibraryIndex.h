#pragma once
#include "../LibraryScanner/LibraryModel.h"
#include <set>

namespace swellkeys
{
// Versioned on-disk cache of the scan of ONE library folder and of the per-sample analysis (LibraryIndex.json for
// the main library, LibraryIndex-<hash>.json for an imported one), plus the manual root-note corrections.
// Lets a restart skip re-reading headers and re-analysing audio.
//
// Missing samples: a sample known by the index whose file is gone at the next scan of the same folder stays in
// the index, flagged "missing". It is reported (LibraryModel::missingFiles, InstrumentEntry::missingFiles) at
// every scan until its file comes back or the user calls forgetMissing() (LibraryService::forgetMissing). So a
// missing sample is never silently forgotten by a rescan, and never reported forever either. When the library is
// relocated (index of another folder), nothing is flagged: the new folder starts a fresh history.
class LibraryIndex
{
public:
    static constexpr int formatVersion = 1;

    bool load (const juce::File& file);              // false if missing, unreadable or from another format version
    bool save (const juce::File& file);
    void setFrom (const LibraryModel&);              // main library (roots[0]); keeps manual roots already known
    // Takes the samples of model.roots[rootIndex]. Same folder as before: samples that disappeared from the disk
    // are kept, flagged missing (files present but unreadable are not). Another folder: missing flags are dropped.
    void setFrom (const LibraryModel&, int rootIndex);
    void updateAnalysis (const juce::String& relativePath, const SampleAnalysis&);
    void setManualRoot (const juce::String& relativePath, int midiNote);   // -1 removes the correction
    // The index file was written by another process (another host, the standalone app) since this copy was loaded
    // or saved: 'newer' (that file) becomes the base, so its rescans, 'Forget missing' and manual roots are kept;
    // what this process changed and has not saved yet (manual roots, analyses of unchanged files) goes on top.
    void mergeNewerFile (LibraryIndex&& newer);

    const SampleEntry* findSample (const juce::String& relativePath) const;
    juce::StringArray knownPaths() const;            // every sample of the index (missing ones included), sorted
    bool isMissing (const juce::String& relativePath) const { return missing.count (relativePath) > 0; }
    int missingCount() const noexcept { return (int) missing.size(); }
    int forgetMissing();                             // drops the missing samples, returns how many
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
    std::set<juce::String> missing;
    std::map<juce::String, int> unsavedManualRoots;   // corrections made here since the last load / save (-1: removed)
    mutable bool dirty = false;
};
}
