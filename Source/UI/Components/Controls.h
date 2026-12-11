#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

// Small controls of the FX rack (Documentation/PHASE5_DESIGN.md §6.2): the vertical Mix slider of each module, attached
// to its real parameter (host gestures, follows automation), drawn as vectors.
namespace swellkeys::ui
{
// Width of a string drawn with drawSpacedText (font + extra kerning): layout code and tests ("text fits") use it.
float spacedTextWidth (const juce::String&, juce::Font, float kerning);

// Vertical fader: value printed on top, a lit track, the label under it. Double-click resets to the default.
class VerticalSlider : public juce::Component
{
public:
    VerticalSlider (juce::AudioProcessorValueTreeState&, const juce::String& paramId, const juce::String& label);
    ~VerticalSlider() override;
    void resized() override;
    void paint (juce::Graphics&) override;

    const juce::String& getParameterId() const noexcept { return paramId; }
    juce::String getValueText() const;
    const juce::String& getLabel() const noexcept { return label; }
    bool textFits() const;   // label and value inside their bounds (tests)

    static constexpr float kLabelFont = 12.0f, kValueFont = 12.0f;
    static constexpr int kTextHeight = 16;

    // The fader itself (drawn here, mouse handling by juce::Slider).
    class Track : public juce::Slider
    {
    public:
        void paint (juce::Graphics&) override;
    };
    Track slider;

private:
    juce::String paramId, label;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};
}
