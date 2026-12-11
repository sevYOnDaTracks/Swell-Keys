#pragma once
#include <juce_core/juce_core.h>
#include <optional>

namespace swellkeys
{
// Octave numbering used by a sample file name. The library rendered by FL Studio / DirectWave uses C5 = MIDI 60,
// which is confirmed by the 'smpl' chunk of every file (C2 -> unity note 24) and by pitch detection.
enum class OctaveConvention { c5is60 = 5, c4is60 = 4, c3is60 = 3 };

struct ParsedSampleName
{
    juce::String instrument;   // text before the note, e.g. "Classic Rhodes"
    int midiNote = -1;         // according to the convention passed to parse()
    int velocity = -1;         // trailing number when present (DirectWave layer velocity), else -1
    int roundRobin = -1;       // "_rr2" / "_RR2" suffix when present, else -1
    bool isRelease = false;    // "_rel" / "_release" marker
};

// Accepts e.g. "Classic Rhodes_C#2_91.wav", "Piano_Db3_v64_rr2.wav", "Organ-A4.wav", "Rel_Piano_C3.wav".
std::optional<ParsedSampleName> parseSampleName (const juce::String& fileNameWithoutExtension, OctaveConvention);

// Note name for display, in the given convention (sharps), e.g. 60 -> "C5" (c5is60) or "C4" (c4is60).
juce::String midiNoteName (int midiNote, OctaveConvention = OctaveConvention::c4is60);
}
