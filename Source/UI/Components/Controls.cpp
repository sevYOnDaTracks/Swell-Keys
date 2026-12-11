#include "Controls.h"
#include "../Theme/SwellKeysLook.h"

namespace swellkeys::ui
{
float spacedTextWidth (const juce::String& t, juce::Font f, float kerning)
{
    return juce::GlyphArrangement::getStringWidth (f.withExtraKerningFactor (kerning), t);
}

//==============================================================================
VerticalSlider::VerticalSlider (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& l)
    : paramId (id), label (l)
{
    slider.setSliderStyle (juce::Slider::LinearVertical);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    slider.setVelocityBasedMode (false);
    addAndMakeVisible (slider);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, slider);
    auto* p = state.getParameter (id);
    slider.setDoubleClickReturnValue (true, (double) state.getParameterRange (id).convertFrom0to1 (p->getDefaultValue()));
    slider.setTooltip (p->getName (64) + " - drag up or down, double-click to reset");
    slider.onValueChange = [this] { repaint(); };
}

VerticalSlider::~VerticalSlider() = default;

void VerticalSlider::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (kTextHeight + 4);
    r.removeFromBottom (kTextHeight + 4);
    slider.setBounds (r.withSizeKeepingCentre (juce::jmax (22, juce::jmin (r.getWidth(), 28)), r.getHeight()));
}

juce::String VerticalSlider::getValueText() const { return const_cast<Track&> (slider).getTextFromValue (slider.getValue()); }

bool VerticalSlider::textFits() const
{
    const auto w = (float) getWidth() + 0.5f;
    return spacedTextWidth (label.toUpperCase(), uiFont (kLabelFont, true), 0.1f) <= w
           && spacedTextWidth (getValueText(), uiFont (kValueFont), 0.0f) <= w;
}

void VerticalSlider::paint (juce::Graphics& g)
{
    const float a = isEnabled() ? 1.0f : 0.45f;
    g.setColour (colours::text.withMultipliedAlpha (a));
    drawSpacedText (g, getValueText(), getLocalBounds().removeFromTop (kTextHeight).toFloat(), uiFont (kValueFont), 0.0f, juce::Justification::centred);
    g.setColour (colours::textDim.withMultipliedAlpha (a));
    drawSpacedText (g, label.toUpperCase(), getLocalBounds().removeFromBottom (kTextHeight).toFloat(), uiFont (kLabelFont, true), 0.1f,
                    juce::Justification::centred);
}

void VerticalSlider::Track::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const float pos = (float) valueToProportionOfLength (getValue());
    const bool hot = isMouseOverOrDragging();
    const float a = isEnabled() ? 1.0f : 0.45f;
    const float thumbH = 12.0f;
    const auto track = juce::Rectangle<float> (7.0f, b.getHeight() - thumbH).withCentre (b.getCentre());
    g.setColour (juce::Colours::black.withAlpha (0.45f * a));
    g.fillRoundedRectangle (track.expanded (1.0f), 3.5f);
    g.setColour (colours::border.withMultipliedAlpha (a));
    g.fillRoundedRectangle (track, 3.0f);
    const float y = track.getBottom() - pos * track.getHeight();
    auto lit = track.withTop (y);
    juce::ColourGradient fill (colours::glow.withMultipliedAlpha (a), 0.0f, track.getY(), colours::champagne.withAlpha (0.55f * a), 0.0f, track.getBottom(), false);
    g.setGradientFill (fill);
    g.fillRoundedRectangle (lit, 3.0f);
    // Ticks either side of the track (0, 25, 50, 75, 100 %).
    g.setColour (colours::border.withAlpha (0.9f * a));
    for (int i = 0; i <= 4; ++i)
    {
        const float ty = track.getBottom() - track.getHeight() * (float) i * 0.25f;
        g.fillRect (track.getX() - 6.0f, ty - 0.5f, 3.0f, 1.0f);
        g.fillRect (track.getRight() + 3.0f, ty - 0.5f, 3.0f, 1.0f);
    }
    // Thumb: a machined cap with a lit line.
    const auto thumb = juce::Rectangle<float> (juce::jmin (b.getWidth() - 2.0f, 24.0f), thumbH).withCentre ({ b.getCentreX(), y });
    g.setColour (juce::Colours::black.withAlpha (0.5f * a));
    g.fillRoundedRectangle (thumb.translated (0.0f, 1.5f), 3.0f);
    juce::ColourGradient cap (juce::Colour (0xff3d4046).withMultipliedAlpha (a), 0.0f, thumb.getY(), juce::Colour (0xff1a1c20).withMultipliedAlpha (a), 0.0f, thumb.getBottom(), false);
    g.setGradientFill (cap);
    g.fillRoundedRectangle (thumb, 3.0f);
    g.setColour ((hot ? colours::glow : colours::champagne).withMultipliedAlpha (a));
    g.drawRoundedRectangle (thumb.reduced (0.5f), 3.0f, hot ? 1.2f : 0.8f);
    g.fillRect (thumb.getX() + 4.0f, thumb.getCentreY() - 0.6f, thumb.getWidth() - 8.0f, 1.2f);
}

