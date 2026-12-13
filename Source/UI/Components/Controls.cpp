#include "Controls.h"
#include "../Theme/SwellKeysLook.h"
#include "SwellLang.h"

namespace swellkeys::ui
{
float spacedTextWidth (const juce::String& t, juce::Font f, float kerning)
{
    return juce::GlyphArrangement::getStringWidth (f.withExtraKerningFactor (kerning), t);
}

//==============================================================================
VerticalSlider::VerticalSlider (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& l)
    : paramId (id), label (l)
{
    slider.setSliderStyle (juce::Slider::LinearVertical);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    slider.setVelocityBasedMode (false);
    addAndMakeVisible (slider);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, slider);
    auto* p = state.getParameter (id);
    slider.setDoubleClickReturnValue (true, (double) state.getParameterRange (id).convertFrom0to1 (p->getDefaultValue()));
    slider.setTooltip (p->getName (64) + swell::tr (" - drag up or down, double-click to reset", " - glisse vers le haut ou le bas, double-clic pour réinitialiser", " - arrastra arriba o abajo, doble clic para restablecer"));
    slider.onValueChange = [this] { repaint(); };
}

VerticalSlider::~VerticalSlider() = default;

void VerticalSlider::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (kTextHeight + 4);
    r.removeFromBottom (kTextHeight + 4);
    slider.setBounds (r.withSizeKeepingCentre (juce::jmax (22, juce::jmin (r.getWidth(), 28)), r.getHeight()));
}

juce::String VerticalSlider::getValueText() const { return const_cast<Track&> (slider).getTextFromValue (slider.getValue()); }

bool VerticalSlider::textFits() const
{
    const auto w = (float) getWidth() + 0.5f;
    return spacedTextWidth (label.toUpperCase(), uiFont (kLabelFont, true), 0.1f) <= w
           && spacedTextWidth (getValueText(), uiFont (kValueFont), 0.0f) <= w;
}

void VerticalSlider::paint (juce::Graphics& g)
{
    const float a = isEnabled() ? 1.0f : 0.45f;
    g.setColour (colours::text.withMultipliedAlpha (a));
    drawSpacedText (g, getValueText(), getLocalBounds().removeFromTop (kTextHeight).toFloat(), uiFont (kValueFont), 0.0f, juce::Justification::centred);
    g.setColour (colours::textDim.withMultipliedAlpha (a));
    drawSpacedText (g, label.toUpperCase(), getLocalBounds().removeFromBottom (kTextHeight).toFloat(), uiFont (kLabelFont, true), 0.1f,
                    juce::Justification::centred);
}

void VerticalSlider::Track::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const float pos = (float) valueToProportionOfLength (getValue());
    const bool hot = isMouseOverOrDragging();
    const float a = isEnabled() ? 1.0f : 0.45f;
    const float thumbH = 12.0f;
    const auto track = juce::Rectangle<float> (7.0f, b.getHeight() - thumbH).withCentre (b.getCentre());
    g.setColour (juce::Colours::black.withAlpha (0.45f * a));
    g.fillRoundedRectangle (track.expanded (1.0f), 3.5f);
    g.setColour (colours::border.withMultipliedAlpha (a));
    g.fillRoundedRectangle (track, 3.0f);
    const float y = track.getBottom() - pos * track.getHeight();
    auto lit = track.withTop (y);
    juce::ColourGradient fill (colours::glow.withMultipliedAlpha (a), 0.0f, track.getY(), colours::champagne.withAlpha (0.55f * a), 0.0f, track.getBottom(), false);
    g.setGradientFill (fill);
    g.fillRoundedRectangle (lit, 3.0f);
    // Ticks either side of the track (0, 25, 50, 75, 100 %).
    g.setColour (colours::border.withAlpha (0.9f * a));
    for (int i = 0; i <= 4; ++i)
    {
        const float ty = track.getBottom() - track.getHeight() * (float) i * 0.25f;
        g.fillRect (track.getX() - 6.0f, ty - 0.5f, 3.0f, 1.0f);
        g.fillRect (track.getRight() + 3.0f, ty - 0.5f, 3.0f, 1.0f);
    }
    // Thumb: a machined cap with a lit line.
    const auto thumb = juce::Rectangle<float> (juce::jmin (b.getWidth() - 2.0f, 24.0f), thumbH).withCentre ({ b.getCentreX(), y });
    g.setColour (juce::Colours::black.withAlpha (0.5f * a));
    g.fillRoundedRectangle (thumb.translated (0.0f, 1.5f), 3.0f);
    juce::ColourGradient cap (juce::Colour (0xff3d4046).withMultipliedAlpha (a), 0.0f, thumb.getY(), juce::Colour (0xff1a1c20).withMultipliedAlpha (a), 0.0f, thumb.getBottom(), false);
    g.setGradientFill (cap);
    g.fillRoundedRectangle (thumb, 3.0f);
    g.setColour ((hot ? colours::glow : colours::champagne).withMultipliedAlpha (a));
    g.drawRoundedRectangle (thumb.reduced (0.5f), 3.0f, hot ? 1.2f : 0.8f);
    g.fillRect (thumb.getX() + 4.0f, thumb.getCentreY() - 0.6f, thumb.getWidth() - 8.0f, 1.2f);
}
}
