#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace swellkeys::ui
{
// Page tabs of the main page: exactly INSTRUMENT and REVERSE (pages that exist; Sound Design, FX, MIDI and Settings
// appear when they do). Pill tabs, the active one filled with champagne and underlined. Documentation/PHASE5_DESIGN.md §6.1.
class PageTabs : public juce::Component
{
public:
    PageTabs();
    ~PageTabs() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    static constexpr int kTabWidth = 120, kTabHeight = 28, kGap = 8;
    juce::StringArray getTabNames() const { return names; }
    int getCurrentTab() const noexcept { return current; }
    void setCurrentTab (int index);                  // no callback (the editor calls it when it shows a page)
    juce::Rectangle<int> getTabBounds (int index) const;
    std::function<void (int)> onTabClicked;          // the user picked a tab

private:
    int tabAt (juce::Point<int>) const;
    juce::StringArray names { "Instrument", "Reverse" };
    int current = 0, hover = -1;
};
}
