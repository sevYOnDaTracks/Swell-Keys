#include "IconButton.h"
#include "../Theme/SwellKeysLook.h"

namespace swellkeys::ui
{
void IconButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    over = over && isEnabled();
    const bool latched = getToggleState() && icon != Icon::star;   // e.g. the gear while its page is open
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (latched ? colours::champagne.withAlpha (0.18f) : colours::surface.withAlpha (over ? 1.0f : 0.75f));
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (latched ? colours::champagne : over ? colours::champagne.withAlpha (0.7f) : colours::border);
    g.drawRoundedRectangle (r, 8.0f, 1.0f);
    const auto c = r.getCentre().translated (0.0f, down ? 0.5f : 0.0f);
    const float s = juce::jmin (r.getWidth(), r.getHeight()) * 0.22f;
    const auto ink = ! isEnabled() ? colours::textDim.withAlpha (0.5f) : over ? colours::glow : colours::champagne;
    g.setColour (ink);
    juce::Path p;
    switch (icon)
    {
        case Icon::prev: p.startNewSubPath (c.x + s * 0.5f, c.y - s); p.lineTo (c.x - s * 0.5f, c.y); p.lineTo (c.x + s * 0.5f, c.y + s); break;
        case Icon::next: p.startNewSubPath (c.x - s * 0.5f, c.y - s); p.lineTo (c.x + s * 0.5f, c.y); p.lineTo (c.x - s * 0.5f, c.y + s); break;
        case Icon::close:
            p.startNewSubPath (c.x - s * 0.8f, c.y - s * 0.8f); p.lineTo (c.x + s * 0.8f, c.y + s * 0.8f);
            p.startNewSubPath (c.x + s * 0.8f, c.y - s * 0.8f); p.lineTo (c.x - s * 0.8f, c.y + s * 0.8f);
            break;
        case Icon::expand:
            // An arrow leaving a corner: "open in its page".
            p.startNewSubPath (c.x - s * 0.9f, c.y + s * 0.9f); p.lineTo (c.x + s * 0.9f, c.y - s * 0.9f);
            p.startNewSubPath (c.x - s * 0.1f, c.y - s * 0.9f); p.lineTo (c.x + s * 0.9f, c.y - s * 0.9f); p.lineTo (c.x + s * 0.9f, c.y + s * 0.1f);
            break;
        case Icon::gear:
        {
            const float ro = s * 1.25f, ri = s * 0.95f;
            for (int i = 0; i < 16; ++i)
            {
                const float a = juce::MathConstants<float>::twoPi * (float) i / 16.0f;
                const float rr = (i % 2 == 0) ? ro : ri;
                const auto pt = c.getPointOnCircumference (rr, a);
                if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
            }
            p.closeSubPath();
            p.addEllipse (c.x - s * 0.42f, c.y - s * 0.42f, s * 0.84f, s * 0.84f);
            break;
        }
        case Icon::dice:
        {
            p.addRoundedRectangle (c.x - s, c.y - s, s * 2.0f, s * 2.0f, s * 0.35f);
            g.strokePath (p, juce::PathStrokeType (1.6f));
            for (auto d : { juce::Point<float> (-0.45f, -0.45f), juce::Point<float> (0.45f, 0.45f), juce::Point<float> (0, 0) })
                g.fillEllipse (c.x + d.x * s - 1.7f, c.y + d.y * s - 1.7f, 3.4f, 3.4f);
            return;
        }
        case Icon::star:
            drawStar (g, juce::Rectangle<float> (s * 2.6f, s * 2.6f).withCentre (c), getToggleState(), getToggleState() ? colours::glow : ink);
            return;
    }
    g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void MenuButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto& lf = getLookAndFeel();
    lf.drawButtonBackground (g, *this, findColour (buttonColourId), over, down);
    auto r = getLocalBounds();
    auto chevronArea = r.removeFromRight (24).toFloat();
    g.setColour (isEnabled() ? colours::text.withAlpha (over ? 1.0f : 0.85f) : colours::textDim);
    drawSpacedText (g, getButtonText(), r.withTrimmedLeft (8).toFloat(), uiFont (juce::jmin (14.0f, (float) getHeight() * 0.42f), true), 0.1f, juce::Justification::centred);
    juce::Path chevron;
    const auto c = chevronArea.getCentre().translated (-4.0f, 0.0f);
    chevron.startNewSubPath (c.x - 4.0f, c.y - 2.0f); chevron.lineTo (c.x, c.y + 2.0f); chevron.lineTo (c.x + 4.0f, c.y - 2.0f);
    g.setColour (colours::champagne);
    g.strokePath (chevron, juce::PathStrokeType (1.5f));
}
}
