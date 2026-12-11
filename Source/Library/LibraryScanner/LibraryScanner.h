#pragma once
#include "LibraryModel.h"
#include "../Metadata/DisplayNames.h"

namespace swellkeys
{
class LibraryIndex;

// Walks the library folders. Nothing is hard-coded: a category is a first-level folder, an instrument is any folder
// that directly holds playable audio files. Only file headers are read here (fast); the audio is read on load.
// Files that are unchanged since the last scan (same size and date) reuse the cached index entry.
// Nothing is ever written in a library folder.
class LibraryScanner
{
public:
    // One library folder to scan.
    struct Root
    {
        juce::File folder;
        juce::String label;                    // "" = main library (ids = relative paths), else ids = "+label/" + path
        DisplayNames names;                    // built-in names + this folder's swellkeys_metadata.json (keys relative to it)
        const LibraryIndex* cache = nullptr;   // this folder's index: header cache and missing-sample detection
    };

    // Scans every root, in order (main library first). Categories with the same folder name are merged across
    // roots (display name from the first root that has it). A root folder that does not exist is listed as
    // unavailable with one problem line: its instruments are absent and its samples are not reported missing.
    static LibraryModel scan (const std::vector<Root>& roots, std::function<bool()> shouldCancel = {});
    // Single main library (tools, tests).
    static LibraryModel scan (const juce::File& root, const DisplayNames&, const LibraryIndex* cache = nullptr,
                              std::function<bool()> shouldCancel = {});

    // Splits an instrument id: "+My Bank/Keys/Wurli" -> label "My Bank", relative "Keys/Wurli"; "Keys/Rhodes" -> "", "Keys/Rhodes".
    static juce::String labelOfId (const juce::String& instrumentId);
    static juce::String relativeOfId (const juce::String& instrumentId);

    // Chooses the octave convention that best agrees with the embedded root notes (smpl / INST chunks).
    static OctaveConvention detectConvention (const std::vector<juce::File>& files, const std::vector<SampleFileInfo>& infos);
    // Fills rootNote / mappingSource / conflicts and the instrument summary (range, layers, round robins).
    static void resolveMapping (InstrumentEntry&);
};
}
