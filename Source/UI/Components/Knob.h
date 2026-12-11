#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

namespace swellkeys::ui
{
// A labelled rotary control attached to a parameter: dial, value printed under it, then the label.
class Knob : public juce::Component
{
public:
    enum class Style { standard, large /* dial only */, compact /* smaller label, for the effect modules */ };
    Knob (juce::AudioProcessorValueTreeState&, const juce::String& paramId, const juce::String& label, bool large = false);
    Knob (juce::AudioProcessorValueTreeState&, const juce::String& paramId, const juce::String& label, Style);
    void resized() override;
    void paint (juce::Graphics&) override;
    void setLabel (const juce::String& l) { if (l != label) { label = l; repaint(); } }
    juce::Slider slider;
private:
    juce::String label;
    Style style;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};
}
