#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

namespace swellkeys::ui
{
class PowerButton;

// One module of the FX rack (Documentation/PHASE5_DESIGN.md §6.2): a dark rounded card with a 36 px header (power,
// spaced-caps name, expand chevron, a dot lit while the effect's tail rings, optional pills or badges on the right)
// and its essential controls, each labelled under it. A module that is off is dimmed but stays usable. Right-click on
// the header: "Reset module". A click on the name or the chevron expands it (detail editor or Reverse page).
// Phase 6 adds modules to the same strip: derive, return preferredWidth(), lay the body out in layoutBody().
class FxModule : public juce::Component, public juce::SettableTooltipClient
{
public:
    FxModule (const juce::String& moduleId, const juce::String& title);
    ~FxModule() override;

    const juce::String& getModuleId() const noexcept { return moduleId; }   // "tempoReverse", "delay", "reverseReverb", "reverb"...
    const juce::String& getTitle() const noexcept { return title; }
    virtual int preferredWidth() const = 0;                                 // in design units (the rack height is fixed)
    int getChainPosition() const noexcept { return chainPosition; }
    void setChainPosition (int p) noexcept { chainPosition = p; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    // Called by the rack 15 times a second: power state, tail dot, readouts (repaints only what changed).
    void refresh();
    bool isOn() const noexcept { return on; }                 // a module without a power switch is always on
    bool isTailLit() const noexcept { return tailLit; }
    float getBodyAlpha() const noexcept { return on ? 1.0f : kOffAlpha; }
    // Every parameter of the module back to its default, as host gestures (the header's "Reset module").
    void resetToDefaults();
    const juce::StringArray& getParameterIds() const noexcept { return parameterIds; }
    PowerButton* getPowerButton() const noexcept { return power.get(); }
    juce::Rectangle<int> getHeaderBounds() const noexcept { return getLocalBounds().removeFromTop (kHeaderHeight); }
    juce::Rectangle<int> getBodyBounds() const noexcept { return getLocalBounds().withTrimmedTop (kHeaderHeight); }
    juce::Rectangle<int> getExpandArea() const noexcept { return expandArea; }   // name + chevron
    virtual bool canExpand() const { return false; }
    void expand();                                             // what a click on the name / chevron does
    bool headerFits() const { return headerSlack() >= 0; }     // title, chevron, dot and header controls inside the header (tests)
    int headerSlack() const;                                   // free pixels between the title group and the header controls

    std::function<void (const juce::String& moduleId)> onExpand;                  // set by the rack
    // Drag on the module's empty space scrolls the rack: 0 = down, 1 = drag, 2 = up (positions in the rack).
    std::function<void (int phase, juce::Point<int> rackPosition)> onBackgroundDrag;

    static constexpr int kHeaderHeight = 36, kPad = 10;
    static constexpr float kTitleFont = 12.5f, kTitleKerning = 0.12f, kOffAlpha = 0.45f;

protected:
    void bindPower (juce::AudioProcessorValueTreeState&, const juce::String& paramId, const juce::String& tip);
    void setParameters (juce::AudioProcessorValueTreeState&, const juce::StringArray& ids);
    void addBodyControl (juce::Component&);                    // shown, dimmed with the module
    void addHeaderControl (juce::Component&, int width);       // right side of the header (pills), right to left
    void setTailSource (std::function<bool()> f) { tailSource = std::move (f); }
    void setHeaderBadge (const juce::String& text);            // static badge right of the title (e.g. ALIGN), "" = none
    virtual void layoutBody (juce::Rectangle<int>) {}
    virtual void paintBody (juce::Graphics&, juce::Rectangle<int>) {}
    virtual void refreshBody() {}                              // from refresh(): readouts, visibility, repaints

private:
    void showHeaderMenu();
    float titleWidth() const;

    juce::String moduleId, title;
    int chainPosition = 0;
    juce::AudioProcessorValueTreeState* state = nullptr;
    std::unique_ptr<PowerButton> power;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> powerAttachment;
    juce::StringArray parameterIds;
    juce::Array<juce::Component*> bodyControls;
    struct HeaderControl { juce::Component* c; int width; };
    std::vector<HeaderControl> headerControls;
    std::function<bool()> tailSource;
    juce::String badge;
    juce::Rectangle<int> expandArea, badgeArea;
    bool on = true, tailLit = false, hoverExpand = false, dragging = false, downInExpand = false;
};
}
