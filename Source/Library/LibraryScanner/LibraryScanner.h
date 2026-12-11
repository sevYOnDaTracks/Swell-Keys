#pragma once
#include "LibraryModel.h"
#include "../Metadata/DisplayNames.h"

namespace swellkeys
{
class LibraryIndex;

// Walks the library folder. Nothing is hard-coded: a category is a first-level folder, an instrument is any folder
// that directly holds playable audio files. Only file headers are read here (fast); the audio is read on load.
// Files that are unchanged since the last scan (same size and date) reuse the cached index entry.
class LibraryScanner
{
public:
    static LibraryModel scan (const juce::File& root, const DisplayNames&, const LibraryIndex* cache = nullptr,
                              std::function<bool()> shouldCancel = {});

    // Chooses the octave convention that best agrees with the embedded root notes (smpl / INST chunks).
    static OctaveConvention detectConvention (const std::vector<juce::File>& files, const std::vector<SampleFileInfo>& infos);
    // Fills rootNote / mappingSource / conflicts and the instrument summary (range, layers, round robins).
    static void resolveMapping (InstrumentEntry&);
};
}
