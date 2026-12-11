#include "BrowserPanel.h"
#include "../Theme/SwellKeysLook.h"

namespace swellkeys::ui
{
BrowserPanel::BrowserPanel()
{
    search.setTextToShowWhenEmpty ("Search instruments...", colours::textDim);
    search.setFont (uiFont (15.0f));
    search.setIndents (14, 8);
    search.onTextChange = [this] { rebuild(); };
    search.onEscapeKey = [this] { search.clear(); rebuild(); };
    addAndMakeVisible (search);
    list.setModel (this);
    list.setRowHeight (30);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (list);
}

void BrowserPanel::setModel (std::shared_ptr<const LibraryModel> m)
{
    model = std::move (m);
    rebuild();
}

void BrowserPanel::setSelected (const juce::String& id)
{
    if (id == selected) return;
    selected = id;
    list.repaint();
}

void BrowserPanel::rebuild()
{
    rows.clear();
    if (model != nullptr)
    {
        const auto q = search.getText().trim();
        for (int c = 0; c < (int) model->categories.size(); ++c)
        {
            const auto& cat = model->categories[(size_t) c];
            std::vector<int> matches;
            for (auto i : cat.instruments)
            {
                const auto& inst = model->instruments[(size_t) i];
                if (q.isEmpty() || inst.displayName.containsIgnoreCase (q) || cat.display.containsIgnoreCase (q)
                    || inst.tags.joinIntoString (" ").containsIgnoreCase (q))
                    matches.push_back (i);
            }
            if (matches.empty()) continue;
            rows.push_back ({ true, c, -1 });
            if (q.isEmpty() && collapsed.count (cat.folder) > 0) continue;
            for (auto i : matches) rows.push_back ({ false, c, i });
        }
    }
    list.updateContent();
    list.repaint();
}

void BrowserPanel::paint (juce::Graphics& g)
{
    g.setColour (colours::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 10.0f);
    g.setColour (colours::border.withAlpha (0.7f));
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 10.0f, 1.0f);
    if (model != nullptr && model->instruments.empty())
    {
        g.setColour (colours::textDim);
        g.setFont (uiFont (14.0f));
        g.drawFittedText ("No instrument found.\nUse the gear menu: Locate Library...", getLocalBounds().reduced (20).withTrimmedTop (70), juce::Justification::centredTop, 4);
    }
}

void BrowserPanel::resized()
{
    auto r = getLocalBounds().reduced (12);
    search.setBounds (r.removeFromTop (38));
    r.removeFromTop (10);
    list.setBounds (r);
}

void BrowserPanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size()) || model == nullptr) return;
    const auto& rw = rows[(size_t) row];
    const auto& cat = model->categories[(size_t) rw.category];
    if (rw.header)
    {
        const bool open = collapsed.count (cat.folder) == 0 || search.getText().isNotEmpty();
        juce::Path tri;
        const float cx = 10.0f, cy = (float) h * 0.5f;
        if (open) tri.addTriangle (cx - 4, cy - 2, cx + 4, cy - 2, cx, cy + 3);
        else      tri.addTriangle (cx - 2, cy - 4, cx - 2, cy + 4, cx + 3, cy);
        g.setColour (colours::champagne);
        g.fillPath (tri);
        g.setColour (colours::text);
        drawSpacedText (g, cat.display.toUpperCase(), { 24.0f, 0.0f, (float) w - 70.0f, (float) h }, uiFont (13.5f, true), 0.14f, juce::Justification::centredLeft);
        g.setColour (colours::textDim);
        g.setFont (uiFont (12.5f));
        g.drawText (juce::String ((int) cat.instruments.size()), w - 40, 0, 30, h, juce::Justification::centredRight);
        return;
    }
    const auto& inst = model->instruments[(size_t) rw.instrument];
    const bool isSel = inst.id == selected;
    if (isSel)
    {
        g.setColour (colours::champagne.withAlpha (0.16f));
        g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, 2.0f, (float) w - 4.0f, (float) h - 4.0f), 6.0f);
        g.setColour (colours::champagne);
        g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, 7.0f, 2.5f, (float) h - 14.0f), 1.0f);
    }
    g.setColour (isSel ? colours::glow : colours::text.withAlpha (0.88f));
    g.setFont (uiFont (14.5f, isSel));
    g.drawText (inst.displayName, 34, 0, w - 44, h, juce::Justification::centredLeft);
}

void BrowserPanel::listBoxItemClicked (int row, const juce::MouseEvent&)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size()) || model == nullptr) return;
    const auto rw = rows[(size_t) row];
    if (rw.header)
    {
        const auto& folder = model->categories[(size_t) rw.category].folder;
        if (collapsed.count (folder)) collapsed.erase (folder); else collapsed.insert (folder);
        rebuild();
        return;
    }
    selected = model->instruments[(size_t) rw.instrument].id;
    list.repaint();
    if (onSelect) onSelect (selected);
}
}
