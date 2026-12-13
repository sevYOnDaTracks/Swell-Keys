#include "BrowserPanel.h"
#include "Dialogs.h"
#include "../Theme/SwellKeysLook.h"

namespace swellkeys::ui
{
namespace
{
juce::String viewName (PresetManager::View v)
{
    switch (v)
    {
        case PresetManager::View::library:    return swell::tr ("Library", "Bibliothèque", "Biblioteca");
        case PresetManager::View::favourites: return swell::tr ("Favourites", "Favoris", "Favoritos");
        case PresetManager::View::recent:     return swell::tr ("Recent", "Récents", "Recientes");
        case PresetManager::View::user:       return swell::tr ("User", "Utilisateur", "Usuario");
    }
    return {};
}

constexpr int kStarWidth = 30;
constexpr float kThumbFocusY = 0.45f, kThumbZoom = 1.4f;   // category thumbnails: closer on the instrument
// Display only (rows are grouped by it inside this window); the language is fixed for the process.
const juce::String& uncategorised() { static const auto s = swell::tr ("Uncategorised", "Sans catégorie", "Sin categoría"); return s; }
}

//==============================================================================
// Four segments: Library / Favourites / Recent / User.
class BrowserPanel::ViewTabs : public juce::Component
{
public:
    explicit ViewTabs (BrowserPanel& o) : owner (o) {}

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (colours::surface);
        g.fillRoundedRectangle (r, 7.0f);
        g.setColour (colours::border);
        g.drawRoundedRectangle (r, 7.0f, 1.0f);
        for (int i = 0; i < 4; ++i)
        {
            const auto seg = segment (i);
            const bool on = (int) owner.view == i;
            const bool over = hover == i;
            if (on)
            {
                g.setColour (colours::champagne.withAlpha (0.18f));
                g.fillRoundedRectangle (seg.reduced (2.0f), 5.0f);
                g.setColour (colours::champagne.withAlpha (0.8f));
                g.drawRoundedRectangle (seg.reduced (2.0f), 5.0f, 1.0f);
            }
            g.setColour (on ? colours::glow : over ? colours::text : colours::textDim);
            g.setFont (uiFont (12.5f, true));
            g.drawText (viewName ((PresetManager::View) i), seg, juce::Justification::centred, false);
        }
    }
    void mouseMove (const juce::MouseEvent& e) override { setHover (indexAt (e.x)); }
    void mouseExit (const juce::MouseEvent&) override   { setHover (-1); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        const int i = indexAt (e.x);
        if (i >= 0 && contains (e.getPosition())) owner.setView ((PresetManager::View) i);
    }

private:
    juce::Rectangle<float> segment (int i) const
    {
        const float w = (float) getWidth() / 4.0f;
        return { w * (float) i, 0.0f, w, (float) getHeight() };
    }
    int indexAt (int x) const { return juce::jlimit (0, 3, (int) ((float) x / ((float) getWidth() / 4.0f))); }
    void setHover (int i) { if (i != hover) { hover = i; repaint(); } }
    BrowserPanel& owner;
    int hover = -1;
};

//==============================================================================
// Multi-select list of every tag, shown in a call-out box under the Tags button.
class BrowserPanel::TagPicker : public juce::Component, private juce::ListBoxModel
{
public:
    TagPicker (juce::StringArray all, juce::StringArray chosen, std::function<void (const juce::StringArray&)> changed)
        : tags (std::move (all)), selected (std::move (chosen)), onChange (std::move (changed))
    {
        for (auto& t : selected) tags.addIfNotAlreadyThere (t, true);   // a chosen tag no preset has any more
        list.setModel (this);
        list.setRowHeight (28);
        list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        addAndMakeVisible (list);
        clear.onClick = [this] { selected.clear(); list.repaint(); notify(); };
        addAndMakeVisible (clear);
        const int listH = tags.isEmpty() ? 70 : juce::jmin (10, tags.size()) * 28;
        setSize (250, listH + 48);
    }

