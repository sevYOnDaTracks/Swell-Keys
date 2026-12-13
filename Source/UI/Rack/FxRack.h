#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "FxModule.h"
#include "SwellLang.h"
#include <memory>
#include <vector>

class SwellKeysProcessor;

namespace swellkeys::ui
{
// The effects area of the main page: a compact horizontal rack of modules in signal order (Delay | Reverb).
// See Documentation/PHASE5_DESIGN.md §6.2 (the Reverse modules described there were withdrawn).
// While every module fits, the rack's whole width is shared between them (no empty slot). Later modules are added
// with addModule(): when their minimum widths no longer fit, the strip scrolls horizontally (trackpad, wheel, drag on
// empty space), chevrons appear at both ends over an edge fade and dots under the strip show where you are. None of
// that is shown while everything fits.
class FxRack : public juce::Component, private juce::Timer
{
public:
    explicit FxRack (SwellKeysProcessor&);
    ~FxRack() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void refresh();   // re-reads switches, readouts and pictures at once (a timer does it continuously)

    // Modules sorted by chain position (see rackpos in RackModules.h).
    void addModule (std::unique_ptr<FxModule>, int chainPosition);
    std::unique_ptr<FxModule> removeModule (const juce::String& moduleId);   // tests (the dummy module)
    int getNumModules() const noexcept { return (int) modules.size(); }
    FxModule* getModule (int index) const noexcept { return juce::isPositiveAndBelow (index, (int) modules.size()) ? modules[(size_t) index].get() : nullptr; }
    FxModule* findModule (const juce::String& moduleId) const noexcept;
    juce::StringArray getModuleIds() const;

    // Scrolling (only while the modules do not fit).
    bool isOverflowing() const noexcept { return contentWidth() > getWidth(); }
    int getScrollOffset() const noexcept { return juce::roundToInt (offset); }
    int getMaxScroll() const noexcept { return juce::jmax (0, contentWidth() - getWidth()); }
    void setScrollOffset (int px, bool animate = false);
    void stepModule (int direction);                 // what a chevron click does: snaps to the next / previous module
    bool isChevronShown (bool right) const noexcept;
    bool areDotsShown() const noexcept { return isOverflowing(); }
    juce::Rectangle<int> getStripArea() const noexcept;   // where the modules sit (above the dots when overflowing)

    // A click on a module's name / chevron.
    std::function<void (const juce::String& moduleId)> onExpand;

    static constexpr int kGap = 8, kDotsHeight = 14, kChevronWidth = 34;

private:
    void timerCallback() override;
    int contentWidth() const noexcept;            // sum of the minimum widths + gaps
    int moduleWidth (size_t index) const noexcept; // laid-out width: the minimum, plus a share of the free space while everything fits
    void layoutModules();
    void backgroundDrag (int phase, juce::Point<int>);

    class Chevron : public juce::Button
    {
    public:
        Chevron (bool r) : juce::Button (r ? swell::tr ("Next modules", "Modules suivants", "Módulos siguientes") : swell::tr ("Previous modules", "Modules précédents", "Módulos anteriores")), right (r) { setTooltip (getName()); }
        void paintButton (juce::Graphics&, bool over, bool down) override;
    private:
        bool right;
    };

    std::vector<std::unique_ptr<FxModule>> modules;
    Chevron leftChevron { false }, rightChevron { true };
    float offset = 0.0f, target = 0.0f;
    float dragStartOffset = 0.0f;
    int dragStartX = 0;
    bool dragActive = false;
};
}
