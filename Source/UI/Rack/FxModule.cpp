#include "FxModule.h"
#include "../Components/EffectsPanel.h"
#include "../Components/Controls.h"
#include "../Theme/SwellKeysLook.h"
#include "SwellLang.h"

namespace swellkeys::ui
{
namespace
{
constexpr int kPowerSize = 24, kChevronW = 8, kDot = 6;
constexpr float kBadgeFont = 11.0f;
}

FxModule::FxModule (const juce::String& id, const juce::String& t) : moduleId (id), title (t) { setComponentID (id); }
FxModule::~FxModule() = default;

void FxModule::bindPower (juce::AudioProcessorValueTreeState& s, const juce::String& paramId, const juce::String& tip)
{
    state = &s;
    power = std::make_unique<PowerButton> (tip);
    addAndMakeVisible (*power);
    powerAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (s, paramId, *power);
    on = power->getToggleState();
}

void FxModule::setParameters (juce::AudioProcessorValueTreeState& s, const juce::StringArray& ids)
{
    state = &s;
    parameterIds = ids;
}

void FxModule::addBodyControl (juce::Component& c)
{
    bodyControls.addIfNotAlreadyThere (&c);
    addAndMakeVisible (c);
}

void FxModule::addHeaderControl (juce::Component& c, int width)
{
    headerControls.push_back ({ &c, width });
    addAndMakeVisible (c);
}

void FxModule::setHeaderBadge (const juce::String& text)
{
    if (text == badge) return;
    badge = text;
    resized();
    repaint (getHeaderBounds());
}

float FxModule::titleWidth() const { return spacedTextWidth (title, uiFont (kTitleFont, true), capsTracking (title, kTitleKerning)); }

void FxModule::resized()
{
    auto header = getHeaderBounds();
    int x = kPad;
    if (power != nullptr)
    {
        power->setBounds (x, header.getCentreY() - kPowerSize / 2, kPowerSize, kPowerSize);
        x += kPowerSize + 8;
    }
    else
        x += 4;
    int right = header.getRight() - kPad;
    for (auto& hc : headerControls)
    {
        hc.c->setBounds (right - hc.width, header.getCentreY() - 11, hc.width, 22);
        right -= hc.width + 6;
    }
    const int tw = (int) std::ceil (titleWidth());
    expandArea = { x - 2, 0, tw + 4 + (canExpand() ? 4 + kChevronW + 2 : 0), kHeaderHeight };
    const int dotX = expandArea.getRight() + 4;
    badgeArea = {};
    if (badge.isNotEmpty())
    {
        const int bw = (int) std::ceil (spacedTextWidth (badge, uiFont (kBadgeFont, true), capsTracking (badge, 0.12f))) + 12;
        badgeArea = { dotX + kDot + 6, header.getCentreY() - 9, bw, 18 };
    }
    layoutBody (getBodyBounds().reduced (kPad, 0).withTrimmedTop (8).withTrimmedBottom (kPad));
}

int FxModule::headerSlack() const
{
    int leftEnd = expandArea.getRight() + 4 + kDot;
    if (! badgeArea.isEmpty()) leftEnd = badgeArea.getRight();
    int rightStart = getWidth() - kPad;
    for (auto& hc : headerControls) rightStart = juce::jmin (rightStart, hc.c->getX());
    return rightStart - (leftEnd + 4);
}

void FxModule::refresh()
{
    const bool nowOn = power == nullptr || power->getToggleState();
    const bool tail = tailSource != nullptr && tailSource();
    if (nowOn != on)
    {
        on = nowOn;
        repaint();
    }
    for (auto* c : bodyControls)
        if (std::abs (c->getAlpha() - getBodyAlpha()) > 1.0e-3f) c->setAlpha (getBodyAlpha());
    for (auto& hc : headerControls)
        if (std::abs (hc.c->getAlpha() - getBodyAlpha()) > 1.0e-3f) hc.c->setAlpha (getBodyAlpha());
    if (tail != tailLit)
    {
        tailLit = tail;
        repaint (getHeaderBounds());
    }
    refreshBody();
}

void FxModule::resetToDefaults()
{
    if (state == nullptr) return;
    for (auto& id : parameterIds)
        if (auto* p = state->getParameter (id))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->getDefaultValue());
            p->endChangeGesture();
        }
}

void FxModule::expand()
{
    if (canExpand() && onExpand != nullptr) onExpand (moduleId);
}

void FxModule::showHeaderMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader (title);
    menu.addItem (1, swell::tr ("Reset module", "Réinitialiser le module", "Restablecer módulo"), ! parameterIds.isEmpty());
    if (canExpand()) menu.addItem (2, swell::tr ("Open details", "Ouvrir les détails", "Abrir detalles"));
    juce::Component::SafePointer<FxModule> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe] (int r)
    {
        if (safe == nullptr) return;
        if (r == 1) safe->resetToDefaults();
        else if (r == 2) safe->expand();
    });
}