    void paint (juce::Graphics& g) override
    {
        if (! tags.isEmpty()) return;
        g.setColour (colours::textDim);
        g.setFont (uiFont (13.5f));
        g.drawFittedText (swell::tr ("No tags yet. Right-click a preset and choose Edit Tags... to add some.", "Pas encore de tags. Fais un clic droit sur un preset et choisis Modifier les tags... pour en ajouter.", "Aún no hay etiquetas. Haz clic derecho en un preset y elige Editar etiquetas... para añadirlas."),
                          getLocalBounds().reduced (12).withTrimmedBottom (40), juce::Justification::centred, 3);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (6);
        clear.setBounds (r.removeFromBottom (32).reduced (0, 2));
        r.removeFromBottom (4);
        list.setBounds (r);
        clear.setEnabled (! selected.isEmpty());
    }

private:
    int getNumRows() override { return tags.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool) override
    {
        if (! juce::isPositiveAndBelow (row, tags.size())) return;
        const bool on = selected.contains (tags[row], true);
        auto box = juce::Rectangle<float> (8.0f, (float) h * 0.5f - 7.0f, 14.0f, 14.0f);
        g.setColour (on ? colours::champagne : colours::border);
        g.drawRoundedRectangle (box, 3.0f, 1.2f);
        if (on)
        {
            juce::Path tick;
            tick.startNewSubPath (box.getX() + 3.0f, box.getCentreY());
            tick.lineTo (box.getX() + 6.0f, box.getBottom() - 3.5f);
            tick.lineTo (box.getRight() - 3.0f, box.getY() + 3.5f);
            g.strokePath (tick, juce::PathStrokeType (1.8f));
        }
        g.setColour (on ? colours::glow : colours::text);
        g.setFont (uiFont (14.0f, on));
        g.drawText (tags[row], 32, 0, w - 38, h, juce::Justification::centredLeft);
    }
    void listBoxItemClicked (int row, const juce::MouseEvent&) override
    {
        if (! juce::isPositiveAndBelow (row, tags.size())) return;
        if (selected.contains (tags[row], true)) selected.removeString (tags[row], true);
        else selected.add (tags[row]);
        list.repaint();
        notify();
    }
    void notify()
    {
        clear.setEnabled (! selected.isEmpty());
        if (onChange) onChange (selected);
    }

    juce::StringArray tags, selected;
    std::function<void (const juce::StringArray&)> onChange;
    juce::ListBox list;
    juce::TextButton clear { swell::tr ("Clear tag filter", "Effacer le filtre", "Borrar el filtro") };
};

//==============================================================================
BrowserPanel::BrowserPanel (PresetManager& pm) : presets (pm)
{
    tabs = std::make_unique<ViewTabs> (*this);
    addAndMakeVisible (*tabs);

    search.setTextToShowWhenEmpty (swell::tr ("Search presets...", "Chercher un preset...", "Buscar presets..."), colours::textDim);
    search.setFont (uiFont (15.0f));
    search.setIndents (14, 8);
    search.onTextChange = [this] { rebuildRows(); };
    search.onEscapeKey = [this] { search.clear(); rebuildRows(); };
    addAndMakeVisible (search);

    categoryBox.setTooltip (swell::tr ("Show one category", "Afficher une seule catégorie", "Mostrar una sola categoría"));
    categoryBox.onChange = [this]
    {
        if (updatingCategories) return;
        category = categoryBox.getSelectedId() > 1 ? categoryBox.getText() : juce::String();
        rebuildRows();
    };
    addAndMakeVisible (categoryBox);

    tagsButton.setTooltip (swell::tr ("Show presets that have every chosen tag", "Afficher les presets qui ont tous les tags choisis", "Mostrar los presets que tienen todas las etiquetas elegidas"));
    tagsButton.onClick = [this] { showTagPicker(); };
    addAndMakeVisible (tagsButton);

    list.setModel (this);
    list.setRowHeight (30);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (list);
    refresh();
}

BrowserPanel::~BrowserPanel()
{
    list.setModel (nullptr);
}

PresetManager::Filter BrowserPanel::getFilter() const
{
    PresetManager::Filter f;
    f.view = view;
    f.text = search.getText().trim();
    f.category = category;
    f.tags = tagFilter;
    return f;
}

bool BrowserPanel::isGrouped() const
{
    return view == PresetManager::View::library && search.getText().trim().isEmpty();
}

void BrowserPanel::refresh()
{
    updateCategoryBox();
    updateTagsButton();
    rebuildRows();
}

