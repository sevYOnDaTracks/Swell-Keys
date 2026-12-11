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
juce::String plural (int n, const char* one, const char* many) { return juce::String (n) + " " + (n == 1 ? one : many); }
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
        title = root.label.isEmpty() ? juce::String ("Main library") : root.label;
        relocateButton.setTooltip ("Choose the folder where this library is now (instrument ids are kept)");
        relocateButton.onClick = [this] { page.relocate (root.label, root.folder); };
        addAndMakeVisible (relocateButton);
        showButton.setTooltip ("Show the folder in the Finder");
        showButton.setEnabled (root.available);
        showButton.onClick = [this] { root.folder.revealToUser(); };
        addAndMakeVisible (showButton);
        if (root.label.isNotEmpty())
        {
            removeButton.setTooltip ("Remove this library from Swell Keys (no file is deleted)");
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
        g.drawText (root.available ? "AVAILABLE" : "UNAVAILABLE", pill, juce::Justification::centred);

        g.setColour (colours::textDim);
        g.setFont (uiFont (12.5f));
        const auto path = root.folder == juce::File() ? juce::String ("No folder chosen") : root.folder.getFullPathName();
        g.drawText (path, text.removeFromTop (18), juce::Justification::centredLeft, true);
        g.setColour (colours::text.withAlpha (0.85f));
        g.setFont (uiFont (13.0f));
        const auto counts = root.available
            ? plural (root.instrumentCount, "instrument", "instruments") + "   " + plural (root.sampleCount, "sample", "samples") + "   " + sizeText (root.totalBytes) + " of audio files"
            : juce::String ("Folder not found (disk unplugged, moved or renamed): use Relocate...");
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
    juce::TextButton relocateButton { "Relocate..." }, showButton { "Show" }, removeButton { "Remove..." };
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

    importButton.setTooltip ("Add another library folder (its instruments join the browser; no file is copied)");
    importButton.onClick = [this] { importLibrary(); };
    rescanButton.setTooltip ("Read every library folder again (new instruments, removed files)");
    rescanButton.onClick = [this] { setError ({}); library.rescan(); updateLive ({}); };
    reportButton.setTooltip ("Write the sample mapping of every instrument to a Markdown file and show it");
    reportButton.onClick = [this] { writeMappingReport(); };
    forgetButton.setTooltip ("Stop listing the samples that are gone (their files are not needed any more)");
    forgetButton.onClick = [this] { library.forgetMissing(); };
    for (auto* b : { &importButton, &rescanButton, &reportButton, &forgetButton }) addAndMakeVisible (b);

    missingList = std::make_unique<TextList> ("No missing sample.");
    problemList = std::make_unique<TextList> ("No problem found.");
    addAndMakeVisible (*missingList);
    addAndMakeVisible (*problemList);

    cacheBox.setTooltip ("Memory kept for instruments loaded earlier, so switching back to them is instant");
    cacheBox.onChange = [this]
    {
        const int mb = cacheBox.getSelectedId();
        if (mb > 0 && mb != library.cacheBudgetMB()) library.setCacheBudgetMB (mb);
    };
    streamingBox.addItem ("Off - every sample in memory", 1);
    streamingBox.addItem ("Auto - stream very large instruments", 2);
    streamingBox.addItem ("Always - stream from disk", 3);
    streamingBox.setTooltip ("Disk streaming keeps only the start of each sample in memory and reads the rest while it plays");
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
    preloadBox.setTooltip ("Audio kept in memory from the start of each streamed sample");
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
        preloadBox.addItem (juce::String (f) + " frames  (" + juce::String (juce::roundToInt (f / 48.0)) + " ms at 48 kHz)", f);
    preloadBox.setSelectedId (frames, juce::dontSendNotification);
    preloadBox.setEnabled (mode != StreamingMode::off);

    const auto above = library.loadOptions().streamAboveBytes;
    streamingHelp = mode == StreamingMode::off ? juce::String ("Every sample is decoded into memory.")
                  : mode == StreamingMode::always ? juce::String ("Every long sample plays from the disk; only its start stays in memory.")
                  : "Instruments bigger than " + sizeText (above) + " once decoded play from the disk.";
    streamingHelp << " Applies to instruments loaded from now on.";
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
    totalsText = plural ((int) m->instruments.size(), "instrument", "instruments") + "   " + plural (m->totalSamples, "sample", "samples") + "   "
               + plural (presets.count(), "preset", "presets") + "   " + sizeText (decoded) + " decoded";
    if (m->scannedAt != juce::Time()) totalsText << "   (scanned " << m->scannedAt.toString (false, true, false) << ")";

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
        rescanButton.setButtonText (scanning ? "Scanning..." : "Rescan Library");
        rescanButton.setEnabled (! scanning);
    }
    juce::String live;
    live << "Active streams: " << s.activeStreams << "  (this instance: " << s.heldByThisInstance << ")\n"
         << "Underruns: " << s.underruns << "\n"
         << "No free channel: " << s.exhausted << "\n"
         << "Read errors: " << s.readErrors << "\n"
         << "Streaming buffers in memory: " << (s.ringBytes > 0 ? sizeText ((juce::int64) s.ringBytes) : juce::String ("none (not used yet)"));
    const auto cache = "In memory now: " + sizeText ((juce::int64) library.cachedBytes()) + " of " + sizeText ((juce::int64) library.cacheBudgetBytes());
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
    chooser = std::make_unique<juce::FileChooser> (label.isEmpty() ? "Choose the folder of the main library" : "Choose the new folder of " + label, start, "", true);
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
    dialogs::confirm (dialogs::hostFor (*this), "Remove Library",
                      "Remove \"" + title + "\" from Swell Keys? Its instruments leave the browser. No file is deleted: Import Library adds it back.",
                      "Remove", [safe, label]
                      {
                          if (auto* p = safe.getComponent())
                              p->setError (p->library.removeLibrary (label) ? juce::String() : p->library.lastError());
                      });
}

