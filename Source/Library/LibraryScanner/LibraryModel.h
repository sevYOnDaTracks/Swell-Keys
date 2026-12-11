#pragma once
#include "WavMetadata.h"
#include "../../Engine/SampleMapping/NoteNames.h"

namespace swellkeys
{
// Result of the offline analysis of one sample (filled when the instrument is loaded or by the analysis tool).
struct SampleAnalysis
{
    bool done = false;
    juce::int64 onsetFrame = 0;     // first audible frame: leading silence is skipped without touching the file
    float peakDb = -150.0f;
    float attackRmsDb = -150.0f;    // RMS of the first 400 ms after the onset (loudness matching)
    juce::int64 tailEndFrame = 0;   // last frame above -80 dBFS
    float detectedHz = 0;           // fundamental found by the YIN detector (0 = none)
    float pitchConfidence = 0;      // 0..1 (1 - YIN aperiodicity); low for noisy / inharmonic material
    float centsFromRoot = 0;        // detected pitch vs mapped root, folded to the nearest octave
    int octaveOffset = 0;           // octaves between detected pitch and root (octave errors are common, see report)
};

struct SampleEntry
{
    juce::String relativePath;      // relative to the instrument folder's library root (portable)
    juce::int64 fileSize = 0, modTime = 0;
    SampleFileInfo info;
    int rootNote = -1;              // resolved root note used for mapping
    int nameNote = -1;              // from the file name, with the instrument's octave convention
    int velocity = -1;              // layer velocity from the name, -1 = unknown
    int roundRobin = -1;
    bool isRelease = false;
    juce::String mappingSource;     // "smpl chunk + name", "smpl chunk", "file name", "pitch detection", "manual"
    bool nameChunkConflict = false; // name and smpl chunk disagree
    int manualRoot = -1;            // manual correction (Settings / mapping report), wins over everything
    SampleAnalysis analysis;
};

struct InstrumentEntry
{
    juce::String id;                // relative folder path, e.g. "Keys/Classic Rhodes" : stable preset identifier
    juce::String folderName, displayName;
    juce::String categoryFolder, categoryDisplay;
    juce::String subPath;           // folders between the category and the instrument ("" for this library)
    juce::StringArray tags;
    juce::String description;
    OctaveConvention octaveConvention = OctaveConvention::c5is60;
    std::vector<SampleEntry> samples;
    juce::StringArray unsupportedFiles;   // present but not playable (proprietary or unknown formats)
    juce::StringArray sfzFiles;           // SFZ mapping files found (parsed in a later phase, reported for now)
    juce::int64 totalBytes = 0;
    int lowestRoot = 127, highestRoot = 0;
    juce::Array<int> velocityLayers;      // distinct layer velocities, ascending
    int maxRoundRobin = 1;
};

struct CategoryEntry
{
    juce::String folder, display;
    std::vector<int> instruments;          // indices into LibraryModel::instruments, sorted by display name
};

struct LibraryModel
{
    juce::File root;
    std::vector<CategoryEntry> categories;  // sorted by display name
    std::vector<InstrumentEntry> instruments;
    juce::int64 totalBytes = 0;
    int totalSamples = 0;
    juce::StringArray problems;            // unreadable files, conflicts... (human readable)
    juce::Time scannedAt;

    const InstrumentEntry* find (const juce::String& id) const
    {
        for (auto& i : instruments) if (i.id == id) return &i;
        return nullptr;
    }
    // Instruments in browser order (category order, then name) : used by previous / next.
    std::vector<int> browseOrder() const
    {
        std::vector<int> order;
        for (auto& c : categories) order.insert (order.end(), c.instruments.begin(), c.instruments.end());
        return order;
    }
};
}
