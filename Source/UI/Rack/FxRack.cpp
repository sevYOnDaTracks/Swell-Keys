#include "FxRack.h"
#include "RackModules.h"
#include "../Theme/SwellKeysLook.h"
#include "../../PluginProcessor.h"
#include <algorithm>

namespace swellkeys::ui
{
FxRack::FxRack (SwellKeysProcessor& p)
{
    // Only effects that really run in the chain (voices -> Delay -> Reverb), in its order.
    addModule (std::make_unique<DelayModule> (p), rackpos::delay);
    addModule (std::make_unique<ReverbModule> (p), rackpos::reverb);
    addChildComponent (leftChevron);
    addChildComponent (rightChevron);
    leftChevron.onClick = [this] { stepModule (-1); };
    rightChevron.onClick = [this] { stepModule (+1); };
    startTimerHz (30);
}

FxRack::~FxRack() { stopTimer(); }

void FxRack::addModule (std::unique_ptr<FxModule> m, int chainPosition)
{
    if (m == nullptr) return;
    m->setChainPosition (chainPosition);
    m->onExpand = [this] (const juce::String& id) { if (onExpand != nullptr) onExpand (id); };
    m->onBackgroundDrag = [this] (int phase, juce::Point<int> pos) { backgroundDrag (phase, pos); };
    addAndMakeVisible (*m);
    modules.push_back (std::move (m));
    std::stable_sort (modules.begin(), modules.end(), [] (const auto& a, const auto& b) { return a->getChainPosition() < b->getChainPosition(); });
    leftChevron.toFront (false);
    rightChevron.toFront (false);
    resized();
}

std::unique_ptr<FxModule> FxRack::removeModule (const juce::String& id)
{
    for (auto it = modules.begin(); it != modules.end(); ++it)
        if ((*it)->getModuleId() == id)
        {
            auto m = std::move (*it);
            modules.erase (it);
            removeChildComponent (m.get());
            m->onExpand = nullptr;
            m->onBackgroundDrag = nullptr;
            resized();
            return m;
        }
    return nullptr;
}

FxModule* FxRack::findModule (const juce::String& id) const noexcept
{
    for (auto& m : modules)
        if (m->getModuleId() == id) return m.get();
    return nullptr;
}

juce::StringArray FxRack::getModuleIds() const
{
    juce::StringArray ids;
    for (auto& m : modules) ids.add (m->getModuleId());
    return ids;
}

int FxRack::contentWidth() const noexcept
{
    int w = 0;
    for (auto& m : modules) w += m->preferredWidth();
    return w + kGap * juce::jmax (0, (int) modules.size() - 1);
}

int FxRack::moduleWidth (size_t index) const noexcept
{
    const int min = modules[index]->preferredWidth();
    if (isOverflowing()) return min;
    // Everything fits: the modules fill the rack edge to edge. Equal widths when every minimum allows it (the last
    // module takes the rounding remainder), otherwise each minimum plus an equal share of the free width.
    const int n = (int) modules.size();
    const int avail = getWidth() - kGap * (n - 1);
    const bool last = index == modules.size() - 1;
    int widest = 0;
    for (auto& m : modules) widest = juce::jmax (widest, m->preferredWidth());
    if (widest <= avail / n) return avail / n + (last ? avail - (avail / n) * n : 0);
    const int free = getWidth() - contentWidth(), share = free / n;
    return min + share + (last ? free - share * n : 0);
}

juce::Rectangle<int> FxRack::getStripArea() const noexcept
{
    auto r = getLocalBounds();
    if (isOverflowing()) r.removeFromBottom (kDotsHeight);
    return r;
}

void FxRack::resized()
{
    offset = target = juce::jlimit (0.0f, (float) getMaxScroll(), target);
    layoutModules();
}

void FxRack::layoutModules()
{
    const auto strip = getStripArea();
    int x = strip.getX() - juce::roundToInt (offset);
    for (size_t i = 0; i < modules.size(); ++i)
    {
        const int w = moduleWidth (i);
        modules[i]->setBounds (x, strip.getY(), w, strip.getHeight());
        x += w + kGap;
    }
    const bool over = isOverflowing();
    leftChevron.setBounds (strip.withWidth (kChevronWidth));
    rightChevron.setBounds (strip.withTrimmedLeft (strip.getWidth() - kChevronWidth));
    leftChevron.setVisible (isChevronShown (false));
    rightChevron.setVisible (isChevronShown (true));
    if (over) repaint (getLocalBounds().removeFromBottom (kDotsHeight));
}

bool FxRack::isChevronShown (bool right) const noexcept
{
    if (! isOverflowing()) return false;
    return right ? juce::roundToInt (offset) < getMaxScroll() : juce::roundToInt (offset) > 0;
}

void FxRack::setScrollOffset (int px, bool animate)
{
    target = (float) juce::jlimit (0, getMaxScroll(), px);
    if (! animate)
    {
        offset = target;
        layoutModules();
    }
}

void FxRack::stepModule (int direction)
{
    // Snap so the next (previous) module's left edge comes to the left of the strip (clamped at both ends).
    const int current = juce::roundToInt (target);
    int x = 0, best = direction > 0 ? getMaxScroll() : 0;
    std::vector<int> starts;
    for (auto& m : modules) { starts.push_back (x); x += m->preferredWidth() + kGap; }
    if (direction > 0)
    {
        for (auto s : starts) if (s > current + 1) { best = s; break; }
    }
    else
    {
        for (auto it = starts.rbegin(); it != starts.rend(); ++it) if (*it < current - 1) { best = *it; break; }
    }
    setScrollOffset (best, true);
}

void FxRack::timerCallback()
{
    if (std::abs (target - offset) > 0.5f)
    {
        offset += (target - offset) * 0.35f;
        if (std::abs (target - offset) <= 0.5f) offset = target;
        layoutModules();
    }
    for (auto& m : modules) m->refresh();
}

void FxRack::refresh()
{
    for (auto& m : modules) m->refresh();
}

void FxRack::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! isOverflowing()) { juce::Component::mouseWheelMove (e, w); return; }
    const float delta = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
    setScrollOffset (juce::roundToInt (target - delta * 240.0f), false);
}

