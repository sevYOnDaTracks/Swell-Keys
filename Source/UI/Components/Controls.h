#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

// Small controls of the FX rack and the Reverse page (Documentation/PHASE5_DESIGN.md §6.2 / §6.3): a vertical mix
// slider, a toggle switch, a segmented control (Forward | Reverse | Ping-Pong) and a grid of choices (divisions).
//
// SCAFFOLD STATE: declarations only, not used anywhere yet (package D implements them).
namespace swellkeys::ui
{
class VerticalSlider : public juce::Component
{
public:
    VerticalSlider();
    ~VerticalSlider() override;
};

class ToggleSwitch : public juce::Component
{
public:
    ToggleSwitch();
    ~ToggleSwitch() override;
};

class SegmentedControl : public juce::Component
{
public:
    SegmentedControl();
    ~SegmentedControl() override;
};

class ChoiceGrid : public juce::Component
{
public:
    ChoiceGrid();
    ~ChoiceGrid() override;
};
}