void LibraryPage::importLibrary()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose a library folder to import", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "", true);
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
        setError ("Could not write " + report.getFullPathName());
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
    drawSpacedText (g, "Library & Settings", titleArea.toFloat(), displayFont (24.0f), 0.01f, juce::Justification::centredLeft);

    sectionTitle (g, "Libraries", librariesHeader);
    if (errorText.isNotEmpty())
    {
        g.setColour (colours::danger);
        g.setFont (uiFont (13.5f));
        g.drawFittedText (errorText, errorArea, juce::Justification::centredLeft, 2);
    }
    g.setColour (colours::text.withAlpha (0.9f));
    g.setFont (uiFont (14.0f, true));
    g.drawText ("Total   " + totalsText, totalsArea, juce::Justification::centredLeft, true);

    sectionTitle (g, "Missing samples (" + juce::String (missingList->size()) + ")", missingHeader);
    sectionTitle (g, "Problems (" + juce::String (problemList->size()) + ")", problemsHeader);

    sectionTitle (g, "Performance", perfArea.withHeight (26));
    g.setColour (colours::textDim);
    g.setFont (uiFont (13.0f, true));
    g.drawText ("Memory cache", cacheLabel, juce::Justification::centredLeft);
    g.drawText ("Disk streaming", streamingLabel, juce::Justification::centredLeft);
    g.drawText ("Preload", preloadLabel, juce::Justification::centredLeft);
    g.setFont (uiFont (13.0f));
    g.setColour (colours::text.withAlpha (0.8f));
    g.drawText (cacheText, cacheInfoArea, juce::Justification::centredLeft, true);
    g.drawFittedText (streamingHelp, streamingHelpArea, juce::Justification::topLeft, 3);

    sectionTitle (g, "Live streaming", liveArea.withHeight (26));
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
