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

// The EFFECTS area of the main page: Delay then Reverb, side by side, in signal order. Every control is attached to
// its parameter; a module switched off is dimmed (its controls stay usable). The delay shows the time it really runs
// at when it is synced to the host tempo.
class EffectsPanel : public juce::Component, private juce::Timer
{
public:
    // 'delayMs' / 'hostBpm': what the processor runs at (read on the message thread).
    EffectsPanel (juce::AudioProcessorValueTreeState&, std::function<double()> delayMs, std::function<double()> hostBpm);
    ~EffectsPanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void refresh();   // re-reads the switches and the delay time at once (the timer does it 15 times a second)

    // Tests.
    bool isDelayTimeKnobShown() const noexcept     { return delayTime.isVisible(); }
    bool isDelayDivisionKnobShown() const noexcept { return delayDivision.isVisible(); }
    juce::String getDelayReadout() const           { return readoutMain; }
    float getModuleAlpha (bool reverb) const noexcept { return reverb ? reverbMix.getAlpha() : delayMix.getAlpha(); }

private:
    void timerCallback() override { refresh(); }
    void layoutModule (juce::Rectangle<int> card, bool reverb);

    juce::AudioProcessorValueTreeState& state;
    std::function<double()> getDelayMs, getBpm;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    // Delay
    PowerButton delayPower { "Switch the delay on or off" };
    juce::ComboBox delayMode;
    Knob delayMix, delayTime, delayDivision, delayFeedback, delayWidth, delayLowCut, delayHighCut;
    juce::TextButton delaySync { "SYNC" };
    std::unique_ptr<ButtonAttachment> delayPowerAtt, delaySyncAtt;
    std::unique_ptr<ComboAttachment> delayModeAtt;
    // Reverb
    PowerButton reverbPower { "Switch the reverb on or off" };
    juce::ComboBox reverbAlgo;
    Knob reverbMix, reverbLength, reverbSize, reverbPredelay, reverbTone, reverbDamping, reverbWidth;
    juce::TextButton reverbHQ { "HQ" };
    std::unique_ptr<ButtonAttachment> reverbPowerAtt, reverbHQAtt;
    std::unique_ptr<ComboAttachment> reverbAlgoAtt;

    juce::Rectangle<int> delayCard, reverbCard, readoutArea;
    bool delayOn = false, reverbOn = false, synced = true;
    juce::String readoutMain, readoutSub;
};
}
