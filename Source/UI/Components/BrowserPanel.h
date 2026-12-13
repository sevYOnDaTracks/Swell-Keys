#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "../../Library/PresetManager/PresetManager.h"
#include "../Illustrations.h"
#include "SwellLang.h"
#include <set>

namespace swellkeys::ui
{
// Left panel: the preset browser.
//  - views Library / Favourites / Recent / User, instant search, category and tag filters, real result count;
//  - Library view without search: grouped by collapsible category headers (category order of the library);
//  - each row: name, category (when not grouped), favourite star (a click on the star toggles it without loading),
//    greyed with a tooltip when its instrument is not installed; a click loads the preset;
//  - right-click: favourite, Edit Tags..., and for user presets Rename..., Delete, Show in Finder.
// Message thread only. The owner calls refresh() when the preset manager or the library change.
class BrowserPanel : public juce::Component, private juce::ListBoxModel
{
public:
    explicit BrowserPanel (PresetManager&);
    ~BrowserPanel() override;

    void refresh();                                   // re-runs the query (presets, favourites, tags... changed)
    void setCurrentKey (const juce::String& key);     // the loaded preset: highlighted, scrolled into view
    PresetManager::Filter getFilter() const;
    // Previous / next preset in the order shown (grouped Library view: category by category), wrapping.
    juce::String relativeKey (const juce::String& currentKey, int delta) const;

    std::function<void (const juce::String& key)> onLoad;
    std::function<void (const juce::String& oldKey, const juce::String& newKey, const juce::String& newName)> onRenamed;
    // True while the library has not finished a scan (the list is empty because it is not known yet).
    std::function<bool()> isLibraryScanning;

    // Rename... of the context menu (after its dialog): renames the user preset, then onRenamed with its new key.
    // False (error already shown) when the preset manager refuses.
    bool renamePreset (const juce::String& key, const juce::String& newName);
    // What the empty list says (empty string when the list has rows).
    juce::String emptyMessage() const;

    // Filter state (also used by the tests and the screenshot tool).
    void setView (PresetManager::View);
    PresetManager::View getView() const noexcept { return view; }
    void setSearchText (const juce::String&);
    void setCategory (const juce::String& categoryDisplay);   // "" = all
    void setTagFilter (const juce::StringArray&);
    const juce::StringArray& getTagFilter() const noexcept { return tagFilter; }
    int getResultCount() const noexcept { return resultCount; }
    juce::StringArray getVisibleKeys() const;          // presets in the order shown (collapsed groups excluded)
    bool isGrouped() const;
    // Illustration key drawn as the thumbnail of a category header ("" = none / not a header). Tests.
    juce::String headerIllustration (const juce::String& categoryDisplay) const;
    void collapseAllGroups (bool collapse);           // grouped view: every category folded / unfolded
    // Makes the category thumbnails at the current pixel size (the editor calls it when its scale or display changes),
    // so painting the list only draws them.
    void prepareThumbnails();

    void paint (juce::Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override;

private:
    struct Entry
    {
        juce::String key, name, category, categoryFolder, instrumentId, description;
        juce::StringArray tags;
        PresetSource source = PresetSource::instrument;
        juce::File file;
        bool available = true;
    };
    struct Row { bool header = false; juce::String category; int count = 0; int entry = -1; juce::String art; };

    class ViewTabs;
    class TagPicker;

    void rebuildRows();
    void updateCategoryBox();
    void updateTagsButton();
    void showTagPicker();
    void showContextMenu (const Entry&);
    int rowForKey (const juce::String&) const;
    juce::Rectangle<float> thumbnailArea (int rowHeight) const;
    float pixelScale() const;

    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    juce::String getTooltipForRow (int row) override;

    PresetManager& presets;
    juce::SharedResourcePointer<Illustrations> art;
    PresetManager::View view = PresetManager::View::library;
    juce::String category;
    juce::StringArray tagFilter;
    std::vector<Entry> entries;            // query result (copied: PresetInfo pointers die with the next rebuild)
    std::vector<Entry> groupedOrder;       // grouped view: every entry, category by category, ignoring collapse
    std::vector<Row> rows;
    std::set<juce::String> collapsed;      // category display names
    juce::String currentKey;
    int resultCount = 0;

    std::unique_ptr<ViewTabs> tabs;
    juce::TextEditor search;
    juce::ComboBox categoryBox;
    juce::TextButton tagsButton { swell::tr ("Tags", "Tags", "Etiquetas") };
    juce::ListBox list;
    juce::Rectangle<int> countArea;
    bool updatingCategories = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BrowserPanel)
};
}