void BrowserPanel::updateCategoryBox()
{
    const auto cats = presets.categories();
    juce::StringArray items { swell::tr ("All categories", "Toutes les catégories", "Todas las categorías") };
    items.addArray (cats);
    bool same = categoryBox.getNumItems() == items.size();
    for (int i = 0; same && i < items.size(); ++i) same = categoryBox.getItemText (i) == items[i];
    const juce::ScopedValueSetter<bool> svs (updatingCategories, true);
    if (! same)
    {
        categoryBox.clear (juce::dontSendNotification);
        categoryBox.addItemList (items, 1);
    }
    const int index = category.isEmpty() ? 0 : items.indexOf (category, true);
    if (index < 0) category.clear();   // the category is gone (library removed...)
    categoryBox.setSelectedItemIndex (juce::jmax (0, index), juce::dontSendNotification);
}

void BrowserPanel::updateTagsButton()
{
    const auto tagsWord = swell::tr ("Tags", "Tags", "Etiquetas");
    tagsButton.setButtonText (tagFilter.isEmpty() ? tagsWord : tagsWord + " (" + juce::String (tagFilter.size()) + ")");
    tagsButton.setToggleState (! tagFilter.isEmpty(), juce::dontSendNotification);
}

void BrowserPanel::rebuildRows()
{
    const auto filter = getFilter();
    const auto result = presets.query (filter);
    entries.clear();
    entries.reserve (result.size());
    for (auto* p : result)
    {
        Entry e;
        e.key = p->key; e.name = p->name; e.category = p->categoryDisplay; e.categoryFolder = p->categoryFolder; e.instrumentId = p->instrumentId;
        e.description = p->description; e.tags = p->tags; e.source = p->source; e.file = p->file; e.available = p->instrumentAvailable;
        entries.push_back (std::move (e));
    }
    resultCount = (int) entries.size();

    rows.clear();
    groupedOrder.clear();
    if (isGrouped())
    {
        // Category by category, in the library's order (categories only known from preset files come after).
        auto order = presets.categories();
        for (auto& e : entries)
            if (! order.contains (e.category.isEmpty() ? uncategorised() : e.category, true))
                order.add (e.category.isEmpty() ? uncategorised() : e.category);
        for (auto& cat : order)
        {
            std::vector<int> members;
            for (int i = 0; i < (int) entries.size(); ++i)
            {
                const auto& c = entries[(size_t) i].category;
                if ((c.isEmpty() ? uncategorised() : c).equalsIgnoreCase (cat)) members.push_back (i);
            }
            if (members.empty()) continue;
            // Thumbnail: the category's illustration (its folder name, then its display name; one that cannot be
            // decoded is skipped), scaled below so that painting the list only draws it.
            const auto thumb = art->resolveCategory (entries[(size_t) members.front()].categoryFolder, cat);
            rows.push_back ({ true, cat, (int) members.size(), -1, thumb });
            for (int i : members) groupedOrder.push_back (entries[(size_t) i]);
            if (collapsed.count (cat) > 0) continue;
            for (int i : members) rows.push_back ({ false, cat, 0, i, {} });
        }
    }
    else
        for (int i = 0; i < (int) entries.size(); ++i) rows.push_back ({ false, entries[(size_t) i].category, 0, i, {} });

    prepareThumbnails();
    list.updateContent();
    list.repaint();
    repaint (countArea);
    repaint();
}

void BrowserPanel::prepareThumbnails()
{
    const auto t = thumbnailArea (list.getRowHeight());
    const float sc = pixelScale();
    for (auto& r : rows)
        if (r.header && r.art.isNotEmpty())
            art->getCover (r.art, juce::roundToInt (t.getWidth() * sc), juce::roundToInt (t.getHeight() * sc), 0.5f, kThumbFocusY, kThumbZoom);
}

void BrowserPanel::parentHierarchyChanged()
{
    // Placed in the editor (its scale) and later on screen (the display's): the thumbnails at that size.
    juce::Component::SafePointer<BrowserPanel> safe (this);
    juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->prepareThumbnails(); });
}

juce::Rectangle<float> BrowserPanel::thumbnailArea (int rowHeight) const
{
    return { 22.0f, 4.0f, 46.0f, (float) rowHeight - 8.0f };
}

