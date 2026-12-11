#pragma once
#include "FxModule.h"
#include "../Components/Controls.h"
#include "../Components/Knob.h"

class SwellKeysProcessor;

// The concrete rack modules (Documentation/PHASE5_DESIGN.md §6.2), in chain order: Delay | Reverb.
// Only modules that really work appear (the Reverse modules of the phase 5 test build were withdrawn by the owner).
namespace swellkeys::ui
{
// Chain positions (FxRack::addModule), in EffectsChain order, spaced so later modules can be inserted between them.
namespace rackpos
{
inline constexpr int delay = 20, reverb = 40;
}

// Minimum module widths in design units. While every module fits, the rack shares its whole width between them
// (FxRack::layoutModules); it only scrolls when the minimums no longer fit.
namespace rackwidth
{
inline constexpr int delay = 172, reverb = 168;
}

// Pictures of the modules (also drawn by the detail editor), from the real parameter values.
namespace visuals
{
void drawWell (juce::Graphics&, juce::Rectangle<float>);   // the dark inset behind a picture
// Echo dots: spacing from the delay time, count and fade from the feedback (repeats down to -40 dB).
void drawEchoes (juce::Graphics&, juce::Rectangle<float>, double timeMs, float feedbackPct, float alpha);
// Concentric rings: ring count from the reverb length, spread from the size.
void drawRings (juce::Graphics&, juce::Rectangle<float>, float lengthSeconds, float sizePct, float alpha);
}

class DelayModule : public FxModule
{
public:
    explicit DelayModule (SwellKeysProcessor&);
    int preferredWidth() const override { return rackwidth::delay; }
    bool canExpand() const override { return true; }
    VerticalSlider& getMixSlider() noexcept { return mix; }
    Knob& getTimeKnob() noexcept { return time; }
    Knob& getDivisionKnob() noexcept { return division; }
    Knob& getFeedbackKnob() noexcept { return feedback; }
    juce::TextButton& getSyncPill() noexcept { return sync; }
    juce::String getReadout() const { return readout; }

private:
    void layoutBody (juce::Rectangle<int>) override;
    void paintBody (juce::Graphics&, juce::Rectangle<int>) override;
    void refreshBody() override;
    SwellKeysProcessor& proc;
    VerticalSlider mix;
    Knob time, division, feedback;
    juce::TextButton sync { "SYNC" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> syncAttachment;
    juce::Rectangle<int> visualArea;
    juce::String readout;
    double shownMs = -1.0;
    float shownFeedback = -1.0f;
};

class ReverbModule : public FxModule
{
public:
    explicit ReverbModule (SwellKeysProcessor&);
    int preferredWidth() const override { return rackwidth::reverb; }
    bool canExpand() const override { return true; }
    VerticalSlider& getMixSlider() noexcept { return mix; }
    Knob& getLengthKnob() noexcept { return length; }
    Knob& getToneKnob() noexcept { return tone; }
    juce::TextButton& getHQPill() noexcept { return hq; }

private:
    void layoutBody (juce::Rectangle<int>) override;
    void paintBody (juce::Graphics&, juce::Rectangle<int>) override;
    void refreshBody() override;
    SwellKeysProcessor& proc;
    VerticalSlider mix;
    Knob length, tone;
    juce::TextButton hq { "HQ" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> hqAttachment;
    juce::Rectangle<int> visualArea;
    float shownLength = -1.0f, shownSize = -1.0f;
};
}
