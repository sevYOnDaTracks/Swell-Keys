#include "EffectsPanel.h"
#include "../Theme/SwellKeysLook.h"
#include "../Rack/RackModules.h"
#include "../../Parameters/Parameters.h"
#include "SwellLang.h"

namespace swellkeys::ui
{
namespace
{
void fillChoices (juce::ComboBox& box, juce::AudioProcessorValueTreeState& state, const char* id)
{
    if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (id)))
        box.addItemList (c->choices, 1);
}

constexpr int kVisualWidth = 250, kRowHeight = 118, kRowGap = 26;
}

void PowerButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const bool on = getToggleState();
    auto r = getLocalBounds().toFloat().reduced (1.5f);
    const float d = juce::jmin (r.getWidth(), r.getHeight());
    r = r.withSizeKeepingCentre (d, d);
    if (on)
    {
        g.setColour (colours::champagne.withAlpha (0.16f));
        g.fillEllipse (r.expanded (1.0f));
    }
    g.setColour (on ? colours::champagne.withAlpha (0.22f) : colours::surface.withAlpha (over ? 1.0f : 0.8f));
    g.fillEllipse (r);
    g.setColour (on ? colours::champagne : (over ? colours::champagne.withAlpha (0.6f) : colours::border));
    g.drawEllipse (r, down ? 1.6f : 1.1f);
    // Power glyph: an open ring with a bar at the top.
    const auto c = r.getCentre();
    const float gr = d * 0.24f;
    juce::Path glyph;
    glyph.addCentredArc (c.x, c.y, gr, gr, 0.0f, juce::degreesToRadians (35.0f), juce::degreesToRadians (325.0f), true);
    glyph.startNewSubPath (c.x, c.y - gr * 1.3f);
    glyph.lineTo (c.x, c.y - gr * 0.25f);
    g.setColour (on ? colours::glow : (over ? colours::text : colours::textDim));
    g.strokePath (glyph, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

EffectsPanel::EffectsPanel (juce::AudioProcessorValueTreeState& s, Effect e, std::function<double()> delayMs, std::function<double()> hostBpm)
    : state (s), effect (e), getDelayMs (std::move (delayMs)), getBpm (std::move (hostBpm)),
      power (e == Effect::delay ? swell::tr ("Switch the delay on or off", "Activer ou couper le delay", "Activar o desactivar el delay")
                                 : swell::tr ("Switch the reverb on or off", "Activer ou couper la reverb", "Activar o desactivar la reverb")),
      mix (s, e == Effect::delay ? params::id::dlyMix : params::id::revMix, "Mix")
{
    namespace id = params::id;
    const bool delay = effect == Effect::delay;
    auto add = [&] (const char* pid, const juce::String& label)
    {
        knobs.push_back (std::make_unique<Knob> (s, pid, label));
        boundIds.add (pid);
        addAndMakeVisible (*knobs.back());
    };
    boundIds.add (delay ? id::dlyOn : id::revOn);
    boundIds.add (delay ? id::dlyMode : id::revAlgo);
    boundIds.add (delay ? id::dlySync : id::revHQ);
    boundIds.add (delay ? id::dlyMix : id::revMix);
    addAndMakeVisible (power);
    addAndMakeVisible (mode);
    addAndMakeVisible (toggle);
    addAndMakeVisible (mix);
    if (delay)
    {
        delayTimeKnob = std::make_unique<Knob> (s, id::dlyTimeMs, swell::tr ("Time", "Temps", "Tiempo"));
        delayDivisionKnob = std::make_unique<Knob> (s, id::dlyDivision, swell::tr ("Time", "Temps", "Tiempo"));
        boundIds.add (id::dlyTimeMs);
        boundIds.add (id::dlyDivision);
        addChildComponent (*delayTimeKnob);
        addChildComponent (*delayDivisionKnob);
        add (id::dlyFeedback, swell::tr ("Feedback", "Feedback", "Feedback"));
        add (id::dlyWidth, swell::tr ("Width", "Largeur", "Anchura"));
        add (id::dlyLowCut, swell::tr ("Low Cut", "Coupe-bas", "Corte graves"));
        add (id::dlyHighCut, swell::tr ("High Cut", "Coupe-haut", "Corte agudos"));
        fillChoices (mode, s, id::dlyMode);
        modeAtt = std::make_unique<ComboAttachment> (s, id::dlyMode, mode);
        mode.setTooltip (swell::tr ("Mono: one line in the centre. Stereo: left and right echo separately. Ping-Pong: every repeat crosses sides.", "Mono : une seule ligne au centre. Stéréo : gauche et droite répètent séparément. Ping-pong : chaque répétition change de côté.", "Mono: una línea en el centro. Estéreo: izquierda y derecha repiten por separado. Ping-pong: cada repetición cambia de lado."));
        toggle.setButtonText ("SYNC");
        toggle.setTooltip (swell::tr ("Sync the delay time to the host tempo (note values, dotted and triplets)", "Cale le temps du delay sur le tempo de l'hôte (valeurs de notes, pointées et triolets)", "Sincroniza el tiempo del delay con el tempo del host (figuras, con puntillo y tresillos)"));
    }
    else
    {
        add (id::revLength, swell::tr ("Length", "Durée", "Duración"));
        add (id::revSize, swell::tr ("Size", "Taille", "Tamaño"));
        add (id::revPredelay, swell::tr ("Pre-delay", "Pré-délai", "Predelay"));
        add (id::revTone, swell::tr ("Tone", "Ton", "Tono"));
        add (id::revDamping, swell::tr ("Damping", "Amorti", "Absorción"));
        add (id::revWidth, swell::tr ("Width", "Largeur", "Anchura"));
        fillChoices (mode, s, id::revAlgo);
        modeAtt = std::make_unique<ComboAttachment> (s, id::revAlgo, mode);
        mode.setTooltip (swell::tr ("Reverb algorithm: Room, Hall, Plate, Chamber or Ambient (each a different space, not just a different length)", "Algorithme de reverb : Room, Hall, Plate, Chamber ou Ambient (chacun est un espace différent, pas seulement une autre durée)", "Algoritmo de reverb: Room, Hall, Plate, Chamber o Ambient (cada uno es un espacio distinto, no solo otra duración)"));
        toggle.setButtonText ("HQ");
        toggle.setTooltip (swell::tr ("High quality: twice the reverb density (smoother tail, more CPU)", "Haute qualité : deux fois plus de densité (queue plus douce, plus de CPU)", "Alta calidad: el doble de densidad (cola más suave, más CPU)"));
    }
    toggle.setClickingTogglesState (true);
    powerAtt = std::make_unique<ButtonAttachment> (s, delay ? id::dlyOn : id::revOn, power);
    toggleAtt = std::make_unique<ButtonAttachment> (s, delay ? id::dlySync : id::revHQ, toggle);

    refresh();
    startTimerHz (15);
}

EffectsPanel::~EffectsPanel() { stopTimer(); }

void EffectsPanel::refresh()
{
    const bool delay = effect == Effect::delay;
    const bool nowOn = state.getRawParameterValue (delay ? params::id::dlyOn : params::id::revOn)->load() >= 0.5f;
    bool changed = nowOn != on;
    on = nowOn;
    if (delay)
    {
        const bool sync = state.getRawParameterValue (params::id::dlySync)->load() >= 0.5f;
        if (sync != synced || delayTimeKnob->isVisible() == delayDivisionKnob->isVisible())
        {
            synced = sync;
            delayTimeKnob->setVisible (! sync);
            delayDivisionKnob->setVisible (sync);
        }
        const double ms = getDelayMs != nullptr ? getDelayMs() : 0.0;
        const double bpm = getBpm != nullptr ? getBpm() : 120.0;
        const auto main = ms < 100.0 ? juce::String (ms, 1) + " ms" : juce::String (juce::roundToInt (ms)) + " ms";
        const auto sub = sync ? juce::String (bpm, std::abs (bpm - std::round (bpm)) < 0.005 ? 0 : 2) + " BPM" : swell::tr ("FREE TIME", "TEMPS LIBRE", "TIEMPO LIBRE");
        const float fb = state.getRawParameterValue (params::id::dlyFeedback)->load();
        changed |= main != readoutMain || sub != readoutSub || std::abs ((float) ms - shownA) > 0.05f || std::abs (fb - shownB) > 0.05f;
        readoutMain = main;
        readoutSub = sub;
        shownA = (float) ms;
        shownB = fb;
    }
    else
    {
        const float len = state.getRawParameterValue (params::id::revLength)->load();
        const float size = state.getRawParameterValue (params::id::revSize)->load();
        changed |= std::abs (len - shownA) > 1.0e-3f || std::abs (size - shownB) > 1.0e-2f;
        shownA = len;
        shownB = size;
    }
    const float a = on ? 1.0f : 0.45f;
    for (auto* c : std::initializer_list<juce::Component*> { &mode, &toggle, &mix }) c->setAlpha (a);
    for (auto& k : knobs) k->setAlpha (a);
    if (delayTimeKnob != nullptr) { delayTimeKnob->setAlpha (a); delayDivisionKnob->setAlpha (a); }
    if (changed) repaint();
}

void EffectsPanel::resized()
{
    auto r = getLocalBounds();
    auto header = r.removeFromTop (kHeaderHeight).reduced (20, 0);
    power.setBounds (header.getX(), header.getCentreY() - 16, 32, 32);
    mode.setBounds (header.getRight() - headerReserve - 170, header.getCentreY() - 16, 170, 32);

    // The picture and the two rows of knobs fill the body: no blank band above or below them.
    auto body = r.reduced (20, 16);
    const int rowH = juce::jmax (kRowHeight, (body.getHeight() - kRowGap) / 2);
    const int top = body.getY();
    visualArea = body.removeFromLeft (kVisualWidth);
    body.removeFromLeft (24);
    const int colW = body.getWidth() / 4;
    auto cell = [&] (int row, int col) { return juce::Rectangle<int> (body.getX() + colW * col, top + row * (rowH + kRowGap), colW, rowH).reduced (4, 0); };

    mix.setBounds (cell (0, 0));
    if (effect == Effect::delay)
    {
        delayTimeKnob->setBounds (cell (0, 1));
        delayDivisionKnob->setBounds (cell (0, 1));
        knobs[0]->setBounds (cell (0, 2));   // feedback
        knobs[1]->setBounds (cell (0, 3));   // width
        knobs[2]->setBounds (cell (1, 0));   // low cut
        knobs[3]->setBounds (cell (1, 1));   // high cut
        toggle.setBounds (cell (1, 2).withSizeKeepingCentre (74, 32).translated (0, -14));
    }
    else
    {
        knobs[0]->setBounds (cell (0, 1));   // length
        knobs[1]->setBounds (cell (0, 2));   // size
        knobs[2]->setBounds (cell (0, 3));   // pre-delay
        knobs[3]->setBounds (cell (1, 0));   // tone
        knobs[4]->setBounds (cell (1, 1));   // damping
        knobs[5]->setBounds (cell (1, 2));   // width
        toggle.setBounds (cell (1, 3).withSizeKeepingCentre (64, 32).translated (0, -14));
    }
    readoutArea = visualArea.reduced (16, 12).removeFromTop (44);
}

void EffectsPanel::paint (juce::Graphics& g)
{
    const bool delay = effect == Effect::delay;
    const float a = on ? 1.0f : 0.45f;
    const auto header = getLocalBounds().removeFromTop (kHeaderHeight).reduced (20, 0).toFloat();
    const float tx = header.getX() + 32.0f + 14.0f;
    g.setColour (on ? colours::text : colours::textDim);
    drawSpacedText (g, delay ? "DELAY" : "REVERB", { tx, header.getY() + 12.0f, 260.0f, 22.0f }, uiFont (17.0f, true), 0.12f, juce::Justification::centredLeft);
    g.setColour (on ? colours::champagne : colours::textDim.withAlpha (0.8f));
    drawSpacedText (g, on ? swell::tr ("ALL PARAMETERS", "TOUS LES PARAMÈTRES", "TODOS LOS PARÁMETROS") : swell::tr ("OFF  -  ALL PARAMETERS", "COUPÉ  -  TOUS LES PARAMÈTRES", "APAGADO  -  TODOS LOS PARÁMETROS"), { tx, header.getY() + 34.0f, 260.0f, 16.0f },
                    uiFont (12.0f, true), 0.2f, juce::Justification::centredLeft);
    g.setColour (colours::border.withAlpha (0.55f));
    g.fillRect (20.0f, (float) kHeaderHeight - 0.5f, (float) getWidth() - 40.0f, 1.0f);

    const auto v = visualArea.toFloat();
    visuals::drawWell (g, v);
    if (delay)
    {
        visuals::drawEchoes (g, v.withTrimmedTop (60.0f), (double) shownA, shownB, a);
        g.setColour ((synced ? colours::glow : colours::text).withAlpha (a));
        g.setFont (uiFont (20.0f, true));
        g.drawText (readoutMain, readoutArea.withHeight (26), juce::Justification::centredLeft, true);
        g.setColour (colours::textDim.withAlpha (a));
        drawSpacedText (g, readoutSub, readoutArea.withTrimmedTop (26).toFloat(), uiFont (12.0f, true), capsTracking (readoutSub, 0.15f), juce::Justification::centredLeft);
    }
    else
        visuals::drawRings (g, v.reduced (10.0f), shownA, shownB, a);
}
}