float BrowserPanel::pixelScale() const
{
    float s = juce::Component::getApproximateScaleFactorForComponent (const_cast<BrowserPanel*> (this));
    if (isShowing())
        if (auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds()))
            s *= (float) d->scale;
    return s;
}

juce::String BrowserPanel::headerIllustration (const juce::String& categoryDisplay) const
{
    for (auto& r : rows) if (r.header && r.category == categoryDisplay) return r.art;
    return {};
}

void BrowserPanel::collapseAllGroups (bool collapse)
{
    collapsed.clear();
    if (collapse)
        for (auto& r : rows) if (r.header) collapsed.insert (r.category);
    rebuildRows();
}

int BrowserPanel::rowForKey (const juce::String& key) const
{
    for (int i = 0; i < (int) rows.size(); ++i)
        if (! rows[(size_t) i].header && entries[(size_t) rows[(size_t) i].entry].key == key) return i;
    return -1;
}

void BrowserPanel::setCurrentKey (const juce::String& key)
{
    if (key == currentKey) return;
    currentKey = key;
    // Open the group of the current preset, then show it.
    if (isGrouped())
    {
        juce::String group;
        for (auto& e : entries)
            if (e.key == key) { group = e.category.isEmpty() ? uncategorised() : e.category; break; }
        if (group.isNotEmpty() && collapsed.erase (group) > 0) rebuildRows();
    }
    const int row = rowForKey (key);
    if (row >= 0) list.scrollToEnsureRowIsOnscreen (row);
    list.repaint();
}

juce::StringArray BrowserPanel::getVisibleKeys() const
{
    juce::StringArray keys;
    for (auto& r : rows) if (! r.header) keys.add (entries[(size_t) r.entry].key);
    return keys;
}

juce::String BrowserPanel::relativeKey (const juce::String& current, int delta) const
{
    if (! isGrouped()) return presets.relative (current, delta, getFilter());
    if (groupedOrder.empty()) return {};
    const int n = (int) groupedOrder.size();
    int index = -1;
    for (int i = 0; i < n; ++i) if (groupedOrder[(size_t) i].key == current) { index = i; break; }
    if (index < 0) return groupedOrder[delta < 0 ? (size_t) (n - 1) : 0].key;
    return groupedOrder[(size_t) (((index + delta) % n + n) % n)].key;
}

void BrowserPanel::setView (PresetManager::View v)
{
    if (v == view) return;
    view = v;
    tabs->repaint();
    rebuildRows();
    const int row = rowForKey (currentKey);
    if (row >= 0) list.scrollToEnsureRowIsOnscreen (row);
}

void BrowserPanel::setSearchText (const juce::String& t)  { search.setText (t, juce::dontSendNotification); rebuildRows(); }
void BrowserPanel::setCategory (const juce::String& c)    { category = c; updateCategoryBox(); rebuildRows(); }
void BrowserPanel::setTagFilter (const juce::StringArray& t) { tagFilter = t; updateTagsButton(); rebuildRows(); }

void BrowserPanel::showTagPicker()
{
    juce::Component::SafePointer<BrowserPanel> safe (this);
    auto picker = std::make_unique<TagPicker> (presets.allTags(), tagFilter, [safe] (const juce::StringArray& chosen)
    {
        if (auto* b = safe.getComponent()) b->setTagFilter (chosen);
    });
    auto& host = dialogs::hostFor (*this);
    juce::CallOutBox::launchAsynchronously (std::move (picker), host.getLocalArea (&tagsButton, tagsButton.getLocalBounds()), &host);
}

