#include "ModuleEditor.h"
#include "../Theme/SwellKeysLook.h"
#include "../../PluginProcessor.h"

namespace swellkeys::ui
{
ModuleEditor::ModuleEditor (SwellKeysProcessor& p) : proc (p)
{
    setWantsKeyboardFocus (true);
    closeButton.onClick = [this] { close(); };
}

ModuleEditor::~ModuleEditor() = default;

bool ModuleEditor::open (const juce::String& moduleId)
{
    if (moduleId != "delay" && moduleId != "reverb") return false;
    const auto effect = moduleId == "delay" ? EffectsPanel::Effect::delay : EffectsPanel::Effect::reverb;
    if (panel == nullptr || panel->getEffect() != effect)
    {
        panel = std::make_unique<EffectsPanel> (proc.apvts, effect, [this] { return proc.getDelayTimeMs(); }, [this] { return proc.getHostBpm(); });
        panel->setHeaderRightReserve (52);
        addAndMakeVisible (*panel);
        panel->addAndMakeVisible (closeButton);   // in the panel's header (siblings never overlap)
    }
    shownId = moduleId;
    resized();
    panel->refresh();
    setVisible (true);
    toFront (false);
    if (isShowing()) grabKeyboardFocus();
    return true;
}

void ModuleEditor::close()
{
    if (! isVisible()) return;
    setVisible (false);
    panel.reset();   // its timer stops with it
    shownId.clear();
    if (onClose != nullptr) onClose();
}

bool ModuleEditor::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::escapeKey) { close(); return true; }
    return false;
}

void ModuleEditor::resized()
{
    if (panel != nullptr) panel->setBounds (getLocalBounds());
    closeButton.setBounds (getWidth() - 20 - 36, (EffectsPanel::kHeaderHeight - 36) / 2, 36, 36);
}

void ModuleEditor::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (r.translated (0.0f, 3.0f), 14.0f);
    juce::ColourGradient fill (colours::surface, r.getX(), r.getY(), colours::panel, r.getX(), r.getY() + 200.0f, false);
    g.setGradientFill (fill);
    g.fillRoundedRectangle (r, 14.0f);
    g.setColour (colours::champagne.withAlpha (0.45f));
    g.drawRoundedRectangle (r.reduced (0.5f), 14.0f, 1.0f);
    juce::ColourGradient edge (colours::champagne.withAlpha (0.0f), r.getX() + 14.0f, 0.0f, colours::champagne.withAlpha (0.0f), r.getRight() - 14.0f, 0.0f, false);
    edge.addColour (0.5, colours::champagne.withAlpha (0.85f));
    g.setGradientFill (edge);
    g.fillRect (r.getX() + 14.0f, r.getY() + 0.5f, r.getWidth() - 28.0f, 1.3f);
}
}