//==============================================================================
ToggleSwitch::ToggleSwitch (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& l, LabelPlacement p)
    : paramId (id), label (l), placement (p)
{
    button.setClickingTogglesState (true);
    addAndMakeVisible (button);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, id, button);
    button.setTooltip (state.getParameter (id)->getName (64));
}

ToggleSwitch::~ToggleSwitch() = default;

void ToggleSwitch::resized() { button.setBounds (getLocalBounds()); }

int ToggleSwitch::preferredWidth() const
{
    const int tw = (int) std::ceil (spacedTextWidth (label, uiFont (kLabelFont, true), capsTracking (label, 0.02f)));
    return placement == LabelPlacement::right ? 34 + 8 + tw : juce::jmax (34, tw);
}

bool ToggleSwitch::textFits() const
{
    const float tw = spacedTextWidth (label, uiFont (kLabelFont, true), capsTracking (label, 0.02f));
    return placement == LabelPlacement::right ? 34.0f + 8.0f + tw <= (float) getWidth() + 0.5f : tw <= (float) getWidth() + 0.5f;
}

void ToggleSwitch::Switch::paintButton (juce::Graphics& g, bool over, bool down)
{
    const bool on = getToggleState();
    const float a = isEnabled() ? 1.0f : 0.4f;
    const auto b = getLocalBounds().toFloat();
    juce::Rectangle<float> pill, text;
    if (owner.placement == LabelPlacement::right)
    {
        pill = juce::Rectangle<float> (34.0f, 18.0f).withPosition (b.getX(), b.getCentreY() - 9.0f);
        text = b.withTrimmedLeft (42.0f);
    }
    else
    {
        pill = juce::Rectangle<float> (34.0f, 18.0f).withCentre ({ b.getCentreX(), b.getY() + 11.0f });
        text = b.withTrimmedTop (24.0f);
    }
    g.setColour ((on ? colours::champagne.withAlpha (0.24f) : juce::Colours::black.withAlpha (0.35f)).withMultipliedAlpha (a));
    g.fillRoundedRectangle (pill, 9.0f);
    g.setColour ((on ? colours::champagne : (over ? colours::champagne.withAlpha (0.6f) : colours::border)).withMultipliedAlpha (a));
    g.drawRoundedRectangle (pill.reduced (0.5f), 8.5f, down ? 1.5f : 1.0f);
    const float d = 12.0f;
    const auto knob = juce::Rectangle<float> (d, d).withCentre ({ on ? pill.getRight() - 9.0f : pill.getX() + 9.0f, pill.getCentreY() });
    if (on)
    {
        g.setColour (colours::glow.withAlpha (0.25f * a));
        g.fillEllipse (knob.expanded (3.0f));
    }
    g.setColour ((on ? colours::glow : colours::textDim).withMultipliedAlpha (a));
    g.fillEllipse (knob);
    g.setColour ((on ? colours::text : colours::textDim).withMultipliedAlpha (a));
    drawSpacedText (g, owner.label, text, uiFont (kLabelFont, true), capsTracking (owner.label, 0.02f),
                    owner.placement == LabelPlacement::right ? juce::Justification::centredLeft : juce::Justification::centredTop);
}

