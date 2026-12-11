#include "KeyboardPanel.h"
#include "../Theme/SwellKeysLook.h"

namespace swellkeys::ui
{
SwellKeyboard::SwellKeyboard (juce::MidiKeyboardState& s) : juce::MidiKeyboardComponent (s, juce::MidiKeyboardComponent::horizontalKeyboard)
{
    setAvailableRange (21, 108);
    setScrollButtonsVisible (false);
    setOctaveForMiddleC (4);
    setMidiChannel (1);
    setVelocity (0.8f, true);   // vertical click position sets the velocity
    setWantsKeyboardFocus (false);
}

void SwellKeyboard::setPlayableRange (int l, int h)
{
    if (l == lo && h == hi) return;
    lo = l; hi = h;
    repaint();
}

void SwellKeyboard::resized()
{
    setKeyWidth ((float) getWidth() / 52.0f);   // 52 white keys between A0 and C8
    setBlackNoteLengthProportion (0.62f);
    juce::MidiKeyboardComponent::resized();
}

void SwellKeyboard::drawWhiteNote (int note, juce::Graphics& g, juce::Rectangle<float> area, bool down, bool over, juce::Colour, juce::Colour)
{
    auto r = area.reduced (0.6f, 0.0f);
    const bool ok = playable (note);
    juce::ColourGradient ivory (juce::Colour (ok ? 0xfff5f1e8 : 0xff8e8b85), r.getX(), r.getY(),
                                juce::Colour (ok ? 0xffdcd5c6 : 0xff6f6c67), r.getX(), r.getBottom(), false);
    g.setGradientFill (ivory);
    g.fillRoundedRectangle (r.withTrimmedTop (-4.0f), 3.0f);
    if (down || over)
    {
        g.setColour (down ? colours::champagne.withAlpha (0.85f) : colours::champagne.withAlpha (0.18f));
        g.fillRoundedRectangle (r.withTrimmedTop (r.getHeight() * (down ? 0.0f : 0.6f)).withTrimmedTop (-4.0f), 3.0f);
    }
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.drawLine (r.getRight() + 0.6f, r.getY(), r.getRight() + 0.6f, r.getBottom(), 1.0f);
    if (note % 12 == 0)
    {
        g.setColour (juce::Colour (0xff5d5a55));
        g.setFont (uiFont (juce::jmin (11.0f, r.getWidth() * 0.55f)));
        g.drawText ("C" + juce::String (note / 12 - 1), r.withTrimmedTop (r.getHeight() - 18.0f), juce::Justification::centred);
    }
}

void SwellKeyboard::drawBlackNote (int note, juce::Graphics& g, juce::Rectangle<float> area, bool down, bool over, juce::Colour)
{
    const bool ok = playable (note);
    auto r = area.withTrimmedTop (-2.0f);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillRoundedRectangle (r.translated (1.0f, 1.5f), 2.5f);
    juce::ColourGradient ebony (juce::Colour (ok ? 0xff2a2c30 : 0xff4a4b4e), r.getX(), r.getY(),
                                juce::Colour (ok ? 0xff0d0e10 : 0xff38393b), r.getX(), r.getBottom(), false);
    g.setGradientFill (ebony);
    g.fillRoundedRectangle (r, 2.5f);
    g.setColour (juce::Colours::white.withAlpha (0.08f));
    g.fillRoundedRectangle (r.reduced (r.getWidth() * 0.18f, 0).withHeight (r.getHeight() * 0.85f), 2.0f);
    if (down || over)
    {
        g.setColour (down ? colours::champagne.withAlpha (0.9f) : colours::champagne.withAlpha (0.25f));
        g.fillRoundedRectangle (r.reduced (1.0f), 2.0f);
    }
}
}
