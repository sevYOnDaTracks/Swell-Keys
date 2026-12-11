#include "EffectsPanel.h"
#include "../Theme/SwellKeysLook.h"
#include "../../Parameters/Parameters.h"

namespace swellkeys::ui
{
namespace
{
void fillChoices (juce::ComboBox& box, juce::AudioProcessorValueTreeState& state, const char* id)
{
    if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (id)))
        box.addItemList (c->choices, 1);
}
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

EffectsPanel::EffectsPanel (juce::AudioProcessorValueTreeState& s, std::function<double()> delayMs, std::function<double()> hostBpm)
    : state (s), getDelayMs (std::move (delayMs)), getBpm (std::move (hostBpm)),
      delayMix (s, params::id::dlyMix, "Mix", Knob::Style::compact),
      delayTime (s, params::id::dlyTimeMs, "Time", Knob::Style::compact),
      delayDivision (s, params::id::dlyDivision, "Time", Knob::Style::compact),
      delayFeedback (s, params::id::dlyFeedback, "Feedback", Knob::Style::compact),
      delayWidth (s, params::id::dlyWidth, "Width", Knob::Style::compact),
      delayLowCut (s, params::id::dlyLowCut, "Low Cut", Knob::Style::compact),
      delayHighCut (s, params::id::dlyHighCut, "High Cut", Knob::Style::compact),
      reverbMix (s, params::id::revMix, "Mix", Knob::Style::compact),
      reverbLength (s, params::id::revLength, "Length", Knob::Style::compact),
      reverbSize (s, params::id::revSize, "Size", Knob::Style::compact),
      reverbPredelay (s, params::id::revPredelay, "Pre-delay", Knob::Style::compact),
      reverbTone (s, params::id::revTone, "Tone", Knob::Style::compact),
      reverbDamping (s, params::id::revDamping, "Damping", Knob::Style::compact),
      reverbWidth (s, params::id::revWidth, "Width", Knob::Style::compact)
{
    for (auto* c : std::initializer_list<juce::Component*> { &delayPower, &delayMode, &delayMix, &delayTime, &delayDivision, &delayFeedback, &delayWidth,
                                                              &delayLowCut, &delayHighCut, &delaySync,
                                                              &reverbPower, &reverbAlgo, &reverbMix, &reverbLength, &reverbSize, &reverbPredelay,
                                                              &reverbTone, &reverbDamping, &reverbWidth, &reverbHQ })
        addAndMakeVisible (c);

    fillChoices (delayMode, s, params::id::dlyMode);
    fillChoices (reverbAlgo, s, params::id::revAlgo);
    delayModeAtt = std::make_unique<ComboAttachment> (s, params::id::dlyMode, delayMode);
    reverbAlgoAtt = std::make_unique<ComboAttachment> (s, params::id::revAlgo, reverbAlgo);
    delayMode.setTooltip ("Mono: one line in the centre. Stereo: left and right echo separately. Ping-Pong: every repeat crosses sides.");
    reverbAlgo.setTooltip ("Reverb algorithm: Room, Hall, Plate, Chamber or Ambient (each a different space, not just a different length)");

    for (auto* b : { &delaySync, &reverbHQ }) b->setClickingTogglesState (true);
    delayPowerAtt = std::make_unique<ButtonAttachment> (s, params::id::dlyOn, delayPower);
    delaySyncAtt = std::make_unique<ButtonAttachment> (s, params::id::dlySync, delaySync);
    reverbPowerAtt = std::make_unique<ButtonAttachment> (s, params::id::revOn, reverbPower);
    reverbHQAtt = std::make_unique<ButtonAttachment> (s, params::id::revHQ, reverbHQ);
    delaySync.setTooltip ("Sync the delay time to the host tempo (note values, dotted and triplets)");
    reverbHQ.setTooltip ("High quality: twice the reverb density (smoother tail, more CPU)");

    refresh();
    startTimerHz (15);
}

EffectsPanel::~EffectsPanel() { stopTimer(); }

void EffectsPanel::refresh()
{
    const bool dOn = state.getRawParameterValue (params::id::dlyOn)->load() >= 0.5f;
    const bool rOn = state.getRawParameterValue (params::id::revOn)->load() >= 0.5f;
    const bool sync = state.getRawParameterValue (params::id::dlySync)->load() >= 0.5f;
    if (sync != synced || delayTime.isVisible() == delayDivision.isVisible())
    {
        synced = sync;
        delayTime.setVisible (! sync);
        delayDivision.setVisible (sync);
    }
    const float off = 0.42f;
    for (auto* c : std::initializer_list<juce::Component*> { &delayMode, &delayMix, &delayTime, &delayDivision, &delayFeedback, &delayWidth, &delayLowCut, &delayHighCut, &delaySync })
        c->setAlpha (dOn ? 1.0f : off);
    for (auto* c : std::initializer_list<juce::Component*> { &reverbAlgo, &reverbMix, &reverbLength, &reverbSize, &reverbPredelay, &reverbTone, &reverbDamping, &reverbWidth, &reverbHQ })
        c->setAlpha (rOn ? 1.0f : off);

    const double ms = getDelayMs != nullptr ? getDelayMs() : 0.0;
    const double bpm = getBpm != nullptr ? getBpm() : 120.0;
    juce::String main, sub;
    main = ms < 100.0 ? juce::String (ms, 1) + " ms" : juce::String (juce::roundToInt (ms)) + " ms";
    sub = sync ? juce::String (bpm, std::abs (bpm - std::round (bpm)) < 0.005 ? 0 : 2) + " BPM" : juce::String ("FREE TIME");
    if (dOn != delayOn || rOn != reverbOn || main != readoutMain || sub != readoutSub)
    {
        delayOn = dOn;
        reverbOn = rOn;
        readoutMain = main;
        readoutSub = sub;
        repaint();
    }
}

