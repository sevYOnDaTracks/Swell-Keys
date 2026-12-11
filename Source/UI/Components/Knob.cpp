#include "Knob.h"
#include "../Theme/SwellKeysLook.h"

namespace swellkeys::ui
{
Knob::Knob (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& l, bool big)
    : Knob (state, id, l, big ? Style::large : Style::standard)
{
}

Knob::Knob (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& l, Style s)
    : label (l), style (s)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, style == Style::compact ? 18 : 20);
    slider.setRotaryParameters (juce::degreesToRadians (225.0f), juce::degreesToRadians (495.0f), true);
    slider.setPopupDisplayEnabled (false, false, nullptr);
    slider.setDoubleClickReturnValue (true, (double) state.getParameterRange (id).convertFrom0to1 (state.getParameter (id)->getDefaultValue()));
    addAndMakeVisible (slider);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, slider);
    slider.setTooltip (state.getParameter (id)->getName (64) + " - double-click to reset");
}

void Knob::resized()
{
    auto r = getLocalBounds();
    r.removeFromBottom (style == Style::large ? 0 : style == Style::compact ? 18 : 22);
    slider.setBounds (r);
}

void Knob::paint (juce::Graphics& g)
{
    if (style == Style::large) return;
    g.setColour (colours::textDim);
    const bool compact = style == Style::compact;
    drawSpacedText (g, label.toUpperCase(), getLocalBounds().removeFromBottom (compact ? 16 : 20).toFloat(),
                    uiFont (compact ? 11.0f : 12.0f, true), compact ? 0.1f : 0.12f, juce::Justification::centred);
}
}
