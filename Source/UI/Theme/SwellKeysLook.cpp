#include "SwellKeysLook.h"
#include "BinaryData.h"

namespace swellkeys::ui
{
namespace
{
// Geist (SIL Open Font License 1.1, see Resources/Fonts/OFL.txt), embedded so every platform draws the same
// letters as the other Swell Audio plug-ins. Loaded once, released by JUCE at shutdown.
class EmbeddedFonts : public juce::DeletedAtShutdown
{
public:
    EmbeddedFonts()
        : regular (juce::Typeface::createSystemTypefaceFor (BinaryData::geist_regular_ttf, (size_t) BinaryData::geist_regular_ttfSize)),
          semibold (juce::Typeface::createSystemTypefaceFor (BinaryData::geist_semibold_ttf, (size_t) BinaryData::geist_semibold_ttfSize)) {}
    ~EmbeddedFonts() override { clearSingletonInstance(); }

    const juce::Typeface::Ptr regular, semibold;
    JUCE_DECLARE_SINGLETON_INLINE (EmbeddedFonts, false)
};

// Geist is drawn a little larger than Avenir Next at the same JUCE height (taller x-height): scaled so the
// sizes chosen across the interface keep their cap height and still fit their boxes.
constexpr float geistScale = 0.94f;

juce::Font geist (const juce::Typeface::Ptr& face, float height)
{
    if (face == nullptr)   // never expected: the fonts are compiled in
        return juce::Font (juce::FontOptions (height * geistScale));
    return juce::Font (juce::FontOptions (face).withHeight (height * geistScale));
}
}

juce::TextLayout SwellKeysLook::layoutTooltip (const juce::String& text, juce::Colour colour)
{
    constexpr float maxWidth = 400.0f;
    juce::AttributedString s;
    s.setJustification (juce::Justification::centred);
    s.append (text, uiFont (13.0f, true), colour);
    juce::TextLayout tl;
    tl.createLayoutWithBalancedLineLengths (s, maxWidth);
    return tl;
}

juce::Rectangle<int> SwellKeysLook::getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea)
{
    const auto tl = layoutTooltip (tipText, juce::Colours::black);
    const int w = (int) (tl.getWidth() + 14.0f), h = (int) (tl.getHeight() + 6.0f);
    return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                 screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6, w, h)
        .constrainedWithin (parentArea);
}

void SwellKeysLook::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    const juce::Rectangle<int> bounds (width, height);
    g.setColour (findColour (juce::TooltipWindow::backgroundColourId));
    g.fillRoundedRectangle (bounds.toFloat(), 3.0f);
    g.setColour (findColour (juce::TooltipWindow::outlineColourId));
    g.drawRoundedRectangle (bounds.toFloat().reduced (0.5f, 0.5f), 3.0f, 1.0f);
    layoutTooltip (text, findColour (juce::TooltipWindow::textColourId)).draw (g, bounds.toFloat().reduced (7.0f, 3.0f));
}

juce::Font uiFont (float height, bool bold)
{
    auto* fonts = EmbeddedFonts::getInstance();
    return geist (bold ? fonts->semibold : fonts->regular, height);
}

juce::Font displayFont (float height, bool semibold)
{
    auto* fonts = EmbeddedFonts::getInstance();
    return geist (semibold ? fonts->semibold : fonts->regular, height);
}

void drawSpacedText (juce::Graphics& g, const juce::String& t, juce::Rectangle<float> r, juce::Font f, float kerning, juce::Justification j)
{
    g.setFont (f.withExtraKerningFactor (kerning));
    g.drawText (t, r, j, false);
}

void drawStar (juce::Graphics& g, juce::Rectangle<float> area, bool filled, juce::Colour colour)
{
    const auto c = area.getCentre();
    const float ro = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f, ri = ro * 0.45f;
    juce::Path star;
    for (int i = 0; i < 10; ++i)
    {
        const float a = juce::MathConstants<float>::pi * (float) i / 5.0f;
        const auto pt = c.getPointOnCircumference (i % 2 == 0 ? ro : ri, a);
        if (i == 0) star.startNewSubPath (pt); else star.lineTo (pt);
    }
    star.closeSubPath();
    g.setColour (colour);
    if (filled) g.fillPath (star);
    else g.strokePath (star, juce::PathStrokeType (1.3f, juce::PathStrokeType::mitered));
}

SwellKeysLook::SwellKeysLook()
{
    using namespace colours;
    setColour (juce::ResizableWindow::backgroundColourId, background);
    setColour (juce::PopupMenu::backgroundColourId, panel);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, champagne);
    setColour (juce::PopupMenu::highlightedTextColourId, background);
    setColour (juce::PopupMenu::headerTextColourId, champagne);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::arrowColourId, champagne);
    setColour (juce::Label::textColourId, text);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::highlightColourId, champagne.withAlpha (0.35f));
    setColour (juce::CaretComponent::caretColourId, champagne);
    setColour (juce::TooltipWindow::backgroundColourId, surface);
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, border);
    setColour (juce::ScrollBar::thumbColourId, border);
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::AlertWindow::backgroundColourId, panel);
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::AlertWindow::outlineColourId, champagne.withAlpha (0.5f));
    setColour (juce::TextEditor::backgroundColourId, surface);
    setColour (juce::TextEditor::outlineColourId, border);
    setColour (juce::TextEditor::focusedOutlineColourId, champagne.withAlpha (0.7f));
    setColour (juce::ComboBox::backgroundColourId, surface);
    setColour (juce::ComboBox::outlineColourId, border);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, glow);
    setColour (juce::ToggleButton::textColourId, text);
    setColour (juce::ToggleButton::tickColourId, champagne);
    setColour (juce::ToggleButton::tickDisabledColourId, border);
    setColour (juce::ScrollBar::trackColourId, juce::Colours::transparentBlack);
}

