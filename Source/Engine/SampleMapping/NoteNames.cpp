#include "NoteNames.h"

namespace swellkeys
{
namespace
{
int pitchClass (juce::juce_wchar letter)
{
    switch (juce::CharacterFunctions::toUpperCase (letter))
    {
        case 'C': return 0;  case 'D': return 2;  case 'E': return 4;  case 'F': return 5;
        case 'G': return 7;  case 'A': return 9;  case 'B': return 11; default: return -1;
    }
}

// Reads "<letter>[#|b|s]<octave>" at the start of 'token'. Returns the MIDI note or -1.
int parseNoteToken (const juce::String& token, OctaveConvention conv)
{
    if (token.length() < 2) return -1;
    auto pc = pitchClass (token[0]);
    if (pc < 0) return -1;
    int i = 1;
    if (token[i] == '#' || token[i] == 's' || token[i] == 'S') { ++pc; ++i; }
    else if (token[i] == 'b' && i + 1 < token.length() && (juce::CharacterFunctions::isDigit (token[i + 1]) || token[i + 1] == '-')) { --pc; ++i; }
    auto octaveText = token.substring (i);
    if (octaveText.isEmpty() || ! (octaveText.containsOnly ("-0123456789")) || octaveText.length() > 2) return -1;
    const int octave = octaveText.getIntValue();
    const int c0 = 60 - 12 * static_cast<int> (conv);   // MIDI number of "C0"
    const int note = c0 + 12 * octave + pc;
    return juce::isPositiveAndBelow (note, 128) ? note : -1;
}
}

std::optional<ParsedSampleName> parseSampleName (const juce::String& name, OctaveConvention conv)
{
    // '-' separates words, except in a negative octave right after a note letter ("A-1", "C#-2"):
    // those dashes are protected before tokenising. A dash followed by two digits stays a separator
    // ("C-64" = C, velocity 64 is ambiguous, so octave -64 is never assumed).
    juce::String protectedName;
    for (int i = 0; i < name.length(); ++i)
    {
        const auto c = name[i];
        if (c == '-' && i > 0 && i + 1 < name.length() && juce::CharacterFunctions::isDigit (name[i + 1])
            && ! (i + 2 < name.length() && juce::CharacterFunctions::isDigit (name[i + 2])))
        {
            int j = i - 1;
            if (j > 0 && (name[j] == '#' || name[j] == 'b')) --j;
            const bool letterStartsToken = (j == 0 || juce::String ("_- ").containsChar (name[j - 1]));
            if (pitchClass (name[j]) >= 0 && letterStartsToken) { protectedName << '~'; continue; }
        }
        protectedName << c;
    }
    auto tokens = juce::StringArray::fromTokens (protectedName, "_- ", "");
    for (auto& t : tokens) t = t.replaceCharacter ('~', '-');
    tokens.removeEmptyStrings();
    if (tokens.isEmpty()) return std::nullopt;

    ParsedSampleName out;
    int noteIndex = -1;
    // The note is the last token that parses as a note name (instrument names may contain words like "A1 Keys").
    for (int t = tokens.size(); --t >= 0;)
    {
        const auto n = parseNoteToken (tokens[t], conv);
        if (n >= 0) { out.midiNote = n; noteIndex = t; break; }
    }
    if (noteIndex < 0) return std::nullopt;

    for (int t = noteIndex + 1; t < tokens.size(); ++t)
    {
        auto tok = tokens[t].toLowerCase();
        if (tok.startsWith ("rr") && tok.substring (2).containsOnly ("0123456789") && tok.length() > 2) out.roundRobin = tok.substring (2).getIntValue();
        else if (tok == "rel" || tok == "release") out.isRelease = true;
        else if (tok.startsWith ("v") && tok.length() > 1 && tok.substring (1).containsOnly ("0123456789")) out.velocity = juce::jlimit (1, 127, tok.substring (1).getIntValue());
        else if (tok.containsOnly ("0123456789") && tok.length() <= 3) out.velocity = juce::jlimit (1, 127, tok.getIntValue());
    }
    juce::StringArray before;
    for (int t = 0; t < noteIndex; ++t)
    {
        auto tok = tokens[t].toLowerCase();
        if (tok == "rel" || tok == "release") { out.isRelease = true; continue; }
        before.add (tokens[t]);
    }
    out.instrument = before.joinIntoString (" ");
    return out;
}

juce::String midiNoteName (int midiNote, OctaveConvention conv)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (! juce::isPositiveAndBelow (midiNote, 128)) return "-";
    const int c0 = 60 - 12 * static_cast<int> (conv);
    const int rel = midiNote - c0;
    const int octave = rel >= 0 ? rel / 12 : -((11 - rel) / 12);
    return juce::String (names[midiNote % 12]) + juce::String (octave);
}
}