void FxModule::mouseDown (const juce::MouseEvent& e)
{
    dragging = false;
    downInExpand = false;
    if (e.mods.isPopupMenu())
    {
        if (getHeaderBounds().contains (e.getPosition())) showHeaderMenu();
        return;
    }
    downInExpand = canExpand() && expandArea.contains (e.getPosition());
    if (onBackgroundDrag != nullptr && getParentComponent() != nullptr)
        onBackgroundDrag (0, getParentComponent()->getLocalPoint (this, e.getPosition()));
}

void FxModule::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) return;
    if (e.getDistanceFromDragStart() > 4) dragging = true;
    if (dragging && onBackgroundDrag != nullptr && getParentComponent() != nullptr)
        onBackgroundDrag (1, getParentComponent()->getLocalPoint (this, e.getPosition()));
}

void FxModule::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) return;
    if (onBackgroundDrag != nullptr && getParentComponent() != nullptr)
        onBackgroundDrag (2, getParentComponent()->getLocalPoint (this, e.getPosition()));
    if (! dragging && downInExpand && expandArea.contains (e.getPosition())) expand();
    dragging = false;
}

void FxModule::mouseMove (const juce::MouseEvent& e)
{
    const bool h = canExpand() && expandArea.contains (e.getPosition());
    if (h != hoverExpand)
    {
        hoverExpand = h;
        setMouseCursor (h ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint (getHeaderBounds());
    }
}

void FxModule::mouseExit (const juce::MouseEvent&)
{
    if (hoverExpand) { hoverExpand = false; repaint (getHeaderBounds()); }
}

void FxModule::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    // Card: a dark rounded panel with a soft top light.
    juce::ColourGradient fill (colours::surface.withAlpha (on ? 0.95f : 0.7f), r.getX(), r.getY(), colours::panel, r.getX(), r.getY() + 120.0f, false);
    g.setGradientFill (fill);
    g.fillRoundedRectangle (r, 12.0f);
    g.setColour (on ? colours::champagne.withAlpha (0.42f) : colours::border.withAlpha (0.85f));
    g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.0f);
    if (on)
    {
        // A lit top edge fading out at both ends (as on the banner).
        juce::ColourGradient edge (colours::champagne.withAlpha (0.0f), r.getX() + 12.0f, 0.0f, colours::champagne.withAlpha (0.0f), r.getRight() - 12.0f, 0.0f, false);
        edge.addColour (0.5, colours::champagne.withAlpha (0.85f));
        g.setGradientFill (edge);
        g.fillRect (r.getX() + 12.0f, r.getY() + 0.5f, r.getWidth() - 24.0f, 1.3f);
    }

    // Header: name, chevron, tail dot, badge.
    const auto header = getHeaderBounds().toFloat();
    const float tx = (float) expandArea.getX() + 2.0f;
    g.setColour (on ? (hoverExpand ? colours::glow : colours::text) : colours::textDim);
    drawSpacedText (g, title, { tx, header.getY(), titleWidth() + 4.0f, header.getHeight() }, uiFont (kTitleFont, true), capsTracking (title, kTitleKerning),
                    juce::Justification::centredLeft);
    if (canExpand())
    {
        const float cx = (float) expandArea.getRight() - (float) kChevronW * 0.5f - 2.0f, cy = header.getCentreY();
        juce::Path chevron;
        chevron.startNewSubPath (cx - 2.5f, cy - 4.0f);
        chevron.lineTo (cx + 2.0f, cy);
        chevron.lineTo (cx - 2.5f, cy + 4.0f);
        g.setColour (hoverExpand ? colours::glow : colours::champagne.withAlpha (on ? 0.85f : 0.5f));
        g.strokePath (chevron, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    const auto dot = juce::Rectangle<float> ((float) kDot, (float) kDot).withCentre ({ (float) expandArea.getRight() + 4.0f + (float) kDot * 0.5f, header.getCentreY() });
    if (tailLit)
    {
        g.setColour (colours::glow.withAlpha (0.22f));
        g.fillEllipse (dot.expanded (3.0f));
        g.setColour (colours::glow);
        g.fillEllipse (dot);
    }
    else
    {
        g.setColour (colours::border);
        g.drawEllipse (dot.reduced (0.5f), 1.0f);
    }
    if (! badgeArea.isEmpty())
    {
        const auto b = badgeArea.toFloat();
        g.setColour (colours::champagne.withAlpha (0.16f));
        g.fillRoundedRectangle (b, b.getHeight() * 0.5f);
        g.setColour (colours::champagne.withAlpha (0.8f));
        g.drawRoundedRectangle (b.reduced (0.5f), b.getHeight() * 0.5f, 1.0f);
        g.setColour (colours::glow);
        drawSpacedText (g, badge, b, uiFont (kBadgeFont, true), capsTracking (badge, 0.12f), juce::Justification::centred);
    }
    g.setColour (colours::border.withAlpha (0.55f));
    g.fillRect (r.getX() + 12.0f, header.getBottom() - 0.5f, r.getWidth() - 24.0f, 1.0f);

    paintBody (g, getBodyBounds().reduced (kPad, 0).withTrimmedTop (8).withTrimmedBottom (kPad));
}
}
