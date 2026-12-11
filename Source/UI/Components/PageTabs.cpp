#include "PageTabs.h"
#include "../Theme/SwellKeysLook.h"

namespace swellkeys::ui
{
PageTabs::PageTabs() { setRepaintsOnMouseActivity (false); }
PageTabs::~PageTabs() = default;

juce::Rectangle<int> PageTabs::getTabBounds (int i) const
{
    return { i * (kTabWidth + kGap), 0, kTabWidth, kTabHeight };   // the underline sits under it (component >= 32 high)
}

int PageTabs::tabAt (juce::Point<int> p) const
{
    for (int i = 0; i < names.size(); ++i)
        if (getTabBounds (i).contains (p)) return i;
    return -1;
}

void PageTabs::setCurrentTab (int i)
{
    i = juce::jlimit (0, names.size() - 1, i);
    if (i != current) { current = i; repaint(); }
}

void PageTabs::mouseDown (const juce::MouseEvent& e)
{
    const int t = tabAt (e.getPosition());
    if (t >= 0 && onTabClicked != nullptr) onTabClicked (t);
}

void PageTabs::mouseMove (const juce::MouseEvent& e)
{
    const int t = tabAt (e.getPosition());
    if (t != hover) { hover = t; repaint(); }
}

void PageTabs::mouseExit (const juce::MouseEvent&) { hover = -1; repaint(); }

void PageTabs::paint (juce::Graphics& g)
{
    for (int i = 0; i < names.size(); ++i)
    {
        const auto r = getTabBounds (i).toFloat().reduced (0.5f);
        const bool on = i == current;
        g.setColour (on ? colours::champagne.withAlpha (0.16f) : (i == hover ? colours::surface : colours::panel.withAlpha (0.7f)));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (on ? colours::champagne.withAlpha (0.75f) : (i == hover ? colours::champagne.withAlpha (0.45f) : colours::border));
        g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 1.0f);
        g.setColour (on ? colours::glow : (i == hover ? colours::text : colours::textDim));
        drawSpacedText (g, names[i].toUpperCase(), r, uiFont (12.0f, true), 0.22f, juce::Justification::centred);
        if (on)
        {
            // Underline: a short lit bar under the active tab.
            g.setColour (colours::champagne);
            g.fillRoundedRectangle (r.getCentreX() - 18.0f, r.getBottom() + 2.5f, 36.0f, 2.0f, 1.0f);
        }
    }
}
}
