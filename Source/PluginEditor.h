#pragma once
#include "PluginProcessor.h"
#include "UI/Theme/SwellKeysLook.h"
#include "UI/Components/IconButton.h"
#include "UI/Components/KeyboardPanel.h"
#include "UI/Components/BrowserPanel.h"
#include "UI/Components/LibraryPage.h"
#include "UI/Components/LevelMeter.h"
#include "UI/Components/Knob.h"
#include "UI/Components/Controls.h"
#include "UI/Components/PageTabs.h"
#include "UI/Rack/FxRack.h"
#include "UI/Rack/ModuleEditor.h"
#include "UI/Reverse/ReversePage.h"
#include "UI/Illustrations.h"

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
    // Main page pages (Documentation/PHASE5_DESIGN.md §6.4): tabs INSTRUMENT | REVERSE above the centre and right
    // columns; the browser, the header and the keyboard never move. Each new editor opens on Instrument.
    enum class Page { instrument, reverse };
    void showPage (Page);
    Page getPage() const noexcept { return page; }
    swellkeys::ui::FxRack& getFxRack() noexcept { return fxRack; }                 // replaces getEffectsPanel()
    swellkeys::ui::ReversePage& getReversePage() noexcept { return reversePage; }
    swellkeys::ui::PageTabs& getPageTabs() noexcept { return pageTabs; }
    swellkeys::ui::ModuleEditor& getModuleEditor() noexcept { return moduleEditor; }
    // Quick Reverse access in the instrument banner: Forward | Reverse | Ping-Pong (rvsMode) and "open the Reverse page".
    swellkeys::ui::SegmentedControl& getPlaybackModeControl() noexcept { return playbackMode; }
    juce::Button& getOpenReverseButton() noexcept { return openReverseButton; }
    juce::Rectangle<int> getPlaybackPillArea() const noexcept { return playbackPill; }
    // Detail editor of a rack module, "delay" | "reverb" (over the centre column); the same id again closes it.
    // Other modules expand to the Reverse page: "tempoReverse" (section B), "reverseReverb" (section C).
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
    IconButton prevButton { IconButton::Icon::prev, "Previous preset (in the browser's list)" };
    IconButton nextButton { IconButton::Icon::next, "Next preset (in the browser's list)" };
    IconButton randomButton { IconButton::Icon::dice, "Random preset (from the browser's list)" };
    IconButton favouriteButton { IconButton::Icon::star, "Add the preset to the favourites" };
    IconButton gearButton { IconButton::Icon::gear, "Library and settings" };
    IconButton openReverseButton { IconButton::Icon::expand, "Open the Reverse page" };
    swellkeys::ui::MenuButton saveButton { "SAVE" };
    Knob volume, attack, decay, sustain, release, velocity, transpose, fine, bend;
    juce::TextButton linButton { "LIN" }, expButton { "EXP" };
    juce::ComboBox polyphonyBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> polyAttachment;

    swellkeys::ui::FxRack fxRack;
    swellkeys::ui::BrowserPanel browser;
    swellkeys::ui::LibraryPage libraryPage;
    swellkeys::ui::ReversePage reversePage;
    swellkeys::ui::PageTabs pageTabs;
    swellkeys::ui::ModuleEditor moduleEditor;
    swellkeys::ui::SegmentedControl playbackMode;
    Page page = Page::instrument;
    int shownMode = -1;                      // rvsMode the banner was painted with (badge)
    bool shownPreparing = false;             // "Preparing reverse..." under the pill
    swellkeys::ui::SwellKeyboard keyboard;
    swellkeys::ui::LevelMeter meter;
    juce::TooltipWindow tooltips { this, 600 };
    std::unique_ptr<juce::FileChooser> chooser;

    juce::Rectangle<int> headerArea, presetArea, stageArea, fxArea, rightArea, keyboardArea, statusArea, pageArea;
    juce::Rectangle<int> tabsArea, contentArea, playbackPill;
    void paintPlaybackPill (juce::Graphics&);
    void paintModeBadge (juce::Graphics&, float x, float centreY);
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
