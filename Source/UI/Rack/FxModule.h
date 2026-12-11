#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace swellkeys::ui
{
// One module of the FX rack (Documentation/PHASE5_DESIGN.md §6.2): a dark rounded card with a header (power, name,
// optional badge, expand chevron) and its essential controls. Phase 6 adds modules to the same strip.
//
// SCAFFOLD STATE: interface only (package D implements the card drawing and the concrete modules).
class FxModule : public juce::Component
{
public:
    FxModule (const juce::String& moduleId, const juce::String& title);
    ~FxModule() override;

    const juce::String& getModuleId() const noexcept { return moduleId; }   // "tempoReverse", "delay", "reverseReverb", "reverb"...
    const juce::String& getTitle() const noexcept { return title; }
    virtual int preferredWidth() const = 0;                                 // in design units (the rack height is fixed)
    int getChainPosition() const noexcept { return chainPosition; }
    void setChainPosition (int p) noexcept { chainPosition = p; }

private:
    juce::String moduleId, title;
    int chainPosition = 0;
};
}