void BrowserPanel::showContextMenu (const Entry& e)
{
    const bool user = e.source == PresetSource::user;
    const bool fav = presets.isFavourite (e.key);
    juce::PopupMenu menu;
    menu.addSectionHeader (e.name);
    menu.addItem (1, swell::tr ("Load", "Charger", "Cargar"), e.available || e.source != PresetSource::instrument);
    menu.addItem (2, fav ? swell::tr ("Remove from Favourites", "Retirer des favoris", "Quitar de favoritos") : swell::tr ("Add to Favourites", "Ajouter aux favoris", "Añadir a favoritos"));
    menu.addItem (3, swell::tr ("Edit Tags...", "Modifier les tags...", "Editar etiquetas..."));
    if (user)
    {
        menu.addSeparator();
        menu.addItem (4, swell::tr ("Rename...", "Renommer...", "Renombrar..."));
        menu.addItem (5, swell::tr ("Delete...", "Supprimer...", "Eliminar..."));
    }
    if (e.file != juce::File())
        menu.addItem (6, swell::tr ("Show in Finder", "Afficher dans le Finder", "Mostrar en el Finder"), e.file.existsAsFile());

    juce::Component::SafePointer<BrowserPanel> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&list).withMousePosition(), [safe, e] (int r)
    {
        auto* b = safe.getComponent();
        if (b == nullptr || r == 0) return;
        auto& pm = b->presets;
        auto& host = dialogs::hostFor (*b);
        if (r == 1 && b->onLoad) b->onLoad (e.key);
        else if (r == 2) pm.setFavourite (e.key, ! pm.isFavourite (e.key));
        else if (r == 3)
        {
            dialogs::askForText (host, swell::tr ("Edit Tags", "Modifier les tags", "Editar etiquetas"),
                                 swell::tr ("Your tags for \"", "Tes tags pour « ", "Tus etiquetas para «") + e.name + swell::tr ("\", separated by commas.", " », séparés par des virgules.", "», separadas por comas."),
                                 { { swell::tr ("Tags", "Tags", "Etiquetas"), pm.userTags (e.key).joinIntoString (", ") } }, swell::tr ("Save Tags", "Enregistrer les tags", "Guardar etiquetas"),
                                 [safe, key = e.key] (const juce::StringArray& v)
                                 {
                                     if (auto* bb = safe.getComponent()) bb->presets.setUserTags (key, dialogs::splitTags (v[0]));
                                 });
        }
        else if (r == 4)
        {
            dialogs::askForText (host, swell::tr ("Rename Preset", "Renommer le preset", "Renombrar preset"), {}, { { swell::tr ("Name", "Nom", "Nombre"), e.name } }, swell::tr ("Rename", "Renommer", "Renombrar"), [safe, key = e.key] (const juce::StringArray& v)
            {
                if (auto* bb = safe.getComponent()) bb->renamePreset (key, v[0]);
            });
        }
        else if (r == 5)
        {
            dialogs::confirm (host, swell::tr ("Delete Preset", "Supprimer le preset", "Eliminar preset"),
                              swell::tr ("Move \"", "Mettre « ", "¿Mover «") + e.name + swell::tr ("\" to the Trash?", " » à la corbeille ?", "» a la papelera?"), swell::tr ("Delete", "Supprimer", "Eliminar"), [safe, key = e.key]
            {
                if (auto* bb = safe.getComponent())
                    if (! bb->presets.remove (key))
                        dialogs::inform (dialogs::hostFor (*bb), swell::tr ("Delete Preset", "Supprimer le preset", "Eliminar preset"), bb->presets.lastError());
            });
        }
        else if (r == 6) e.file.revealToUser();
    });
}

bool BrowserPanel::renamePreset (const juce::String& key, const juce::String& newName)
{
    const auto name = newName.trim();
    const auto* before = presets.find (key);
    if (name.isEmpty() || before == nullptr || name == before->name) return false;
    // The preset manager says which key the renamed file has: a file sharing its id with a copy gets a new one, and
    // the copy may then take the old key, so the old key can still exist and be another preset.
    juce::String newKey;
    if (! presets.rename (key, name, &newKey))
    {
        dialogs::inform (dialogs::hostFor (*this), swell::tr ("Rename Preset", "Renommer le preset", "Renombrar preset"), presets.lastError());
        return false;
    }
    if (onRenamed && newKey.isNotEmpty()) onRenamed (key, newKey, name);
    return true;
}

