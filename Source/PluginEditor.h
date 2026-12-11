#pragma once
#include "PluginProcessor.h"
#include "UI/Theme/SwellKeysLook.h"
#include "UI/Components/KeyboardPanel.h"
#include "UI/Components/BrowserPanel.h"
#include "UI/Components/LevelMeter.h"

// Vector icon button (chevrons, gear, folder) drawn in the Swell Keys style.
class IconButton : public juce::Button
{
public:
    enum class Icon { prev, next, gear, dice };
    IconButton (Icon i, const juce::String& tip) : juce::Button (tip), icon (i) { setTooltip (tip); }
    void paintButton (juce::Graphics&, bool over, bool down) override;
private:
    Icon icon;
};

// A labelled rotary control attached to a parameter.
class Knob : public juce::Component
{
public:
    Knob (juce::AudioProcessorValueTreeState&, const juce::String& paramId, const juce::String& label, bool large = false);
    void resized() override;
    void paint (juce::Graphics&) override;
    juce::Slider slider;
private:
    juce::String label;
    bool large;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

class SwellKeysEditor : public juce::AudioProcessorEditor, private juce::Timer, private juce::ChangeListener
{
public:
    explicit SwellKeysEditor (SwellKeysProcessor&);
    ~SwellKeysEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int designWidth = 1440, designHeight = 810;

private:
    // Everything is laid out in the 1440 x 810 design space, then scaled as a whole (sharp: vector drawing).
    class Content : public juce::Component
    {
    public:
        explicit Content (SwellKeysEditor& e) : editor (e) {}
        void paint (juce::Graphics& g) override { editor.paintContent (g); }
        void resized() override { editor.layoutContent(); }
        void mouseUp (const juce::MouseEvent& e) override { editor.contentClicked (e); }
    private:
        SwellKeysEditor& editor;
    };

    void paintContent (juce::Graphics&);
    void layoutContent();
    void contentClicked (const juce::MouseEvent&);
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void showGearMenu();
    void showInstrumentMenu();
    void locateLibrary();
    void refreshInstrumentInfo();

    SwellKeysProcessor& proc;
    swellkeys::ui::SwellKeysLook look;
    Content content { *this };
    juce::Image logo;

    IconButton prevButton { IconButton::Icon::prev, "Previous instrument" };
    IconButton nextButton { IconButton::Icon::next, "Next instrument" };
    IconButton randomButton { IconButton::Icon::dice, "Random instrument" };
    IconButton gearButton { IconButton::Icon::gear, "Library and settings" };
    Knob volume, attack, decay, sustain, release, velocity, transpose, fine, bend;
    juce::TextButton linButton { "LIN" }, expButton { "EXP" };
    juce::ComboBox polyphonyBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> polyAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> curveAttachment;

    swellkeys::ui::BrowserPanel browser;
    swellkeys::ui::SwellKeyboard keyboard;
    swellkeys::ui::LevelMeter meter;
    juce::TooltipWindow tooltips { this, 600 };
    std::unique_ptr<juce::FileChooser> chooser;

    juce::Rectangle<int> headerArea, presetArea, stageArea, rightArea, keyboardArea, statusArea;
    juce::String shownId, instName, instCategory, instDetails, statusText;
    juce::uint32 lastTick = 0;
    juce::Random random;
    juce::ComponentBoundsConstrainer constrainer;
};
