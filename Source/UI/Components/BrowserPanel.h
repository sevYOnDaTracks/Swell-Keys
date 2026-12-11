#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "../../Library/LibraryScanner/LibraryModel.h"
#include <memory>
#include <set>

namespace swellkeys::ui
{
// Left panel: instant search + categories (collapsible) with their instruments, built from the scanned library.
class BrowserPanel : public juce::Component, private juce::ListBoxModel
{
public:
    BrowserPanel();
    void setModel (std::shared_ptr<const LibraryModel>);
    void setSelected (const juce::String& instrumentId);
    std::function<void (const juce::String& id)> onSelect;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Row { bool header = false; int category = -1; int instrument = -1; };
    void rebuild();
    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;

    std::shared_ptr<const LibraryModel> model;
    std::vector<Row> rows;
    std::set<juce::String> collapsed;
    juce::String selected;
    juce::TextEditor search;
    juce::ListBox list;
};
}
