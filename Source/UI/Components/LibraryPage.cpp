#include "LibraryPage.h"
#include "Dialogs.h"
#include "../Theme/SwellKeysLook.h"
#include "../../Utilities/AppPaths.h"
#include "../../Library/LibraryIndexer/LibraryIndex.h"
#include "../../Engine/SampleEngine/InstrumentLoader.h"

namespace swellkeys::ui
{
namespace
{
juce::String plural (int n, const juce::String& one, const juce::String& many) { return juce::String (n) + " " + (n == 1 ? one : many); }
juce::String sizeText (juce::int64 bytes) { return juce::File::descriptionOfSizeInBytes (bytes); }

void sectionTitle (juce::Graphics& g, const juce::String& t, juce::Rectangle<int> r)
{
    g.setColour (colours::champagne);
    drawSpacedText (g, t.toUpperCase(), r.toFloat(), uiFont (12.5f, true), 0.2f, juce::Justification::centredLeft);
}
}

//==============================================================================
// One library folder: name, state, folder, real counts, and its buttons.
class LibraryPage::LibraryRow : public juce::Component
{
public:
    LibraryRow (LibraryPage& p, const LibraryRoot& r) : page (p), root (r)
    {
        title = root.label.isEmpty() ? swell::tr ("Main library", "Bibliothèque principale", "Biblioteca principal") : root.label;
        relocateButton.setTooltip (swell::tr ("Choose the folder where this library is now (instrument ids are kept)", "Choisis le dossier où se trouve maintenant cette bibliothèque (les identifiants des instruments sont conservés)", "Elige la carpeta donde está ahora esta biblioteca (se conservan los identificadores de los instrumentos)"));
        relocateButton.onClick = [this] { page.relocate (root.label, root.folder); };
        addAndMakeVisible (relocateButton);
        showButton.setTooltip (swell::tr ("Show the folder in the Finder", "Afficher le dossier dans le Finder", "Mostrar la carpeta en el Finder"));
        showButton.setEnabled (root.available);
        showButton.onClick = [this] { root.folder.revealToUser(); };
        addAndMakeVisible (showButton);
        if (root.label.isNotEmpty())
        {
            removeButton.setTooltip (swell::tr ("Remove this library from Swell Keys (no file is deleted)", "Retirer cette bibliothèque de Swell Keys (aucun fichier n'est supprimé)", "Quitar esta biblioteca de Swell Keys (no se borra ningún archivo)"));
            removeButton.onClick = [this] { page.removeLibrary (root.label, title); };
            addAndMakeVisible (removeButton);
        }
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (colours::surface);
        g.fillRoundedRectangle (r, 8.0f);
        g.setColour (colours::border);
        g.drawRoundedRectangle (r, 8.0f, 1.0f);

        auto text = getLocalBounds().reduced (14, 8).withTrimmedRight (root.label.isNotEmpty() ? 330 : 226);
        auto line1 = text.removeFromTop (20);
        g.setColour (colours::text);
        g.setFont (uiFont (15.5f, true));
        const int tw = juce::jmin (line1.getWidth() - 110, juce::roundToInt (juce::GlyphArrangement::getStringWidth (uiFont (15.5f, true), title)) + 4);
        g.drawText (title, line1.removeFromLeft (tw), juce::Justification::centredLeft, true);
        line1.removeFromLeft (10);
        const auto pill = line1.removeFromLeft (92).withSizeKeepingCentre (92, 18).toFloat();
        const auto pillColour = root.available ? colours::champagne : colours::danger;
        g.setColour (pillColour.withAlpha (0.15f));
        g.fillRoundedRectangle (pill, 9.0f);
        g.setColour (pillColour);
        g.setFont (uiFont (11.0f, true));
        g.drawText (root.available ? swell::tr ("AVAILABLE", "DISPONIBLE", "DISPONIBLE") : swell::tr ("UNAVAILABLE", "INDISPONIBLE", "NO DISPONIBLE"), pill, juce::Justification::centred);

        g.setColour (colours::textDim);
        g.setFont (uiFont (12.5f));
        const auto path = root.folder == juce::File() ? swell::tr ("No folder chosen", "Aucun dossier choisi", "Ninguna carpeta elegida") : root.folder.getFullPathName();
        g.drawText (path, text.removeFromTop (18), juce::Justification::centredLeft, true);
        g.setColour (colours::text.withAlpha (0.85f));
        g.setFont (uiFont (13.0f));
        const auto counts = root.available
            ? plural (root.instrumentCount, swell::tr ("instrument", "instrument", "instrumento"), swell::tr ("instruments", "instruments", "instrumentos")) + "   "
                  + plural (root.sampleCount, "sample", "samples") + "   " + sizeText (root.totalBytes) + swell::tr (" of audio files", " de fichiers audio", " de archivos de audio")
            : swell::tr ("Folder not found (disk unplugged, moved or renamed): use Relocate...", "Dossier introuvable (disque débranché, déplacé ou renommé) : utilise Déplacer...", "Carpeta no encontrada (disco desconectado, movida o renombrada): usa Reubicar...");
        g.drawText (counts, text.removeFromTop (18), juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12, 16);
        if (root.label.isNotEmpty()) { removeButton.setBounds (r.removeFromRight (96)); r.removeFromRight (8); }
        relocateButton.setBounds (r.removeFromRight (108)); r.removeFromRight (8);
        showButton.setBounds (r.removeFromRight (90));
    }

private:
    LibraryPage& page;
    LibraryRoot root;
    juce::String title;
    juce::TextButton relocateButton { swell::tr ("Relocate...", "Déplacer...", "Reubicar...") }, showButton { swell::tr ("Show", "Afficher", "Mostrar") }, removeButton { swell::tr ("Remove...", "Retirer...", "Quitar...") };
};

//==============================================================================
// Scrollable list of lines with a message when empty.
class LibraryPage::TextList : public juce::Component, private juce::ListBoxModel
{
public:
    explicit TextList (juce::String whenEmpty) : emptyText (std::move (whenEmpty))
    {
        list.setModel (this);
        list.setRowHeight (22);
        list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        addAndMakeVisible (list);
    }
    ~TextList() override { list.setModel (nullptr); }
    void setLines (const juce::StringArray& l)
    {
        if (l == lines) return;
        lines = l;
        list.updateContent();
        list.repaint();
        repaint();
    }
    int size() const { return lines.size(); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (colours::background.withAlpha (0.6f));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (colours::border);
        g.drawRoundedRectangle (r, 6.0f, 1.0f);
        if (lines.isEmpty())
        {
            g.setColour (colours::textDim);
            g.setFont (uiFont (13.5f));
            g.drawFittedText (emptyText, getLocalBounds().reduced (12), juce::Justification::centred, 3);
        }
    }
    void resized() override { list.setBounds (getLocalBounds().reduced (4)); }

private:
    int getNumRows() override { return lines.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool) override
    {
        if (! juce::isPositiveAndBelow (row, lines.size())) return;
        g.setColour (colours::text.withAlpha (0.85f));
        g.setFont (uiFont (12.5f));
        g.drawText (lines[row], 8, 0, w - 12, h, juce::Justification::centredLeft, true);
    }
    juce::String getTooltipForRow (int row) override { return lines[row]; }
    juce::StringArray lines;
    juce::String emptyText;
    juce::ListBox list;
};

//==============================================================================
const juce::Array<int>& LibraryPage::cacheChoicesMB()       { static const juce::Array<int> c { 256, 512, 1024, 2048, 4096 }; return c; }
const juce::Array<int>& LibraryPage::preloadChoicesFrames() { static const juce::Array<int> c { 16384, 32768, 65536, 131072 }; return c; }

LibraryPage::LibraryPage (LibraryService& lib, PresetManager& pm) : library (lib), presets (pm)
{
    closeButton.onClick = [this] { if (onClose) onClose(); };
    addAndMakeVisible (closeButton);

    rowsView.setViewedComponent (&rowsHolder, false);
    rowsView.setScrollBarsShown (true, false);
    rowsView.setScrollBarThickness (8);
    addAndMakeVisible (rowsView);

    importButton.setTooltip (swell::tr ("Add another library folder (its instruments join the browser; no file is copied)", "Ajouter un autre dossier de bibliothèque (ses instruments rejoignent le navigateur ; aucun fichier n'est copié)", "Añadir otra carpeta de biblioteca (sus instrumentos se suman al navegador; no se copia ningún archivo)"));
    importButton.onClick = [this] { importLibrary(); };
    rescanButton.setTooltip (swell::tr ("Read every library folder again (new instruments, removed files)", "Relire tous les dossiers de bibliothèque (nouveaux instruments, fichiers supprimés)", "Volver a leer todas las carpetas de biblioteca (instrumentos nuevos, archivos eliminados)"));
    rescanButton.onClick = [this] { setError ({}); library.rescan(); updateLive ({}); };
    reportButton.setTooltip (swell::tr ("Write the sample mapping of every instrument to a Markdown file and show it", "Écrire le mapping des samples de chaque instrument dans un fichier Markdown et l'afficher", "Escribir el mapeo de samples de cada instrumento en un archivo Markdown y mostrarlo"));
    reportButton.onClick = [this] { writeMappingReport(); };
    forgetButton.setTooltip (swell::tr ("Stop listing the samples that are gone (their files are not needed any more)", "Ne plus lister les samples disparus (leurs fichiers ne sont plus nécessaires)", "Dejar de listar los samples que ya no están (sus archivos ya no hacen falta)"));
    forgetButton.onClick = [this] { library.forgetMissing(); };
    for (auto* b : { &importButton, &rescanButton, &reportButton, &forgetButton }) addAndMakeVisible (b);

    missingList = std::make_unique<TextList> (swell::tr ("No missing sample.", "Aucun sample manquant.", "No falta ningún sample."));
    problemList = std::make_unique<TextList> (swell::tr ("No problem found.", "Aucun problème trouvé.", "No se ha encontrado ningún problema."));
    addAndMakeVisible (*missingList);
    addAndMakeVisible (*problemList);

    cacheBox.setTooltip (swell::tr ("Memory kept for instruments loaded earlier, so switching back to them is instant", "Mémoire gardée pour les instruments chargés plus tôt : y revenir est instantané", "Memoria reservada para los instrumentos cargados antes: volver a ellos es instantáneo"));
    cacheBox.onChange = [this]
    {
        const int mb = cacheBox.getSelectedId();
        if (mb > 0 && mb != library.cacheBudgetMB()) library.setCacheBudgetMB (mb);
    };
    streamingBox.addItem (swell::tr ("Off - every sample in memory", "Désactivé - tous les samples en mémoire", "Desactivado - todos los samples en memoria"), 1);
    streamingBox.addItem (swell::tr ("Auto - stream very large instruments", "Auto - streaming des très gros instruments", "Auto - streaming de instrumentos muy grandes"), 2);
    streamingBox.addItem (swell::tr ("Always - stream from disk", "Toujours - streaming depuis le disque", "Siempre - streaming desde el disco"), 3);
    streamingBox.setTooltip (swell::tr ("Disk streaming keeps only the start of each sample in memory and reads the rest while it plays", "Le streaming garde seulement le début de chaque sample en mémoire et lit le reste pendant la lecture", "El streaming solo guarda en memoria el inicio de cada sample y lee el resto mientras suena"));
    auto applyStreaming = [this]
    {
        const int s = streamingBox.getSelectedId();
        const int frames = preloadBox.getSelectedId();
        if (s <= 0 || frames <= 0) return;
        const auto mode = s == 1 ? StreamingMode::off : s == 3 ? StreamingMode::always : StreamingMode::automatic;
        if (mode != library.streamingMode() || frames != library.preloadFrames()) library.setStreaming (mode, frames);
        updatePerformanceBoxes();
    };
    streamingBox.onChange = applyStreaming;
    preloadBox.setTooltip (swell::tr ("Audio kept in memory from the start of each streamed sample", "Audio gardé en mémoire au début de chaque sample en streaming", "Audio guardado en memoria del inicio de cada sample en streaming"));
    preloadBox.onChange = applyStreaming;
    for (auto* c : { &cacheBox, &streamingBox, &preloadBox }) addAndMakeVisible (c);

    refresh();
}

LibraryPage::~LibraryPage() = default;

void LibraryPage::updatePerformanceBoxes()
{
    const int mb = library.cacheBudgetMB();
    auto cacheItems = cacheChoicesMB();
    if (! cacheItems.contains (mb)) { cacheItems.add (mb); cacheItems.sort(); }   // value set elsewhere (Settings.json)
    cacheBox.clear (juce::dontSendNotification);
    for (int c : cacheItems) cacheBox.addItem (c >= 1024 ? juce::String (c / 1024.0, c % 1024 == 0 ? 0 : 1) + " GB" : juce::String (c) + " MB", c);
    cacheBox.setSelectedId (mb, juce::dontSendNotification);

    const auto mode = library.streamingMode();
    streamingBox.setSelectedId (mode == StreamingMode::off ? 1 : mode == StreamingMode::always ? 3 : 2, juce::dontSendNotification);

    const int frames = library.preloadFrames();
    auto preloadItems = preloadChoicesFrames();
    if (! preloadItems.contains (frames)) { preloadItems.add (frames); preloadItems.sort(); }
    preloadBox.clear (juce::dontSendNotification);
    for (int f : preloadItems)
        preloadBox.addItem (juce::String (f) + " " + swell::tr ("frames", "frames", "frames") + "  (" + juce::String (juce::roundToInt (f / 48.0)) + " " + swell::tr ("ms at 48 kHz", "ms à 48 kHz", "ms a 48 kHz") + ")", f);
    preloadBox.setSelectedId (frames, juce::dontSendNotification);
    preloadBox.setEnabled (mode != StreamingMode::off);

    const auto above = library.loadOptions().streamAboveBytes;
    streamingHelp = mode == StreamingMode::off ? swell::tr ("Every sample is decoded into memory.", "Chaque sample est décodé en mémoire.", "Cada sample se decodifica en memoria.")
                  : mode == StreamingMode::always ? swell::tr ("Every long sample plays from the disk; only its start stays in memory.", "Chaque sample long est lu depuis le disque ; seul son début reste en mémoire.", "Cada sample largo suena desde el disco; solo su inicio queda en memoria.")
                  : swell::tr ("Instruments bigger than ", "Les instruments de plus de ", "Los instrumentos de más de ") + sizeText (above) + swell::tr (" once decoded play from the disk.", " une fois décodés sont lus depuis le disque.", " una vez decodificados suenan desde el disco.");
    streamingHelp << swell::tr (" Applies to instruments loaded from now on.", " S'applique aux instruments chargés à partir de maintenant.", " Se aplica a los instrumentos cargados a partir de ahora.");
}

void LibraryPage::refresh()
{
    auto m = library.model();
    rows.clear();
    for (auto& r : m->roots)
        rowsHolder.addAndMakeVisible (rows.add (new LibraryRow (*this, r)));
    if (m->roots.empty())
    {
        // Nothing scanned yet: the main library as the settings know it.
        LibraryRoot r;
        r.folder = library.root();
        r.available = r.folder.isDirectory();
        rowsHolder.addAndMakeVisible (rows.add (new LibraryRow (*this, r)));
    }

    juce::int64 decoded = 0;
    for (auto& i : m->instruments) decoded += estimateDecodedBytes (i);
    totalsText = plural ((int) m->instruments.size(), swell::tr ("instrument", "instrument", "instrumento"), swell::tr ("instruments", "instruments", "instrumentos")) + "   "
               + plural (m->totalSamples, "sample", "samples") + "   "
               + plural (presets.count(), "preset", "presets") + "   " + sizeText (decoded) + swell::tr (" decoded", " décodés", " decodificados");
    if (m->scannedAt != juce::Time()) totalsText << "   (" << swell::tr ("scanned ", "analysé le ", "analizado el ") << m->scannedAt.toString (false, true, false) << ")";

    missingList->setLines (m->missingFiles);
    forgetButton.setEnabled (! m->missingFiles.isEmpty());
    juce::StringArray problems (m->problems);
    problems.addArray (presets.problems());
    problemList->setLines (problems);

    updatePerformanceBoxes();
    resized();
    repaint();
}

void LibraryPage::updateLive (const Live& s)
{
    const bool scanning = library.isScanning();
    if (scanning != wasScanning || rescanButton.isEnabled() == scanning)
    {
        wasScanning = scanning;
        rescanButton.setButtonText (scanning ? swell::tr ("Scanning...", "Analyse...", "Analizando...") : swell::tr ("Rescan Library", "Analyser à nouveau", "Volver a analizar"));
        rescanButton.setEnabled (! scanning);
    }
    juce::String live;
    live << swell::tr ("Active streams: ", "Flux actifs : ", "Flujos activos: ") << s.activeStreams << "  (" << swell::tr ("this instance: ", "cette instance : ", "esta instancia: ") << s.heldByThisInstance << ")\n"
         << swell::tr ("Underruns: ", "Sous-alimentations : ", "Subdesbordamientos: ") << s.underruns << "\n"
         << swell::tr ("No free channel: ", "Aucun canal libre : ", "Sin canal libre: ") << s.exhausted << "\n"
         << swell::tr ("Read errors: ", "Erreurs de lecture : ", "Errores de lectura: ") << s.readErrors << "\n"
         << swell::tr ("Streaming buffers in memory: ", "Tampons de streaming en mémoire : ", "Búferes de streaming en memoria: ") << (s.ringBytes > 0 ? sizeText ((juce::int64) s.ringBytes) : swell::tr ("none (not used yet)", "aucun (pas encore utilisés)", "ninguno (aún sin usar)"));
    const auto cache = swell::tr ("In memory now: ", "En mémoire : ", "En memoria: ") + sizeText ((juce::int64) library.cachedBytes()) + swell::tr (" of ", " sur ", " de ") + sizeText ((juce::int64) library.cacheBudgetBytes());
    if (live != liveText || cache != cacheText)
    {
        liveText = live;
        cacheText = cache;
        repaint (liveArea.getUnion (cacheInfoArea));
    }
}

void LibraryPage::setError (const juce::String& e)
{
    errorText = e;
    repaint (errorArea);
}

void LibraryPage::relocate (const juce::String& label, const juce::File& current)
{
    const auto start = current.isDirectory() ? current : current.getParentDirectory().isDirectory() ? current.getParentDirectory()
                                                                                                    : juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    chooser = std::make_unique<juce::FileChooser> (label.isEmpty() ? swell::tr ("Choose the folder of the main library", "Choisis le dossier de la bibliothèque principale", "Elige la carpeta de la biblioteca principal")
                                                                   : swell::tr ("Choose the new folder of ", "Choisis le nouveau dossier de ", "Elige la nueva carpeta de ") + label, start, "", true);
    juce::Component::SafePointer<LibraryPage> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [safe, label] (const juce::FileChooser& fc)
    {
        auto* p = safe.getComponent();
        const auto dir = fc.getResult();
        if (p == nullptr || ! dir.isDirectory()) return;
        p->setError (p->library.relocateLibrary (label, dir) ? juce::String() : p->library.lastError());
    });
}

