#pragma once
#include "FxModule.h"
#include "../Components/Controls.h"
#include "../Components/Knob.h"
#include "../../Engine/Effects/ReverseReverbEngine.h"

class SwellKeysProcessor;

// The concrete rack modules (Documentation/PHASE5_DESIGN.md §6.2), in chain order:
//   Reverse (Tempo Reverse FX) | Delay | Reverse Reverb | Reverb
// Only modules that really work appear: Tone Shift, Vibrato and Filter come in phase 6.
namespace swellkeys::ui
{
// Chain positions (FxRack::addModule): 10 x the EffectsChain stage index, so phase 6 can insert modules between them.
namespace rackpos
{
inline constexpr int tempoReverse = 10, delay = 20, reverseReverb = 30, reverb = 40;
}

// Module widths in design units. They add up to the rack's 738 px with 3 gaps of 8 px (FxRack::kGap).
namespace rackwidth
{
inline constexpr int tempoReverse = 188, delay = 172, reverseReverb = 186, reverb = 168;
}

// Pictures of the modules (also drawn by the detail editor), from the real parameter values.
namespace visuals
{
void drawWell (juce::Graphics&, juce::Rectangle<float>);   // the dark inset behind a picture
// Echo dots: spacing from the delay time, count and fade from the feedback (repeats down to -40 dB).
void drawEchoes (juce::Graphics&, juce::Rectangle<float>, double timeMs, float feedbackPct, float alpha);
// Concentric rings: ring count from the reverb length, spread from the size.
void drawRings (juce::Graphics&, juce::Rectangle<float>, float lengthSeconds, float sizePct, float alpha);
// The reverse reverb's gain envelope (fx::ReverseReverbEngine::envelopeAt, what the IR uses) over pre-delay + length.
void drawSwell (juce::Graphics&, juce::Rectangle<float>, const fx::ReverseReverbSettings&, float alpha, juce::Colour, bool withAxis);
}

// Segment length of the Tempo Reverse FX for the readouts (seconds, clamped as the engine clamps it).
double tempoReverseSegmentSeconds (const SwellKeysProcessor&);
// "1/4 · 500 ms", "Free · 1.20 s", "4 Bars · 16.0 s (max)".
juce::String tempoReverseReadout (const SwellKeysProcessor&);

// Reverse: the Tempo Reverse FX (reverses the previous segment, one segment late, no latency by default).
class TempoReverseModule : public FxModule
{
public:
    explicit TempoReverseModule (SwellKeysProcessor&);
    int preferredWidth() const override { return rackwidth::tempoReverse; }
    bool canExpand() const override { return true; }
    ChoiceGrid& getDivisionGrid() noexcept { return grid; }
    ToggleSwitch& getContinuousSwitch() noexcept { return continuous; }
    ToggleSwitch& getFadeInSwitch() noexcept { return fadeIn; }
    VerticalSlider& getMixSlider() noexcept { return mix; }
    juce::String getReadout() const { return readout; }

    static constexpr const char* kTooltip = "Reverses the previous segment: what you play comes back reversed one segment later (no latency added). "
                                            "Grid Align (Reverse page) makes the host compensate so it lands on its own segment, at the cost of one segment of latency.";

private:
    void layoutBody (juce::Rectangle<int>) override;
    void paintBody (juce::Graphics&, juce::Rectangle<int>) override;
    void refreshBody() override;
    SwellKeysProcessor& proc;
    VerticalSlider mix;
    ChoiceGrid grid;
    ToggleSwitch continuous, fadeIn;
    juce::Rectangle<int> readoutArea, phaseArea;
    juce::String readout;
    float phase = 0.0f;
    bool running = false;
};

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

class ReverseReverbModule : public FxModule
{
public:
    explicit ReverseReverbModule (SwellKeysProcessor&);
    int preferredWidth() const override { return rackwidth::reverseReverb; }
    bool canExpand() const override { return true; }
    VerticalSlider& getMixSlider() noexcept { return mix; }
    Knob& getLengthKnob() noexcept { return length; }
    Knob& getDivisionKnob() noexcept { return division; }
    Knob& getToneKnob() noexcept { return tone; }

    static constexpr const char* kTooltip = "A real reverse reverb: a swell rises after each note and stops. A swell before the note would need the future: "
                                            "use Sample Reverse for a swell into the note.";

private:
    void layoutBody (juce::Rectangle<int>) override;
    void paintBody (juce::Graphics&, juce::Rectangle<int>) override;
    void refreshBody() override;
    SwellKeysProcessor& proc;
    VerticalSlider mix;
    Knob length, division, tone;
    juce::Rectangle<int> visualArea;
    fx::ReverseReverbSettings shown;
    bool hasShown = false;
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
