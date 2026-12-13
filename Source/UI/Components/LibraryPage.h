#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "IconButton.h"
#include "SwellLang.h"
#include "../../Library/LibraryService.h"
#include "../../Library/PresetManager/PresetManager.h"

namespace swellkeys::ui
{
// "Library & Settings" page, shown over the main view (gear button): every library folder with its real numbers
// (Relocate / Remove / Show), Import Library, Rescan Library, totals, missing samples (Forget), problems, and the
// performance settings (memory cache, disk streaming, preload) with live streaming statistics.
// Message thread only. The owner calls refresh() when the library or the presets change and updateLive() from its timer.
class LibraryPage : public juce::Component
{
public:
    LibraryPage (LibraryService&, PresetManager&);
    ~LibraryPage() override;

    void refresh();
    struct Live { int activeStreams = 0, heldByThisInstance = 0, underruns = 0, exhausted = 0, readErrors = 0; size_t ringBytes = 0; };
    void updateLive (const Live&);
    std::function<void()> onClose;

    void paint (juce::Graphics&) override;
    void resized() override;

    static const juce::Array<int>& cacheChoicesMB();
    static const juce::Array<int>& preloadChoicesFrames();

private:
    class LibraryRow;
    class TextList;

    void relocate (const juce::String& label, const juce::File& current);
    void removeLibrary (const juce::String& label, const juce::String& title);
    void importLibrary();
    void writeMappingReport();
    void setError (const juce::String&);
    void updatePerformanceBoxes();

    LibraryService& library;
    PresetManager& presets;
    IconButton closeButton { IconButton::Icon::close, swell::tr ("Close", "Fermer", "Cerrar") };
    juce::Viewport rowsView;
    juce::Component rowsHolder;
    juce::OwnedArray<LibraryRow> rows;
    juce::TextButton importButton { swell::tr ("Import Library...", "Importer une bibliothèque...", "Importar biblioteca...") },
                     rescanButton { swell::tr ("Rescan Library", "Analyser à nouveau", "Volver a analizar") },
                     reportButton { swell::tr ("Write Mapping Report", "Écrire le rapport de mapping", "Escribir informe de mapeo") };
    juce::TextButton forgetButton { swell::tr ("Forget missing samples", "Oublier les samples manquants", "Olvidar samples que faltan") };
    std::unique_ptr<TextList> missingList, problemList;
    juce::ComboBox cacheBox, streamingBox, preloadBox;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::String errorText, totalsText, liveText, cacheText, streamingHelp;
    juce::Rectangle<int> titleArea, librariesHeader, totalsArea, errorArea, missingHeader, problemsHeader, perfArea, liveArea,
                         cacheLabel, streamingLabel, preloadLabel, cacheInfoArea, streamingHelpArea;
    bool wasScanning = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LibraryPage)
};
}