void EffectsPanel::resized()
{
    auto r = getLocalBounds();
    const int gap = 12;
    delayCard = r.removeFromLeft ((r.getWidth() - gap) / 2);
    r.removeFromLeft (gap);
    reverbCard = r;
    layoutModule (delayCard, false);
    layoutModule (reverbCard, true);
}

void EffectsPanel::layoutModule (juce::Rectangle<int> card, bool reverb)
{
    auto inner = card.reduced (12, 0);
    auto header = inner.removeFromTop (52);
    (reverb ? reverbPower : delayPower).setBounds (header.getX() + 2, header.getCentreY() - 15, 30, 30);
    (reverb ? (juce::Component&) reverbAlgo : (juce::Component&) delayMode).setBounds (header.getRight() - 128, header.getCentreY() - 15, 128, 30);

    // Two rows of knobs sized to their dial (no dead space between a dial and its value), the spare height spread
    // above, between and below the rows.
    const int colW = inner.getWidth() / 4;
    const int knobH = juce::jmin ((inner.getHeight() - 24) / 2, colW + 34);
    const int spare = juce::jmax (0, inner.getHeight() - 2 * knobH);
    const int top = spare * 36 / 100, mid = spare * 24 / 100;
    auto row1 = juce::Rectangle<int> (inner.getX(), inner.getY() + top, inner.getWidth(), knobH);
    auto row2 = row1.translated (0, knobH + mid);
    auto col = [colW] (juce::Rectangle<int> row, int i) { return juce::Rectangle<int> (row.getX() + colW * i, row.getY(), colW, row.getHeight()).reduced (2, 0); };

    if (reverb)
    {
        reverbMix.setBounds (col (row1, 0));
        reverbLength.setBounds (col (row1, 1));
        reverbSize.setBounds (col (row1, 2));
        reverbPredelay.setBounds (col (row1, 3));
        reverbTone.setBounds (col (row2, 0));
        reverbDamping.setBounds (col (row2, 1));
        reverbWidth.setBounds (col (row2, 2));
        reverbHQ.setBounds (col (row2, 3).withSizeKeepingCentre (58, 30).translated (0, -16));
    }
    else
    {
        delayMix.setBounds (col (row1, 0));
        delayTime.setBounds (col (row1, 1));
        delayDivision.setBounds (col (row1, 1));
        delayFeedback.setBounds (col (row1, 2));
        delayWidth.setBounds (col (row1, 3));
        delayLowCut.setBounds (col (row2, 0));
        delayHighCut.setBounds (col (row2, 1));
        // Sync switch and the time the delay really runs at, side by side under Feedback / Width.
        auto area = col (row2, 2).getUnion (col (row2, 3));
        delaySync.setBounds (area.getX() + 6, area.getCentreY() - 31, 66, 30);
        readoutArea = juce::Rectangle<int> (delaySync.getRight() + 10, area.getCentreY() - 40, area.getRight() - delaySync.getRight() - 10, 48);
    }
}

void EffectsPanel::paint (juce::Graphics& g)
{
    auto drawCard = [&] (juce::Rectangle<int> card, const juce::String& title, const juce::String& order, bool on)
    {
        const auto r = card.toFloat();
        juce::ColourGradient fill (colours::surface.withAlpha (on ? 1.0f : 0.75f), r.getX(), r.getY(), colours::panel, r.getX(), r.getBottom(), false);
        g.setGradientFill (fill);
        g.fillRoundedRectangle (r, 12.0f);
        g.setColour (on ? colours::champagne.withAlpha (0.55f) : colours::border.withAlpha (0.8f));
        g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.0f);
        if (on)
        {
            // A thin lit edge on top of an active module.
            g.setColour (colours::champagne.withAlpha (0.8f));
            g.fillRoundedRectangle (r.getX() + 18.0f, r.getY(), r.getWidth() - 36.0f, 1.6f, 0.8f);
        }
        const float tx = r.getX() + 12.0f + 2.0f + 30.0f + 12.0f;
        g.setColour (on ? colours::text : colours::textDim);
        drawSpacedText (g, title, { tx, r.getY() + 9.0f, 140.0f, 22.0f }, uiFont (14.5f, true), 0.12f, juce::Justification::centredLeft);
        g.setColour (on ? colours::champagne : colours::textDim.withAlpha (0.7f));
        drawSpacedText (g, on ? order : juce::String ("OFF"), { tx, r.getY() + 29.0f, 140.0f, 14.0f }, uiFont (9.5f, true), 0.14f, juce::Justification::centredLeft);
        g.setColour (colours::border.withAlpha (0.55f));
        g.drawHorizontalLine (card.getY() + 52, r.getX() + 14.0f, r.getRight() - 14.0f);
    };
    drawCard (delayCard, "DELAY", "ON", delayOn);
    drawCard (reverbCard, "REVERB", "ON", reverbOn);

    // Delay time readout.
    const float a = delayOn ? 1.0f : 0.45f;
    g.setColour ((synced ? colours::glow : colours::text).withMultipliedAlpha (a));
    g.setFont (uiFont (17.0f, true));
    g.drawText (readoutMain, readoutArea.withHeight (26), juce::Justification::centredLeft, true);
    g.setColour (colours::textDim.withMultipliedAlpha (a));
    drawSpacedText (g, readoutSub, readoutArea.withTrimmedTop (26).toFloat(), uiFont (10.5f, true), 0.15f, juce::Justification::centredLeft);
}
}
