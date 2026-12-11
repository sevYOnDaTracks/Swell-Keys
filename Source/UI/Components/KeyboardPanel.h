#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <bitset>

namespace swellkeys::ui
{
// 88-key keyboard (A0..C8) playable with the mouse; shows host / MIDI notes in real time.
// Keys the current instrument cannot play are dimmed.
class SwellKeyboard : public juce::MidiKeyboardComponent
{
public:
    explicit SwellKeyboard (juce::MidiKeyboardState&);
    void setPlayableRange (int lowKey, int highKey);   // inclusive; -1,-1 = nothing loaded
    void resized() override;

private:
    void drawWhiteNote (int note, juce::Graphics&, juce::Rectangle<float>, bool down, bool over, juce::Colour, juce::Colour) override;
    void drawBlackNote (int note, juce::Graphics&, juce::Rectangle<float>, bool down, bool over, juce::Colour) override;
    void drawUpDownButton (juce::Graphics&, int, int, bool, bool, bool) override {}
    bool playable (int note) const { return note >= lo && note <= hi; }
    int lo = -1, hi = -1;
};
}