void FxRack::backgroundDrag (int phase, juce::Point<int> pos)
{
    if (! isOverflowing()) return;
    if (phase == 0) { dragActive = true; dragStartX = pos.x; dragStartOffset = offset; }
    else if (phase == 1 && dragActive) setScrollOffset (juce::roundToInt (dragStartOffset - (float) (pos.x - dragStartX)), false);
    else dragActive = false;
}

void FxRack::mouseDown (const juce::MouseEvent& e) { backgroundDrag (0, e.getPosition()); }
void FxRack::mouseDrag (const juce::MouseEvent& e) { backgroundDrag (1, e.getPosition()); }
void FxRack::mouseUp (const juce::MouseEvent& e) { backgroundDrag (2, e.getPosition()); }

void FxRack::paint (juce::Graphics& g)
{
    if (! isOverflowing()) return;
    // Dots under the strip: one per module, lit when the module is on screen.
    const auto dots = getLocalBounds().removeFromBottom (kDotsHeight).toFloat();
    const float step = 12.0f;
    float x = dots.getCentreX() - step * (float) (modules.size() - 1) * 0.5f;
    for (auto& m : modules)
    {
        const bool shown = m->getBounds().intersects (getStripArea());
        const float d = shown ? 6.0f : 5.0f;
        g.setColour (shown ? colours::champagne : colours::border);
        g.fillEllipse (juce::Rectangle<float> (d, d).withCentre ({ x, dots.getCentreY() + 2.0f }));
        x += step;
    }
}

void FxRack::Chevron::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto b = getLocalBounds().toFloat();
    // Edge fade over the modules, from the page background.
    const auto bg = colours::background;
    juce::ColourGradient fade (bg, right ? b.getRight() : b.getX(), 0.0f, bg.withAlpha (0.0f), right ? b.getX() : b.getRight(), 0.0f, false);
    fade.addColour (0.45, bg.withAlpha (0.85f));
    g.setGradientFill (fade);
    g.fillRect (b);
    const auto c = juce::Rectangle<float> (24.0f, 24.0f).withCentre ({ right ? b.getRight() - 14.0f : b.getX() + 14.0f, b.getCentreY() });
    g.setColour (over ? colours::surface : colours::panel);
    g.fillEllipse (c);
    g.setColour (over ? colours::champagne : colours::border);
    g.drawEllipse (c.reduced (0.5f), down ? 1.6f : 1.0f);
    juce::Path p;
    const auto m = c.getCentre();
    const float s = right ? 1.0f : -1.0f;
    p.startNewSubPath (m.x - 2.0f * s, m.y - 5.0f);
    p.lineTo (m.x + 3.0f * s, m.y);
    p.lineTo (m.x - 2.0f * s, m.y + 5.0f);
    g.setColour (over ? colours::glow : colours::champagne);
    g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}
}