void SwellKeysLook::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    using namespace colours;
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (2.0f);
    const float size = juce::jmin (bounds.getWidth(), bounds.getHeight());
    const auto c = bounds.getCentre();
    const float radius = size * 0.5f;
    const float arcR = radius - 2.0f;
    const float bodyR = radius * 0.72f;
    const bool hot = s.isMouseOverOrDragging();
    const float angle = start + pos * (end - start);

    // Track and value arc (champagne). Bipolar sliders draw from the centre.
    juce::Path track;
    track.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, start, end, true);
    g.setColour (border);
    g.strokePath (track, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const float from = bipolar ? (start + end) * 0.5f : start;
    juce::Path arc;
    arc.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
    g.setColour (champagne.withAlpha (hot ? 0.28f : 0.16f));
    g.strokePath (arc, juce::PathStrokeType (6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (hot ? glow : champagne);
    g.strokePath (arc, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Machined body: dark radial gradient, thin bevel, subtle brushed rings.
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillEllipse (juce::Rectangle<float> (bodyR * 2.0f + 6.0f, bodyR * 2.0f + 6.0f).withCentre (c.translated (0, 2.5f)));
    juce::ColourGradient body (juce::Colour (0xff3a3d42), c.x - bodyR * 0.6f, c.y - bodyR * 0.8f,
                               juce::Colour (0xff121417), c.x + bodyR * 0.5f, c.y + bodyR, true);
    g.setGradientFill (body);
    g.fillEllipse (juce::Rectangle<float> (bodyR * 2.0f, bodyR * 2.0f).withCentre (c));
    for (int i = 1; i < 5; ++i)
    {
        g.setColour (juce::Colours::white.withAlpha (0.025f));
        g.drawEllipse (juce::Rectangle<float> (bodyR * 2.0f * (float) i / 5.0f, bodyR * 2.0f * (float) i / 5.0f).withCentre (c), 0.8f);
    }
    g.setColour (juce::Colours::white.withAlpha (0.12f));
    g.drawEllipse (juce::Rectangle<float> (bodyR * 2.0f, bodyR * 2.0f).withCentre (c), 1.0f);

    // Pointer.
    const auto p1 = c.getPointOnCircumference (bodyR * 0.35f, angle);
    const auto p2 = c.getPointOnCircumference (bodyR * 0.88f, angle);
    g.setColour (hot ? glow : champagne);
    g.drawLine ({ p1, p2 }, 2.4f);
}

void SwellKeysLook::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    using namespace colours;
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = b.getToggleState();
    over = over && b.isEnabled();
    g.setColour (on ? champagne.withAlpha (0.18f) : surface.withAlpha (over ? 1.0f : 0.8f));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (on ? champagne : (over ? champagne.withAlpha (0.6f) : border));
    g.drawRoundedRectangle (r, 6.0f, down ? 1.6f : 1.0f);
}

void SwellKeysLook::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool over, bool)
{
    using namespace colours;
    g.setColour (! b.isEnabled() ? textDim.withAlpha (0.6f) : b.getToggleState() ? glow : (over ? text : text.withAlpha (0.85f)));
    // Tracking only on all-caps labels (SYNC, HQ, LIN, EXP); spaced sentence case ("Rescan Library") looks cheap.
    const auto label = b.getButtonText();
    const float tracking = capsTracking (label, 0.08f);
    drawSpacedText (g, label, b.getLocalBounds().toFloat(), getTextButtonFont (b, b.getHeight()), tracking, juce::Justification::centred);
}

void SwellKeysLook::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    using namespace colours;
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
    g.setColour (surface);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (box.isMouseOver() ? champagne.withAlpha (0.6f) : border);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);
    juce::Path chevron;
    const float cx = (float) w - 14.0f, cy = (float) h * 0.5f;
    chevron.startNewSubPath (cx - 4.0f, cy - 2.0f); chevron.lineTo (cx, cy + 2.0f); chevron.lineTo (cx + 4.0f, cy - 2.0f);
    g.setColour (champagne);
    g.strokePath (chevron, juce::PathStrokeType (1.5f));
}

void SwellKeysLook::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (8, 1, box.getWidth() - 34, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

void SwellKeysLook::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
{
    g.fillAll (colours::panel);
    g.setColour (colours::border);
    g.drawRect (0, 0, w, h, 1);
}

juce::Label* SwellKeysLook::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setFont (uiFont (13.0f));
    l->setColour (juce::Label::textColourId, colours::text);
    l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    l->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    l->setJustificationType (juce::Justification::centred);
    return l;
}

void SwellKeysLook::drawLabel (juce::Graphics& g, juce::Label& l)
{
    if (l.isBeingEdited()) return;
    g.setColour (l.findColour (juce::Label::textColourId).withMultipliedAlpha (l.isEnabled() ? 1.0f : 0.5f));
    g.setFont (getLabelFont (l));
    g.drawFittedText (l.getText(), l.getLocalBounds(), l.getJustificationType(), 1, 1.0f);
}

void SwellKeysLook::drawTextEditorOutline (juce::Graphics& g, int w, int h, juce::TextEditor& e)
{
    g.setColour (e.hasKeyboardFocus (true) ? colours::champagne.withAlpha (0.7f) : colours::border);
    g.drawRoundedRectangle (juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f), 8.0f, 1.0f);
}

void SwellKeysLook::fillTextEditorBackground (juce::Graphics& g, int w, int h, juce::TextEditor&)
{
    g.setColour (colours::surface);
    g.fillRoundedRectangle (juce::Rectangle<float> (0, 0, (float) w, (float) h), 8.0f);
}
}