void LibraryPage::removeLibrary (const juce::String& label, const juce::String& title)
{
    juce::Component::SafePointer<LibraryPage> safe (this);
    dialogs::confirm (dialogs::hostFor (*this), swell::tr ("Remove Library", "Retirer la bibliothèque", "Quitar biblioteca"),
                      swell::tr ("Remove \"", "Retirer « ", "¿Quitar «") + title
                          + swell::tr ("\" from Swell Keys? Its instruments leave the browser. No file is deleted: Import Library adds it back.", " » de Swell Keys ? Ses instruments quittent le navigateur. Aucun fichier n'est supprimé : Importer une bibliothèque la rajoute.", "» de Swell Keys? Sus instrumentos salen del navegador. No se borra ningún archivo: Importar biblioteca la vuelve a añadir."),
                      swell::tr ("Remove", "Retirer", "Quitar"), [safe, label]
                      {
                          if (auto* p = safe.getComponent())
                              p->setError (p->library.removeLibrary (label) ? juce::String() : p->library.lastError());
                      });
}

void LibraryPage::importLibrary()
{
    chooser = std::make_unique<juce::FileChooser> (swell::tr ("Choose a library folder to import", "Choisis un dossier de bibliothèque à importer", "Elige una carpeta de biblioteca para importar"), juce::File::getSpecialLocation (juce::File::userHomeDirectory), "", true);
    juce::Component::SafePointer<LibraryPage> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [safe] (const juce::FileChooser& fc)
    {
        auto* p = safe.getComponent();
        const auto dir = fc.getResult();
        if (p == nullptr || ! dir.isDirectory()) return;
        p->setError (p->library.importLibrary (dir).isNotEmpty() ? juce::String() : p->library.lastError());
    });
}

