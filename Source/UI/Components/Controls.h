#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

// Small controls of the FX rack and the Reverse page (Documentation/PHASE5_DESIGN.md §6.2 / §6.3): a vertical mix
// slider, a toggle switch, a segmented control (Forward | Reverse | Ping-Pong) and a grid of choices (divisions).
// Every one is attached to a real parameter (host gestures, follows automation); everything is drawn as vectors.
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

// On / off switch with its label under it (rack) or on its right (Reverse page lists). The whole area is clickable.
class ToggleSwitch : public juce::Component
{
public:
    enum class LabelPlacement { below, right };
    ToggleSwitch (juce::AudioProcessorValueTreeState&, const juce::String& paramId, const juce::String& label,
                  LabelPlacement = LabelPlacement::below);
    ~ToggleSwitch() override;
    void resized() override;

    const juce::String& getParameterId() const noexcept { return paramId; }
    const juce::String& getLabel() const noexcept { return label; }
    bool getToggleState() const noexcept { return button.getToggleState(); }
    bool textFits() const;
    // Natural size (switch + label) for layout.
    int preferredWidth() const;
    static constexpr float kLabelFont = 12.0f;

    class Switch : public juce::ToggleButton
    {
    public:
        explicit Switch (ToggleSwitch& o) : owner (o) {}
        void paintButton (juce::Graphics&, bool over, bool down) override;
    private:
        ToggleSwitch& owner;
    };
    Switch button { *this };

private:
    friend class Switch;
    juce::String paramId, label;
    LabelPlacement placement;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
};

// A row of mutually exclusive segments bound to a choice parameter (one segment per choice index).
class SegmentedControl : public juce::Component, public juce::SettableTooltipClient
{
public:
    SegmentedControl (juce::RangedAudioParameter&, const juce::StringArray& labels, float fontHeight = 13.0f);
    ~SegmentedControl() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    int getSelectedIndex() const noexcept { return selected; }
    int getNumSegments() const noexcept { return labels.size(); }
    juce::Rectangle<int> getSegmentBounds (int index) const;
    void clickSegment (int index);   // what a click does (a complete host gesture); tests
    bool textFits() const;
    const juce::String& getParameterId() const noexcept { return paramId; }

private:
    int segmentAt (juce::Point<int>) const;
    juce::StringArray labels;
    juce::String paramId;
    float fontHeight;
    int selected = 0, hover = -1;
    juce::ParameterAttachment attachment;
};

// A grid of choices bound to a choice parameter. Each cell maps to one choice index; a value with no cell (set by
// automation or another page) lights no cell.
class ChoiceGrid : public juce::Component
{
public:
    struct Cell { juce::String label; int index; };
    ChoiceGrid (juce::RangedAudioParameter&, std::vector<Cell> cells, int columns, float fontHeight = 12.5f);
    ~ChoiceGrid() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    int getValue() const noexcept { return value; }      // the parameter's choice index
    int getLitCell() const noexcept;                     // -1: the value has no cell
    int getNumCells() const noexcept { return (int) cells.size(); }
    const Cell& getCell (int i) const { return cells[(size_t) i]; }
    juce::Rectangle<int> getCellBounds (int cell) const;
    void clickCell (int cell);                           // complete host gesture; tests
    bool textFits() const;
    void setAccent (juce::Colour c) { accent = c; repaint(); }
    static constexpr int kGap = 5;

private:
    int cellAt (juce::Point<int>) const;
    std::vector<Cell> cells;
    int columns;
    float fontHeight;
    int value = 0, hover = -1;
    juce::Colour accent;
    juce::ParameterAttachment attachment;
};
}