juce::String BrowserPanel::emptyMessage() const
{
    if (! rows.empty()) return {};
    const bool filtered = search.getText().trim().isNotEmpty() || category.isNotEmpty() || ! tagFilter.isEmpty();
    if (filtered) return swell::tr ("No preset matches the search or the filters.", "Aucun preset ne correspond à la recherche ou aux filtres.", "Ningún preset coincide con la búsqueda o los filtros.");
    if (view == PresetManager::View::favourites) return swell::tr ("No favourites yet.\nClick the star of a preset to add it.", "Pas encore de favoris.\nClique sur l'étoile d'un preset pour l'ajouter.", "Aún no hay favoritos.\nHaz clic en la estrella de un preset para añadirlo.");
    if (view == PresetManager::View::recent) return swell::tr ("No preset loaded yet.", "Aucun preset chargé pour l'instant.", "Aún no se ha cargado ningún preset.");
    if (view == PresetManager::View::user) return swell::tr ("No user presets yet.\nUse Save > Save As... in the top bar.", "Pas encore de presets utilisateur.\nUtilise Sauver > Enregistrer sous... dans la barre du haut.", "Aún no hay presets de usuario.\nUsa Guardar > Guardar como... en la barra superior.");
    if (isLibraryScanning && isLibraryScanning()) return swell::tr ("Scanning the library...", "Analyse de la bibliothèque...", "Analizando la biblioteca...");
    return swell::tr ("No instrument found.\nOpen Library & Settings (gear button) to relocate or import a library.", "Aucun instrument trouvé.\nOuvre Bibliothèque et réglages (bouton engrenage) pour déplacer ou importer une bibliothèque.", "No se ha encontrado ningún instrumento.\nAbre Biblioteca y ajustes (botón de engranaje) para reubicar o importar una biblioteca.");
}

//==============================================================================
void BrowserPanel::paint (juce::Graphics& g)
{
    g.setColour (colours::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 10.0f);
    g.setColour (colours::border.withAlpha (0.7f));
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 10.0f, 1.0f);

    g.setColour (colours::textDim);
    g.setFont (uiFont (12.5f));
    g.drawText (juce::String (resultCount) + (resultCount == 1 ? " preset" : " presets"), countArea, juce::Justification::centredLeft);
    if (! tagFilter.isEmpty())
        g.drawText (tagFilter.joinIntoString (", "), countArea.withTrimmedLeft (90), juce::Justification::centredRight);

    if (rows.empty())
    {
        const auto msg = emptyMessage();
        g.setFont (uiFont (14.0f));
        g.drawFittedText (msg, list.getBounds().reduced (16).withHeight (80), juce::Justification::centred, 4);
    }
}

void BrowserPanel::resized()
{
    auto r = getLocalBounds().reduced (12);
    tabs->setBounds (r.removeFromTop (32));
    r.removeFromTop (8);
    search.setBounds (r.removeFromTop (36));
    r.removeFromTop (8);
    auto filters = r.removeFromTop (30);
    tagsButton.setBounds (filters.removeFromRight (88));
    filters.removeFromRight (8);
    categoryBox.setBounds (filters);
    r.removeFromTop (4);
    countArea = r.removeFromTop (22).reduced (4, 0);
    r.removeFromTop (2);
    list.setBounds (r);
}

void BrowserPanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size())) return;
    const auto& rw = rows[(size_t) row];
    if (rw.header)
    {
        const bool open = collapsed.count (rw.category) == 0;
        juce::Path tri;
        const float cx = 10.0f, cy = (float) h * 0.5f;
        if (open) tri.addTriangle (cx - 4, cy - 2, cx + 4, cy - 2, cx, cy + 3);
        else      tri.addTriangle (cx - 2, cy - 4, cx - 2, cy + 4, cx + 3, cy);
        g.setColour (colours::champagne);
        g.fillPath (tri);
        float textX = 24.0f;
        if (rw.art.isNotEmpty())
        {
            // Small rounded thumbnail of the category's illustration (a cache hit: made by prepareThumbnails).
            const auto t = thumbnailArea (h);
            const float sc = g.getInternalContext().getPhysicalPixelScaleFactor();
            const auto img = art->getCover (rw.art, juce::roundToInt (t.getWidth() * sc), juce::roundToInt (t.getHeight() * sc), 0.5f, kThumbFocusY, kThumbZoom);
            if (img.isValid())
            {
                juce::Path clip;
                clip.addRoundedRectangle (t, 4.0f);
                {
                    juce::Graphics::ScopedSaveState ss (g);
                    g.reduceClipRegion (clip);
                    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
                    g.drawImage (img, t, juce::RectanglePlacement::stretchToFit);
                }
                g.setColour (colours::champagne.withAlpha (open ? 0.45f : 0.25f));
                g.strokePath (clip, juce::PathStrokeType (1.0f));
                textX = t.getRight() + 10.0f;
            }
        }
        g.setColour (colours::text);
        drawSpacedText (g, rw.category.toUpperCase(), { textX, 0.0f, (float) w - textX - 46.0f, (float) h }, uiFont (13.5f, true), 0.14f, juce::Justification::centredLeft);
        g.setColour (colours::textDim);
        g.setFont (uiFont (12.5f));
        g.drawText (juce::String (rw.count), w - 44, 0, 34, h, juce::Justification::centredRight);
        return;
    }
    const auto& e = entries[(size_t) rw.entry];
    const bool isSel = e.key == currentKey;
    const bool grouped = isGrouped();
    if (isSel)
    {
        g.setColour (colours::champagne.withAlpha (0.16f));
        g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, 2.0f, (float) w - 4.0f, (float) h - 4.0f), 6.0f);
        g.setColour (colours::champagne);
        g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, 7.0f, 2.5f, (float) h - 14.0f), 1.0f);
    }
    const int left = grouped ? 30 : 14;
    const int nameRight = w - kStarWidth - 4;
    int catWidth = 0;
    if (! grouped && e.category.isNotEmpty())
    {
        catWidth = juce::jmin (96, juce::roundToInt (juce::GlyphArrangement::getStringWidth (uiFont (11.5f), e.category)) + 8);
        g.setColour (colours::textDim.withAlpha (e.available ? 1.0f : 0.5f));
        g.setFont (uiFont (11.5f));
        g.drawText (e.category, nameRight - catWidth, 0, catWidth, h, juce::Justification::centredRight, true);
    }
    auto nameColour = isSel ? colours::glow : colours::text.withAlpha (0.88f);
    if (! e.available) nameColour = colours::textDim.withAlpha (0.55f);
    g.setColour (nameColour);
    g.setFont (uiFont (14.5f, isSel));
    g.drawText (e.name, left, 0, nameRight - catWidth - left - 6, h, juce::Justification::centredLeft, true);

    const bool fav = presets.isFavourite (e.key);
    drawStar (g, juce::Rectangle<float> ((float) (w - kStarWidth), 0.0f, (float) kStarWidth, (float) h).withSizeKeepingCentre (14.0f, 14.0f),
              fav, fav ? colours::glow : colours::textDim.withAlpha (0.45f));
}

void BrowserPanel::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size())) return;
    const auto rw = rows[(size_t) row];
    if (rw.header)
    {
        if (e.mods.isPopupMenu()) return;
        if (collapsed.count (rw.category)) collapsed.erase (rw.category); else collapsed.insert (rw.category);
        rebuildRows();
        return;
    }
    const auto entry = entries[(size_t) rw.entry];
    if (e.mods.isPopupMenu()) { showContextMenu (entry); return; }
    if (e.x >= list.getVisibleRowWidth() - kStarWidth)
    {
        presets.setFavourite (entry.key, ! presets.isFavourite (entry.key));   // the change message refreshes the list
        list.repaintRow (row);
        return;
    }
    if (onLoad) onLoad (entry.key);
}

juce::String BrowserPanel::getTooltipForRow (int row)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size()) || rows[(size_t) row].header) return {};
    const auto& e = entries[(size_t) rows[(size_t) row].entry];
    if (! e.available)
        return swell::tr ("Instrument not installed: ", "Instrument non installé : ", "Instrumento no instalado: ") + e.instrumentId
               + swell::tr (". Relocate or import the library that contains it (gear button).", ". Déplace ou importe la bibliothèque qui le contient (bouton engrenage).", ". Reubica o importa la biblioteca que lo contiene (botón de engranaje).");
    juce::StringArray lines;
    if (e.description.isNotEmpty()) lines.add (e.description);
    if (! e.tags.isEmpty()) lines.add (swell::tr ("Tags: ", "Tags : ", "Etiquetas: ") + e.tags.joinIntoString (", "));
    return lines.joinIntoString ("\n");
}
}
