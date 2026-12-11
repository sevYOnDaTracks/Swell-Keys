#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace swellkeys::ui
{
// Vector icon button drawn in the Swell Keys style. The star shows the toggle state (filled = favourite).
class IconButton : public juce::Button
{
public:
    enum class Icon { prev, next, gear, dice, star, close, expand /* open a page */ };
    IconButton (Icon i, const juce::String& tip) : juce::Button (tip), icon (i) { setTooltip (tip); }
    void paintButton (juce::Graphics&, bool over, bool down) override;
private:
    Icon icon;
};

// Text button with a small chevron: it opens a menu.
class MenuButton : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;
    void paintButton (juce::Graphics&, bool over, bool down) override;
};
}