//==============================================================================
SegmentedControl::SegmentedControl (juce::RangedAudioParameter& p, const juce::StringArray& l, float fh)
    : labels (l), paramId (p.getParameterID()), fontHeight (fh),
      attachment (p, [this] (float v) { selected = juce::jlimit (0, juce::jmax (0, labels.size() - 1), juce::roundToInt (v)); repaint(); })
{
    attachment.sendInitialUpdate();
    setTooltip (p.getName (64));
}

SegmentedControl::~SegmentedControl() = default;

juce::Rectangle<int> SegmentedControl::getSegmentBounds (int i) const
{
    const int n = juce::jmax (1, labels.size());
    const int w = getWidth();
    const int x0 = w * i / n, x1 = w * (i + 1) / n;
    return { x0, 0, x1 - x0, getHeight() };
}

int SegmentedControl::segmentAt (juce::Point<int> p) const
{
    for (int i = 0; i < labels.size(); ++i)
        if (getSegmentBounds (i).contains (p)) return i;
    return -1;
}

void SegmentedControl::clickSegment (int i)
{
    if (! juce::isPositiveAndBelow (i, labels.size())) return;
    attachment.setValueAsCompleteGesture ((float) i);
}

void SegmentedControl::mouseDown (const juce::MouseEvent& e)
{
    if (isEnabled()) clickSegment (segmentAt (e.getPosition()));
}

void SegmentedControl::mouseMove (const juce::MouseEvent& e)
{
    const int h = segmentAt (e.getPosition());
    if (h != hover) { hover = h; repaint(); }
}

void SegmentedControl::mouseExit (const juce::MouseEvent&) { hover = -1; repaint(); }

bool SegmentedControl::textFits() const
{
    for (int i = 0; i < labels.size(); ++i)
        if (spacedTextWidth (labels[i], uiFont (fontHeight, true), capsTracking (labels[i], 0.03f)) > (float) getSegmentBounds (i).getWidth() - 8.0f) return false;
    return true;
}

void SegmentedControl::paint (juce::Graphics& g)
{
    const float a = isEnabled() ? 1.0f : 0.45f;
    const auto b = getLocalBounds().toFloat().reduced (0.5f);
    const float rad = juce::jmin (8.0f, b.getHeight() * 0.5f);
    g.setColour (juce::Colours::black.withAlpha (0.4f * a));
    g.fillRoundedRectangle (b, rad);
    g.setColour (colours::border.withMultipliedAlpha (a));
    g.drawRoundedRectangle (b, rad, 1.0f);
    for (int i = 0; i < labels.size(); ++i)
    {
        auto s = getSegmentBounds (i).toFloat().reduced (2.5f);
        const bool sel = i == selected;
        if (sel)
        {
            g.setColour (colours::champagne.withAlpha (0.2f * a));
            g.fillRoundedRectangle (s, rad - 2.0f);
            g.setColour (colours::champagne.withMultipliedAlpha (a));
            g.drawRoundedRectangle (s, rad - 2.0f, 1.0f);
        }
        else if (i == hover && isEnabled())
        {
            g.setColour (colours::surface);
            g.fillRoundedRectangle (s, rad - 2.0f);
        }
        if (i > 0 && ! sel && i - 1 != selected)
        {
            g.setColour (colours::border.withAlpha (0.7f * a));
            g.fillRect ((float) getSegmentBounds (i).getX() - 0.5f, b.getY() + 7.0f, 1.0f, b.getHeight() - 14.0f);
        }
        g.setColour ((sel ? colours::glow : (i == hover ? colours::text : colours::text.withAlpha (0.7f))).withMultipliedAlpha (a));
        drawSpacedText (g, labels[i], s, uiFont (fontHeight, true), capsTracking (labels[i], 0.03f), juce::Justification::centred);
    }
}

