#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

class SwellKeysProcessor;

namespace swellkeys::ui
{
// The Reverse page (content region, covers the centre and right columns): waveform card, then the three sections
// A Sample Reverse, B Tempo Reverse, C Reverse Reverb. Documentation/PHASE5_DESIGN.md §6.3.
//
// SCAFFOLD STATE: empty component, never shown (package D implements it).
class ReversePage : public juce::Component
{
public:
    explicit ReversePage (SwellKeysProcessor&);
    ~ReversePage() override;

private:
    SwellKeysProcessor& processor;
};
}
