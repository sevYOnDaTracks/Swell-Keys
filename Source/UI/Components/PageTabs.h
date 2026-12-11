#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace swellkeys::ui
{
// Page tabs of the main page: exactly INSTRUMENT and REVERSE (pages that exist). Documentation/PHASE5_DESIGN.md §6.1.
//
// SCAFFOLD STATE: empty component, not shown (package D implements it).
class PageTabs : public juce::Component
{
public:
    PageTabs();
    ~PageTabs() override;
};
}