void LibraryPage::writeMappingReport()
{
    auto report = paths::supportFolder().getChildFile ("Mapping Report.md");
    if (report.replaceWithText (LibraryIndex::mappingReport (*library.model())))
    {
        setError ({});
        report.revealToUser();
    }
    else
        setError (swell::tr ("Could not write ", "Impossible d'écrire ", "No se pudo escribir ") + report.getFullPathName());
}

//==============================================================================
void LibraryPage::paint (juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat();
    g.setColour (colours::panel);
    g.fillRoundedRectangle (bounds, 12.0f);
    g.setColour (colours::champagne.withAlpha (0.35f));
    g.drawRoundedRectangle (bounds.reduced (0.5f), 12.0f, 1.0f);

    g.setColour (colours::text);
    drawSpacedText (g, swell::tr ("Library & Settings", "Bibliothèque et réglages", "Biblioteca y ajustes"), titleArea.toFloat(), displayFont (24.0f), 0.01f, juce::Justification::centredLeft);

    sectionTitle (g, swell::tr ("Libraries", "Bibliothèques", "Bibliotecas"), librariesHeader);
    if (errorText.isNotEmpty())
    {
        g.setColour (colours::danger);
        g.setFont (uiFont (13.5f));
        g.drawFittedText (errorText, errorArea, juce::Justification::centredLeft, 2);
    }
    g.setColour (colours::text.withAlpha (0.9f));
    g.setFont (uiFont (14.0f, true));
    g.drawText (swell::tr ("Total   ", "Total   ", "Total   ") + totalsText, totalsArea, juce::Justification::centredLeft, true);

    sectionTitle (g, swell::tr ("Missing samples (", "Samples manquants (", "Samples que faltan (") + juce::String (missingList->size()) + ")", missingHeader);
    sectionTitle (g, swell::tr ("Problems (", "Problèmes (", "Problemas (") + juce::String (problemList->size()) + ")", problemsHeader);

    sectionTitle (g, swell::tr ("Performance", "Performances", "Rendimiento"), perfArea.withHeight (26));
    g.setColour (colours::textDim);
    g.setFont (uiFont (13.0f, true));
    g.drawText (swell::tr ("Memory cache", "Cache mémoire", "Caché de memoria"), cacheLabel, juce::Justification::centredLeft);
    g.drawText (swell::tr ("Disk streaming", "Streaming depuis le disque", "Streaming desde disco"), streamingLabel, juce::Justification::centredLeft);
    g.drawText (swell::tr ("Preload", "Préchargement", "Precarga"), preloadLabel, juce::Justification::centredLeft);
    g.setFont (uiFont (13.0f));
    g.setColour (colours::text.withAlpha (0.8f));
    g.drawText (cacheText, cacheInfoArea, juce::Justification::centredLeft, true);
    g.drawFittedText (streamingHelp, streamingHelpArea, juce::Justification::topLeft, 3);

    sectionTitle (g, swell::tr ("Live streaming", "Streaming en direct", "Streaming en directo"), liveArea.withHeight (26));
    g.setColour (colours::text.withAlpha (0.85f));
    g.setFont (uiFont (13.5f));
    auto lines = liveArea.withTrimmedTop (30);
    for (auto& l : juce::StringArray::fromLines (liveText))
        g.drawText (l, lines.removeFromTop (22), juce::Justification::centredLeft, true);
}

