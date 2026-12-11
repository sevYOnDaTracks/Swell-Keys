#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Knob.h"

namespace swellkeys::ui
{
// Round power switch of an effect module.
class PowerButton : public juce::ToggleButton
{
public:
    explicit PowerButton (const juce::String& tip) { setTooltip (tip); setClickingTogglesState (true); }
    void paintButton (juce::Graphics&, bool over, bool down) override;
};

// Every parameter of one effect (Delay or Reverb) at a comfortable size: the detail editor of a rack module
// (Documentation/PHASE5_DESIGN.md §6.2), opened by a click on the module's name. Header (power, name, mode or
// algorithm), the module's picture, then two rows of knobs and the switches. Every control is attached to its
// parameter; switched off, the controls are dimmed but stay usable. The delay shows the time it really runs at.
class EffectsPanel : public juce::Component, private juce::Timer
{
public:
    enum class Effect { delay, reverb };
    // 'delayMs' / 'hostBpm': what the processor runs at (read on the message thread).
    EffectsPanel (juce::AudioProcessorValueTreeState&, Effect, std::function<double()> delayMs, std::function<double()> hostBpm);
    ~EffectsPanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();   // re-reads the switches and the delay time at once (the timer does it 15 times a second)

    Effect getEffect() const noexcept { return effect; }
    // The parameters this panel's controls are attached to (tests: "holds every parameter of the module").
    const juce::StringArray& getBoundParameterIds() const noexcept { return boundIds; }
    // Space kept free at the right of the header (the detail editor's close button).
    void setHeaderRightReserve (int px) { headerReserve = px; resized(); }

    // Tests.
    bool isDelayTimeKnobShown() const noexcept     { return delayTimeKnob != nullptr && delayTimeKnob->isVisible(); }
    bool isDelayDivisionKnobShown() const noexcept { return delayDivisionKnob != nullptr && delayDivisionKnob->isVisible(); }
    juce::String getDelayReadout() const           { return readoutMain; }
    float getControlsAlpha() const noexcept        { return mix.getAlpha(); }
    juce::Rectangle<int> getVisualArea() const noexcept { return visualArea; }
    static constexpr int kHeaderHeight = 60;

private:
    void timerCallback() override { refresh(); }

    juce::AudioProcessorValueTreeState& state;
    Effect effect;
    std::function<double()> getDelayMs, getBpm;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    PowerButton power;
    juce::ComboBox mode;                  // delay mode / reverb algorithm
    juce::TextButton toggle;              // SYNC / HQ
    Knob mix;
    // Delay
    std::unique_ptr<Knob> delayTimeKnob, delayDivisionKnob;
    // The other knobs, in display order.
    std::vector<std::unique_ptr<Knob>> knobs;
    std::unique_ptr<ButtonAttachment> powerAtt, toggleAtt;
    std::unique_ptr<ComboAttachment> modeAtt;
    juce::StringArray boundIds;

    juce::Rectangle<int> visualArea, readoutArea;
    int headerReserve = 0;
    bool on = false, synced = true;
    juce::String readoutMain, readoutSub;
    float shownA = -1.0f, shownB = -1.0f;
};
}