//==============================================================================
ChoiceGrid::ChoiceGrid (juce::RangedAudioParameter& p, std::vector<Cell> c, int cols, float fh)
    : cells (std::move (c)), columns (juce::jmax (1, cols)), fontHeight (fh), accent (colours::champagne),
      attachment (p, [this] (float v) { value = juce::roundToInt (v); repaint(); })
{
    attachment.sendInitialUpdate();
}

ChoiceGrid::~ChoiceGrid() = default;

int ChoiceGrid::getLitCell() const noexcept
{
    for (size_t i = 0; i < cells.size(); ++i)
        if (cells[i].index == value) return (int) i;
    return -1;
}

juce::Rectangle<int> ChoiceGrid::getCellBounds (int i) const
{
    const int rows = ((int) cells.size() + columns - 1) / columns;
    const int col = i % columns, row = i / columns;
    const int w = getWidth(), h = getHeight();
    const int x0 = (w + kGap) * col / columns, x1 = (w + kGap) * (col + 1) / columns - kGap;
    const int y0 = (h + kGap) * row / juce::jmax (1, rows), y1 = (h + kGap) * (row + 1) / juce::jmax (1, rows) - kGap;
    return { x0, y0, x1 - x0, y1 - y0 };
}

int ChoiceGrid::cellAt (juce::Point<int> p) const
{
    for (int i = 0; i < (int) cells.size(); ++i)
        if (getCellBounds (i).contains (p)) return i;
    return -1;
}

void ChoiceGrid::clickCell (int i)
{
    if (! juce::isPositiveAndBelow (i, (int) cells.size())) return;
    attachment.setValueAsCompleteGesture ((float) cells[(size_t) i].index);
}

void ChoiceGrid::mouseDown (const juce::MouseEvent& e)
{
    if (isEnabled()) clickCell (cellAt (e.getPosition()));
}

void ChoiceGrid::mouseMove (const juce::MouseEvent& e)
{
    const int h = cellAt (e.getPosition());
    if (h != hover) { hover = h; repaint(); }
}

void ChoiceGrid::mouseExit (const juce::MouseEvent&) { hover = -1; repaint(); }

bool ChoiceGrid::textFits() const
{
    for (int i = 0; i < (int) cells.size(); ++i)
        if (spacedTextWidth (cells[(size_t) i].label, uiFont (fontHeight, true), capsTracking (cells[(size_t) i].label, 0.02f)) > (float) getCellBounds (i).getWidth() - 4.0f) return false;
    return true;
}

void ChoiceGrid::paint (juce::Graphics& g)
{
    const float a = isEnabled() ? 1.0f : 0.45f;
    const int lit = getLitCell();
    for (int i = 0; i < (int) cells.size(); ++i)
    {
        const auto r = getCellBounds (i).toFloat().reduced (0.5f);
        const bool sel = i == lit;
        if (sel)
        {
            g.setColour (accent.withAlpha (0.12f * a));
            g.fillRoundedRectangle (r.expanded (1.5f), 7.0f);
            juce::ColourGradient fill (accent.withAlpha (0.34f * a), r.getX(), r.getY(), accent.withAlpha (0.16f * a), r.getX(), r.getBottom(), false);
            g.setGradientFill (fill);
        }
        else
            g.setColour ((i == hover && isEnabled() ? colours::surface : juce::Colours::black.withAlpha (0.32f)).withMultipliedAlpha (a));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour ((sel ? accent : (i == hover ? accent.withAlpha (0.5f) : colours::border)).withMultipliedAlpha (a));
        g.drawRoundedRectangle (r, 6.0f, sel ? 1.2f : 1.0f);
        g.setColour ((sel ? colours::glow : colours::text.withAlpha (0.78f)).withMultipliedAlpha (a));
        drawSpacedText (g, cells[(size_t) i].label, r, uiFont (fontHeight, true), capsTracking (cells[(size_t) i].label, 0.02f), juce::Justification::centred);
    }
}
}
