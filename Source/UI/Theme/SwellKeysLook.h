#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace swellkeys::ui
{
// Swell Keys palette (graphite / champagne). Everything is drawn as vectors: sharp on Retina at any scale.
namespace colours
{
inline const juce::Colour background { 0xff0b0d10 };
inline const juce::Colour panel      { 0xff14171b };
inline const juce::Colour surface    { 0xff1c2025 };
inline const juce::Colour border     { 0xff30343b };
inline const juce::Colour champagne  { 0xffd6b77d };
inline const juce::Colour glow       { 0xfff1d49e };
inline const juce::Colour text       { 0xfff4f2ed };
inline const juce::Colour textDim    { 0xff95999f };
inline const juce::Colour danger     { 0xffd9715f };
}

// Text fonts: the embedded Geist typeface (Regular / SemiBold), identical on macOS and Windows.
juce::Font uiFont (float height, bool bold = false);
juce::Font displayFont (float height, bool semibold = false);   // headings and the wordmark

void drawSpacedText (juce::Graphics&, const juce::String&, juce::Rectangle<float>, juce::Font, float kerning, juce::Justification);
// Tracking only on all-caps labels (SYNC, HQ, DELAY): 'kerning' for those, 0 for sentence or mixed case ("Free Time",
// "Ping-Pong"), which looks cheap when spaced out. For labels whose text is not known at the call site.
inline float capsTracking (const juce::String& text, float kerning) { return text == text.toUpperCase() ? kerning : 0.0f; }
// Five-pointed favourite star centred in 'area' (outline, or filled when 'filled').
void drawStar (juce::Graphics&, juce::Rectangle<float> area, bool filled, juce::Colour);

class SwellKeysLook : public juce::LookAndFeel_V4
{
public:
    SwellKeysLook();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return uiFont (14.0f); }
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    juce::Font getPopupMenuFont() override { return uiFont (15.0f); }
    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return uiFont (juce::jmin (15.0f, (float) h * 0.5f), true); }
    void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
    void drawLabel (juce::Graphics&, juce::Label&) override;
    void drawTextEditorOutline (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void fillTextEditorBackground (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    juce::Font getAlertWindowTitleFont() override   { return uiFont (18.0f, true); }
    juce::Font getAlertWindowMessageFont() override { return uiFont (15.0f); }
    juce::Font getAlertWindowFont() override        { return uiFont (14.0f); }
    // Tooltips in Geist like the rest of the interface (LookAndFeel_V4 draws them in the system sans-serif).
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
    static juce::TextLayout layoutTooltip (const juce::String& text, juce::Colour);   // also for tests
};
}