void LibraryPage::resized()
{
    auto r = getLocalBounds().reduced (24, 18);
    auto top = r.removeFromTop (40);
    closeButton.setBounds (top.removeFromRight (40));
    titleArea = top;
    r.removeFromTop (10);

    auto right = r.removeFromRight (440);
    r.removeFromRight (28);
    auto left = r;

    librariesHeader = left.removeFromTop (26);
    const int rowH = 74, gap = 6;
    const int n = rows.size();
    auto viewArea = left.removeFromTop (juce::jmin (3, juce::jmax (1, n)) * (rowH + gap));
    rowsView.setBounds (viewArea);
    rowsHolder.setBounds (0, 0, viewArea.getWidth() - (n > 3 ? 10 : 0), n * (rowH + gap));
    for (int i = 0; i < n; ++i) rows[i]->setBounds (0, i * (rowH + gap), rowsHolder.getWidth(), rowH);
    left.removeFromTop (6);
    auto buttons = left.removeFromTop (34);
    importButton.setBounds (buttons.removeFromLeft (170)); buttons.removeFromLeft (10);
    rescanButton.setBounds (buttons.removeFromLeft (160)); buttons.removeFromLeft (10);
    reportButton.setBounds (buttons.removeFromLeft (200));
    errorArea = left.removeFromTop (36).reduced (2, 2);
    totalsArea = left.removeFromTop (26);
    left.removeFromTop (12);

    auto colL = left.removeFromLeft ((left.getWidth() - 20) / 2);
    left.removeFromLeft (20);
    auto colR = left;
    missingHeader = colL.removeFromTop (26);
    forgetButton.setBounds (colL.removeFromBottom (32).removeFromLeft (220));
    colL.removeFromBottom (8);
    missingList->setBounds (colL);
    problemsHeader = colR.removeFromTop (26);
    colR.removeFromBottom (40);
    problemList->setBounds (colR);

    perfArea = right;
    right.removeFromTop (30);
    cacheLabel = right.removeFromTop (20);
    cacheBox.setBounds (right.removeFromTop (32));
    cacheInfoArea = right.removeFromTop (24);
    right.removeFromTop (12);
    streamingLabel = right.removeFromTop (20);
    streamingBox.setBounds (right.removeFromTop (32));
    streamingHelpArea = right.removeFromTop (48).withTrimmedTop (6);
    right.removeFromTop (6);
    preloadLabel = right.removeFromTop (20);
    preloadBox.setBounds (right.removeFromTop (32));
    right.removeFromTop (22);
    liveArea = right;
}
}
