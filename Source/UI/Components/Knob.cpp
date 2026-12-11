#include "Knob.h"
#include "../Theme/SwellKeysLook.h"

namespace swellkeys::ui
{
Knob::Knob (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& l, bool big)
    : Knob (state, id, l, big ? Style::large : Style::standard)
{
}

Knob::Knob (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& l, Style s)
    : label (l), paramId (id), style (s)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, style == Style::compact || style == Style::rack ? 18 : 20);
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
    r.removeFromBottom (style == Style::large ? 0 : (style == Style::compact || style == Style::rack) ? 18 : 22);
    slider.setBounds (r);
}

void Knob::paint (juce::Graphics& g)
{
    if (style == Style::large) return;
    g.setColour (colours::textDim.withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
    const bool small = style == Style::compact || style == Style::rack;
    drawSpacedText (g, label.toUpperCase(), getLocalBounds().removeFromBottom (small ? 16 : 20).toFloat(), labelFont(), labelKerning(),
                    juce::Justification::centred);
}

juce::Font Knob::labelFont() const
{
    return uiFont (style == Style::compact ? 11.0f : style == Style::rack ? 11.5f : 12.0f, true);
}

float Knob::labelKerning() const noexcept
{
    return style == Style::compact ? 0.1f : style == Style::rack ? 0.06f : 0.12f;
}

bool Knob::textFits() const
{
    const float w = (float) getWidth() + 0.5f;
    if (style != Style::large && juce::GlyphArrangement::getStringWidth (labelFont().withExtraKerningFactor (labelKerning()), label.toUpperCase()) > w)
        return false;
    // The value box (font of SwellKeysLook::createSliderTextBox).
    return style == Style::large || juce::GlyphArrangement::getStringWidth (uiFont (13.0f), const_cast<juce::Slider&> (slider).getTextFromValue (slider.getValue())) <= (float) slider.getWidth() + 0.5f;
}
}
