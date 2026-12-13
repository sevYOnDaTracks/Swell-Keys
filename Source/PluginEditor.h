#pragma once
#include "PluginProcessor.h"
#include "UI/Theme/SwellKeysLook.h"
#include "UI/Components/IconButton.h"
#include "UI/Components/KeyboardPanel.h"
#include "UI/Components/BrowserPanel.h"
#include "UI/Components/LibraryPage.h"
#include "UI/Components/LevelMeter.h"
#include "UI/Components/Knob.h"
#include "UI/Rack/FxRack.h"
#include "UI/Rack/ModuleEditor.h"
#include "UI/Illustrations.h"
#include "SwellLang.h"

using Knob = swellkeys::ui::Knob;

class SwellKeysEditor : public juce::AudioProcessorEditor, private juce::Timer, private juce::ChangeListener
{
public:
    explicit SwellKeysEditor (SwellKeysProcessor&);
    ~SwellKeysEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override;
    void visibilityChanged() override;

    static constexpr int designWidth = 1440, designHeight = 810;

    // Tests and the screenshot tool.
    swellkeys::ui::BrowserPanel& getBrowser() noexcept { return browser; }
    swellkeys::ui::LibraryPage& getLibraryPage() noexcept { return libraryPage; }
    swellkeys::ui::FxRack& getFxRack() noexcept { return fxRack; }                 // the effects area (Delay | Reverb)
    swellkeys::ui::ModuleEditor& getModuleEditor() noexcept { return moduleEditor; }
    // Detail editor of a rack module, "delay" | "reverb" (over the centre column); the same id again closes it.
    void openModuleEditor (const juce::String& moduleId);
    void showLibraryPage (bool shouldShow);
    bool isLibraryPageShown() const noexcept { return libraryPage.isVisible(); }
    void refreshNow();   // what the change messages and the timer do, at once
    void saveAs();       // Save > Save As... (name and tags dialog)
    void stepPreset (int delta);   // previous / next buttons
    // Key of the illustration shown in the instrument banner ("" = none: the vector look), and its crossfade.
    const juce::String& getBannerIllustration() const noexcept { return artKey; }
    bool isBannerFading() const noexcept;
    juce::Rectangle<int> getBannerArea() const noexcept { return stageArea; }
    juce::Rectangle<int> getEffectsArea() const noexcept { return fxArea; }   // = the rack's area

private:
    // Everything is laid out in the 1440 x 810 design space, then scaled as a whole (sharp: vector drawing).
    class Content : public juce::Component
    {
    public:
        explicit Content (SwellKeysEditor& e) : editor (e) {}
        void paint (juce::Graphics& g) override { editor.paintContent (g); }
        void resized() override { editor.layoutContent(); }
    private:
        SwellKeysEditor& editor;
    };

    void paintContent (juce::Graphics&);
    void paintWordmark (juce::Graphics&, float x);   // "Swell Keys" and its tagline, right of the logo divider
    void layoutContent();
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void refreshInstrumentInfo();
    void refreshPresetInfo();
    void refreshArt();                       // picks the banner's image for the current preset / instrument
    void prepareArt();                       // makes its scaled version for the current size (paint only draws)
    void prepareArtIfScaleChanged();         // the same, when the window or display scale differs from the last one
    juce::Rectangle<float> artArea() const;  // where the image sits in the banner
    float pixelScale() const;                // design units -> physical pixels (window scale x display scale)
    void paintStage (juce::Graphics&);
    void loadPreset (const juce::String& key, bool addToRecents = true);
    void showSaveMenu();
    void editTags();
    void importPresetFile();
    void showError (const juce::String& title, const juce::String& message);

    SwellKeysProcessor& proc;
    swellkeys::PresetManager& presets;
    swellkeys::ui::SwellKeysLook look;
    Content content { *this };
    juce::Image logo;

    using IconButton = swellkeys::ui::IconButton;
    IconButton prevButton { IconButton::Icon::prev, swell::tr ("Previous preset (in the browser's list)", "Preset précédent (dans la liste du navigateur)", "Preset anterior (en la lista del navegador)") };
    IconButton nextButton { IconButton::Icon::next, swell::tr ("Next preset (in the browser's list)", "Preset suivant (dans la liste du navigateur)", "Preset siguiente (en la lista del navegador)") };
    IconButton randomButton { IconButton::Icon::dice, swell::tr ("Random preset (from the browser's list)", "Preset au hasard (dans la liste du navigateur)", "Preset aleatorio (de la lista del navegador)") };
    IconButton favouriteButton { IconButton::Icon::star, swell::tr ("Add the preset to the favourites", "Ajouter le preset aux favoris", "Añadir el preset a favoritos") };
    IconButton gearButton { IconButton::Icon::gear, swell::tr ("Library and settings", "Bibliothèque et réglages", "Biblioteca y ajustes") };
    swellkeys::ui::MenuButton saveButton { swell::tr ("SAVE", "SAUVER", "GUARDAR") };
    Knob volume, attack, decay, sustain, release, velocity, transpose, fine, bend;
    juce::TextButton linButton { "LIN" }, expButton { "EXP" };
    juce::ComboBox polyphonyBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> polyAttachment;

    swellkeys::ui::FxRack fxRack;
    swellkeys::ui::BrowserPanel browser;
    swellkeys::ui::LibraryPage libraryPage;
    swellkeys::ui::ModuleEditor moduleEditor;
    swellkeys::ui::SwellKeyboard keyboard;
    swellkeys::ui::LevelMeter meter;
    juce::TooltipWindow tooltips { this, 600 };
    std::unique_ptr<juce::FileChooser> chooser;

    juce::Rectangle<int> headerArea, presetArea, stageArea, fxArea, rightArea, keyboardArea, statusArea, pageArea;
    juce::String shownId, instName, instCategory, instDetails, statusText;
    juce::String shownPresetKey, presetName, presetCategory;
    bool presetModified = false;
    juce::uint32 lastTick = 0;
    int liveCounter = 0;
    juce::Random random;
    juce::SharedResourcePointer<swellkeys::ui::Illustrations> art;
    juce::String artKey;                     // banner image (key in 'art'), "" = none
    juce::Image fadeFrom;                    // previous banner image, faded out after a change
    juce::uint32 fadeStart = 0;
    int artCheckCounter = 0, artGeneration = 0;
    float preparedScale = 0.0f;              // pixel scale of the last prepareArt
    juce::ComponentBoundsConstrainer constrainer;
};
