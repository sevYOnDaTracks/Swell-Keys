#include "ReversePage.h"
#include "../Theme/SwellKeysLook.h"
#include "../Rack/RackModules.h"
#include "../../PluginProcessor.h"
#include "../../Engine/Effects/TempoReverseEngine.h"

namespace swellkeys::ui
{
namespace
{
constexpr juce::uint32 kHighlightMs = 2500;
const juce::String kDot (juce::CharPointer_UTF8 ("\xc2\xb7"));

bool paramOn (juce::AudioProcessorValueTreeState& s, const char* id) { return s.getRawParameterValue (id)->load() >= 0.5f; }

std::vector<ChoiceGrid::Cell> allFxDivisions()
{
    std::vector<ChoiceGrid::Cell> cells;
    for (int i = 0; i < (int) reverse::kFxDivisions.size(); ++i) cells.push_back ({ reverse::kFxDivisions[(size_t) i].name, i });
    return cells;
}

juce::StringArray modeNames()
{
    juce::StringArray s;
    for (auto* n : reverse::kModeNames) s.add (n);
    return s;
}

void drawGlyph (juce::Graphics& g, ReverseSection::Glyph glyph, juce::Rectangle<float> r, juce::Colour c)
{
    juce::Path p;
    const auto ctr = r.getCentre();
    switch (glyph)
    {
        case ReverseSection::Glyph::sample:
        {
            // A waveform read backwards.
            for (int i = 0; i < 7; ++i)
            {
                const float x = r.getX() + 4.0f + (float) i * (r.getWidth() - 8.0f) / 6.0f;
                const float h = (r.getHeight() - 10.0f) * (0.25f + 0.75f * (float) i / 6.0f) * 0.5f;
                p.startNewSubPath (x, ctr.y - h);
                p.lineTo (x, ctr.y + h);
            }
            g.setColour (c.withAlpha (0.55f));
            g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            juce::Path a;
            a.addArrow ({ r.getRight() - 2.0f, r.getBottom() - 2.0f, r.getX() + 2.0f, r.getBottom() - 2.0f }, 1.4f, 6.0f, 5.0f);
            g.setColour (c);
            g.fillPath (a);
            return;
        }
        case ReverseSection::Glyph::tempo:
        {
            // Grid of beats with a return arrow.
            for (int i = 0; i < 4; ++i)
            {
                const float x = r.getX() + 3.0f + (float) i * (r.getWidth() - 6.0f) / 3.0f;
                p.startNewSubPath (x, r.getY() + (i == 0 ? 3.0f : 9.0f));
                p.lineTo (x, r.getBottom() - 9.0f);
            }
            g.setColour (c.withAlpha (0.55f));
            g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            juce::Path a;
            a.addArrow ({ r.getRight() - 2.0f, r.getBottom() - 3.0f, r.getX() + 2.0f, r.getBottom() - 3.0f }, 1.4f, 6.0f, 5.0f);
            g.setColour (c);
            g.fillPath (a);
            return;
        }
        case ReverseSection::Glyph::reverb:
        {
            // A rising swell that stops.
            p.startNewSubPath (r.getX() + 2.0f, r.getBottom() - 4.0f);
            p.cubicTo (r.getX() + r.getWidth() * 0.55f, r.getBottom() - 5.0f, r.getRight() - 6.0f, r.getY() + 10.0f, r.getRight() - 4.0f, r.getY() + 3.0f);
            p.lineTo (r.getRight() - 4.0f, r.getBottom() - 4.0f);
            g.setColour (c.withAlpha (0.25f));
            g.fillPath (p);
            g.setColour (c);
            g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            return;
        }
    }
}
}

//==============================================================================
ReverseSection::ReverseSection (const juce::String& t, const juce::String& s, Glyph gl, juce::Colour a)
    : title (t), subtitle (s), glyph (gl), accent (a)
{
}

ReverseSection::~ReverseSection() = default;

void ReverseSection::bindPower (juce::AudioProcessorValueTreeState& s, const char* paramId, const juce::String& tip)
{
    power = std::make_unique<PowerButton> (tip);
    addAndMakeVisible (*power);
    powerAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (s, paramId, *power);
}

bool ReverseSection::isPowerOn() const noexcept { return power == nullptr || power->getToggleState(); }

void ReverseSection::setActive (juce::Component& c, bool active)
{
    c.setEnabled (active);
    c.setAlpha (active ? 1.0f : 0.4f);
}

void ReverseSection::dimForPower()
{
    const bool on = isPowerOn();
    for (auto* c : getChildren())
        if (c != power.get())
        {
            const float a = (c->isEnabled() ? 1.0f : 0.4f) * (on ? 1.0f : 0.6f);
            if (std::abs (c->getAlpha() - a) > 1.0e-3f) c->setAlpha (a);
        }
    if (on != lastPowerOn) { lastPowerOn = on; repaint(); }
}

void ReverseSection::setHighlighted (bool h)
{
    highlightStart = h ? juce::jmax ((juce::uint32) 1, juce::Time::getMillisecondCounter()) : 0;
    repaint();
}

bool ReverseSection::consumeHighlightEnd() noexcept
{
    if (highlightStart == 0 || isHighlighted()) return false;
    highlightStart = 0;
    return true;
}

bool ReverseSection::isHighlighted() const noexcept
{
    return highlightStart != 0 && juce::Time::getMillisecondCounter() - highlightStart < kHighlightMs;
}

void ReverseSection::resized()
{
    if (power != nullptr) power->setBounds (getWidth() - kPad - 28, (kHeaderHeight - 28) / 2 + 2, 28, 28);
    layoutSection (getLocalBounds().withTrimmedTop (kHeaderHeight).reduced (kPad, 0).withTrimmedBottom (8));
}

void ReverseSection::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const bool on = isPowerOn();
    juce::ColourGradient fill (colours::surface.withAlpha (0.95f), r.getX(), r.getY(), colours::panel, r.getX(), r.getY() + 160.0f, false);
    g.setGradientFill (fill);
    g.fillRoundedRectangle (r, 12.0f);
    const float glow = isHighlighted() ? 1.0f - (float) (juce::Time::getMillisecondCounter() - highlightStart) / (float) kHighlightMs : 0.0f;
    if (glow > 0.0f)
    {
        g.setColour (accent.withAlpha (0.10f * glow));
        g.fillRoundedRectangle (r, 12.0f);
    }
    g.setColour (glow > 0.0f ? accent.withAlpha (0.4f + 0.6f * glow) : (on ? accent.withAlpha (0.35f) : colours::border.withAlpha (0.85f)));
    g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, glow > 0.0f ? 1.6f : 1.0f);
    juce::ColourGradient edge (accent.withAlpha (0.0f), r.getX() + 12.0f, 0.0f, accent.withAlpha (0.0f), r.getRight() - 12.0f, 0.0f, false);
    edge.addColour (0.5, accent.withAlpha (on ? 0.85f : 0.3f));
    g.setGradientFill (edge);
    g.fillRect (r.getX() + 12.0f, r.getY() + 0.5f, r.getWidth() - 24.0f, 1.3f);

    const auto glyphArea = juce::Rectangle<float> (26.0f, 26.0f).withPosition ((float) kPad, 11.0f);
    drawGlyph (g, glyph, glyphArea, on ? accent : colours::textDim);
    const float tx = glyphArea.getRight() + 10.0f;
    const float tw = r.getWidth() - tx - (power != nullptr ? 48.0f : (float) kPad);
    g.setColour (on ? colours::text : colours::textDim);
    drawSpacedText (g, title, { tx, 7.0f, tw, 18.0f }, uiFont (13.5f, true), capsTracking (title, 0.2f), juce::Justification::centredLeft);
    g.setColour (on ? accent : colours::textDim);
    drawSpacedText (g, subtitle, { tx, 25.0f, tw, 16.0f }, uiFont (12.0f), 0.0f, juce::Justification::centredLeft);
    g.setColour (colours::border.withAlpha (0.55f));
    g.fillRect (r.getX() + 12.0f, (float) kHeaderHeight - 0.5f, r.getWidth() - 24.0f, 1.0f);
    paintSection (g);
}

//==============================================================================
SampleReverseSection::SampleReverseSection (SwellKeysProcessor& p)
    : ReverseSection ("SAMPLE REVERSE", juce::String ("In the voices ") + kDot + " no latency", Glyph::sample, colours::sampleAccent),
      mode (*p.apvts.getParameter (params::id::rvsMode), modeNames()),
      start (p.apvts, params::id::rvsStart, "Start"),
      end (p.apvts, params::id::rvsEnd, "End"),
      length (p.apvts, params::id::rvsLength, "Length"),
      division (p.apvts, params::id::rvsDivision, "Length"),
      mix (p.apvts, params::id::rvsMix, "Mix"),
      fadeIn (p.apvts, params::id::rvsFadeIn, "Fade In"),
      fadeOut (p.apvts, params::id::rvsFadeOut, "Fade Out"),
      crossfade (p.apvts, params::id::rvsXfade, "Crossfade"),
      sync (p.apvts, params::id::rvsSync, "Sync", ToggleSwitch::LabelPlacement::right),
      loop (p.apvts, params::id::rvsLoop, "Loop", ToggleSwitch::LabelPlacement::right),
      proc (p)
{
    for (auto* c : std::initializer_list<juce::Component*> { &mode, &start, &end, &length, &mix, &fadeIn, &fadeOut, &crossfade, &sync, &loop })
        addAndMakeVisible (c);
    addChildComponent (division);
    mode.setTooltip ("Forward: as recorded. Reverse: the note swells backwards into its attack. Ping-Pong: backwards into the attack, then forwards");
    start.slider.setTooltip ("Start: the attack point the reverse ends on (in the useful part of the sample) - double-click to reset");
    end.slider.setTooltip ("End: the furthest point the reverse may start from - double-click to reset");
    length.slider.setTooltip ("How long the reverse lasts, measured back from Start (Full: up to End) - double-click to reset");
    mix.slider.setTooltip ("Reverse share: 100 % plays only the reversed note, lower values blend the normal note in - double-click to reset");
    sync.button.setTooltip ("Length as a note value at the host tempo: the swell lands on the beat when the note is played one length before it");
    loop.button.setTooltip ("Repeat the reversed segment while the note is held (Ping-Pong: bounce back and forth)");
    refresh();
}

void SampleReverseSection::layoutSection (juce::Rectangle<int> r)
{
    r.removeFromTop (8);
    mode.setBounds (r.removeFromTop (30));
    r.removeFromTop (8);
    const int colW = r.getWidth() / 4;
    auto row1 = r.removeFromTop (86);
    r.removeFromTop (4);
    auto row2 = r.removeFromTop (86);
    infoArea = r;
    auto col = [colW] (juce::Rectangle<int> row, int i) { return juce::Rectangle<int> (row.getX() + colW * i, row.getY(), colW, row.getHeight()).reduced (2, 0); };
    start.setBounds (col (row1, 0));
    end.setBounds (col (row1, 1));
    length.setBounds (col (row1, 2));
    division.setBounds (col (row1, 2));
    mix.setBounds (col (row1, 3));
    fadeIn.setBounds (col (row2, 0));
    fadeOut.setBounds (col (row2, 1));
    crossfade.setBounds (col (row2, 2));
    auto toggles = col (row2, 3).reduced (6, 0).withSizeKeepingCentre (col (row2, 3).getWidth() - 12, 56);
    sync.setBounds (toggles.removeFromTop (24));
    toggles.removeFromTop (8);
    loop.setBounds (toggles.removeFromTop (24));
}

void SampleReverseSection::paintSection (juce::Graphics& g)
{
    g.setColour (infoWarn ? colours::danger : colours::textDim);
    g.setFont (uiFont (12.0f));
    g.drawText (info, infoArea, juce::Justification::centredLeft, true);
}

void SampleReverseSection::refresh()
{
    const auto params = proc.currentSampleReverseParams();
    const bool rev = params.mode != reverse::Mode::forward;
    const bool synced = params.sync;
    if (division.isVisible() != synced || length.isVisible() == synced)
    {
        division.setVisible (synced);
        length.setVisible (! synced);
    }
    for (auto* c : std::initializer_list<juce::Component*> { &start, &end, &length, &division, &mix, &fadeIn, &sync, &loop })
        setActive (*c, rev);
    setActive (fadeOut, rev && ! params.loop);   // with Loop the passes never end: Reverse crossfades, Ping-Pong turns
    setActive (crossfade, params.mode == reverse::Mode::reverse && params.loop);

    juce::String t;
    bool warn = false;
    if (! rev)
        t = "Forward: the samples play as recorded. Choose Reverse or Ping-Pong to read them backwards.";
    else if (params.endPct < params.startPct + 5.0f)
    {
        t = "End is closer than 5 % to Start: the reverse uses Start + 5 %.";
        warn = true;
    }
    else if (proc.isReverseResidencyPending())
        t = juce::String ("Preparing reverse: loading more of each streamed sample into RAM") + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\xa6"));
    else
        t = params.mode == reverse::Mode::reverse ? "Each note swells backwards into its attack point (Start)."
                                                 : "Each note swells backwards into Start, then plays forwards.";
    if (t != info || warn != infoWarn)
    {
        info = t;
        infoWarn = warn;
        repaint (infoArea);
    }
}

//==============================================================================
TempoReverseSection::TempoReverseSection (SwellKeysProcessor& p)
    : ReverseSection ("TEMPO REVERSE", juce::String ("After the voices ") + kDot + " one segment late", Glyph::tempo, colours::tempoAccent),
      grid (*p.apvts.getParameter (params::id::rfxDivision), allFxDivisions(), 3),
      sync (p.apvts, params::id::rfxSync, "Sync", ToggleSwitch::LabelPlacement::right),
      continuous (p.apvts, params::id::rfxContinuous, "Continuous", ToggleSwitch::LabelPlacement::right),
      fadeIn (p.apvts, params::id::rfxFadeIn, "Fade In", ToggleSwitch::LabelPlacement::right),
      fadeOut (p.apvts, params::id::rfxFadeOut, "Fade Out", ToggleSwitch::LabelPlacement::right),
      align (p.apvts, params::id::rfxAlign, "Grid Align", ToggleSwitch::LabelPlacement::right),
      mix (p.apvts, params::id::rfxMix, "Mix"),
      crossfade (p.apvts, params::id::rfxXfade, "Crossfade"),
      freeLength (p.apvts, params::id::rfxFreeMs, "Free Length"),
      proc (p)
{
    bindPower (p.apvts, params::id::rfxOn, "Switch the Reverse effect on or off");
    for (auto* c : std::initializer_list<juce::Component*> { &grid, &sync, &continuous, &fadeIn, &fadeOut, &align, &mix, &crossfade, &freeLength })
        addAndMakeVisible (c);
    grid.setAccent (colours::tempoAccent);
    setTooltip (TempoReverseModule::kTooltip);
    sync.button.setTooltip ("Lock the segments to the host's bars and beats while the transport plays");
    continuous.button.setTooltip ("On: every segment is reversed. Off: only the segments where you play a note");
    fadeIn.button.setTooltip ("Softens the start of each reversed segment");
    fadeOut.button.setTooltip ("Softens the end of each reversed segment");
    align.button.setTooltip ("Grid Align: reports one segment of latency (4 s at most) so the host shifts the plug-in and each reversed segment lands "
                             "on its own segment when playing back recorded MIDI. Live playing is one segment late. Change Align or the tempo while stopped.");
    refresh();
}

void TempoReverseSection::layoutSection (juce::Rectangle<int> r)
{
    r.removeFromTop (6);
    auto block = r.removeFromTop (110);
    grid.setBounds (block.removeFromLeft (186));
    block.removeFromLeft (16);
    for (auto* t : { &sync, &continuous, &fadeIn, &fadeOut, &align })   // 22 px rows (hit targets), the switch drawn 18 px high
        t->setBounds (block.removeFromTop (22));
    r.removeFromTop (6);
    auto knobs = r.removeFromTop (82);
    const int colW = knobs.getWidth() / 3;
    mix.setBounds (knobs.removeFromLeft (colW).reduced (2, 0));
    crossfade.setBounds (knobs.removeFromLeft (colW).reduced (2, 0));
    freeLength.setBounds (knobs.reduced (2, 0));
    r.removeFromTop (4);
    auto line = r.removeFromTop (16);
    readoutArea = line.removeFromLeft (128);
    phaseArea = line.withSizeKeepingCentre (line.getWidth(), 4);
    r.removeFromTop (2);
    latencyArea = r.removeFromTop (16);
}

void TempoReverseSection::paintSection (juce::Graphics& g)
{
    const float a = isPowerOn() ? 1.0f : 0.5f;
    g.setColour (colours::text.withAlpha (a));
    drawSpacedText (g, readout, readoutArea.toFloat(), uiFont (12.0f, true), 0.0f, juce::Justification::centredLeft);
    const auto bar = phaseArea.toFloat();
    g.setColour (colours::border);
    g.fillRoundedRectangle (bar, 2.0f);
    if (running)
    {
        g.setColour (colours::tempoAccent);
        g.fillRoundedRectangle (bar.withWidth (juce::jmax (2.0f, bar.getWidth() * juce::jlimit (0.0f, 1.0f, phase))), 2.0f);
    }
    g.setColour (latencyWarn ? colours::danger : colours::textDim);
    g.setFont (uiFont (12.0f));
    g.drawText (latency, latencyArea, juce::Justification::centredLeft, true);
}

void TempoReverseSection::refresh()
{
    const auto s = proc.currentFxSettings (proc.getHostBpm()).tempoReverse;
    setActive (freeLength, s.division == reverse::kFxDivisionFree);
    const double seg = tempoReverseSegmentSeconds (proc);
    const int reported = proc.getGridAlignLatencySamples();   // the Grid Align part (the limiter's 1.5 ms is always there)
    const double sr = proc.getCurrentSampleRate() > 0.0 ? proc.getCurrentSampleRate() : 48000.0;
    juce::String lat;
    bool warn = false;
    if (s.on && s.align && seg > fx::TempoReverseEngine::kMaxAlignSeconds)
    {
        lat = "Grid Align needs a segment of 4 s or less";
        warn = true;
    }
    else if (reported > 0)
        lat = "Latency " + juce::String (juce::roundToInt ((double) reported / sr * 1000.0)) + " ms reported (Grid Align)";
    else
        lat = "No latency added: reversed audio is one segment late";
    const auto r = tempoReverseReadout (proc);
    const bool run = proc.isTempoReverseRunning();
    const float ph = run ? proc.getTempoReversePhase() : 0.0f;
    if (lat != latency || warn != latencyWarn || r != readout)
    {
        latency = lat;
        latencyWarn = warn;
        readout = r;
        repaint();
    }
    if (run != running || std::abs (ph - phase) > 0.002f)
    {
        running = run;
        phase = ph;
        repaint (phaseArea.expanded (2));
    }
    dimForPower();
}

//==============================================================================
ReverseReverbSection::ReverseReverbSection (SwellKeysProcessor& p)
    : ReverseSection ("REVERSE REVERB", juce::String ("Post-swell ") + kDot + " no latency", Glyph::reverb, colours::reverbAccent),
      mix (p.apvts, params::id::rrvMix, "Mix"),
      length (p.apvts, params::id::rrvLength, "Length"),
      division (p.apvts, params::id::rrvDivision, "Length"),
      predelay (p.apvts, params::id::rrvPredelay, "Pre-delay"),
      tone (p.apvts, params::id::rrvTone, "Tone"),
      fade (p.apvts, params::id::rrvFade, "Fade"),
      sync (p.apvts, params::id::rrvSync, "Sync", ToggleSwitch::LabelPlacement::right),
      proc (p)
{
    bindPower (p.apvts, params::id::rrvOn, "Switch the reverse reverb on or off");
    for (auto* c : std::initializer_list<juce::Component*> { &mix, &length, &predelay, &tone, &fade, &sync })
        addAndMakeVisible (c);
    addChildComponent (division);
    setTooltip (ReverseReverbModule::kTooltip);
    fade.slider.setTooltip ("How the swell stops: 0 % cuts it, 100 % fades it over its last 30 % - double-click to reset");
    tone.slider.setTooltip ("Brightness the swell opens up to (it starts dark and brightens) - double-click to reset");
    sync.button.setTooltip ("Length as a note value at the host tempo");
    refresh();
}

void ReverseReverbSection::layoutSection (juce::Rectangle<int> r)
{
    r.removeFromTop (8);
    envelopeArea = r.removeFromTop (56);
    r.removeFromTop (6);
    const int colW = r.getWidth() / 3;
    auto row1 = r.removeFromTop (86);
    r.removeFromTop (4);
    auto row2 = r.removeFromTop (86);
    auto col = [colW] (juce::Rectangle<int> row, int i) { return juce::Rectangle<int> (row.getX() + colW * i, row.getY(), colW, row.getHeight()).reduced (2, 0); };
    mix.setBounds (col (row1, 0));
    length.setBounds (col (row1, 1));
    division.setBounds (col (row1, 1));
    predelay.setBounds (col (row1, 2));
    tone.setBounds (col (row2, 0));
    fade.setBounds (col (row2, 1));
    sync.setBounds (col (row2, 2).withSizeKeepingCentre (juce::jmin (col (row2, 2).getWidth(), sync.preferredWidth() + 4), 24).translated (0, -12));
}

void ReverseReverbSection::paintSection (juce::Graphics& g)
{
    const auto v = envelopeArea.toFloat();
    visuals::drawWell (g, v);
    visuals::drawSwell (g, v, shown, isPowerOn() ? 1.0f : 0.5f, colours::reverbAccent, true);
    if (status.isNotEmpty())
    {
        g.setColour (colours::textDim);
        g.setFont (uiFont (12.0f));
        g.drawText (status, v.reduced (10.0f, 4.0f), juce::Justification::topRight, true);
    }
}

void ReverseReverbSection::refresh()
{
    const bool synced = paramOn (proc.apvts, params::id::rrvSync);
    if (division.isVisible() != synced || length.isVisible() == synced)
    {
        division.setVisible (synced);
        length.setVisible (! synced);
    }
    const auto s = proc.currentFxSettings (proc.getHostBpm()).reverseReverb;
    const juce::String st = paramOn (proc.apvts, params::id::rrvOn) && ! proc.isReverseReverbReady()
                              ? juce::String ("Building the swell") + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\xa6"))
                              : juce::String();
    if (! hasShown || std::abs (s.lengthSeconds - shown.lengthSeconds) > 1.0e-4f || std::abs (s.predelayMs - shown.predelayMs) > 1.0e-3f
        || std::abs (s.tone - shown.tone) > 1.0e-4f || std::abs (s.fade - shown.fade) > 1.0e-4f || st != status)
    {
        shown = s;
        hasShown = true;
        status = st;
        repaint (envelopeArea);
    }
    dimForPower();
}

//==============================================================================
ReversePage::ReversePage (SwellKeysProcessor& p) : waveform (p), sample (p), tempo (p), reverb (p)
{
    for (auto* c : std::initializer_list<juce::Component*> { &waveform, &sample, &tempo, &reverb }) addAndMakeVisible (c);
}

ReversePage::~ReversePage() { stopTimer(); }

void ReversePage::resized()
{
    auto r = getLocalBounds();
    waveform.setBounds (r.removeFromTop (kWaveHeight));
    r.removeFromTop (kGap);
    sample.setBounds (r.removeFromLeft (kSampleWidth));
    r.removeFromLeft (kSectionGap);
    tempo.setBounds (r.removeFromLeft (kTempoWidth));
    r.removeFromLeft (kSectionGap);
    reverb.setBounds (r);
}

void ReversePage::visibilityChanged()
{
    if (isVisible()) { refresh(); startTimerHz (30); }
    else
    {
        stopTimer();
        waveform.releaseInstrument();   // a hidden page keeps no instrument alive (refresh() reads it again when shown)
    }
}

void ReversePage::refresh()
{
    waveform.refresh();
    for (auto* s : getSections())
    {
        s->refresh();
        if (s->isHighlighted() || s->consumeHighlightEnd()) s->repaint();
    }
}

void ReversePage::highlight (Section s)
{
    sample.setHighlighted (s == Section::sample);
    tempo.setHighlighted (s == Section::tempo);
    reverb.setHighlighted (s == Section::reverb);
}

ReversePage::Section ReversePage::getHighlighted() const noexcept
{
    if (sample.isHighlighted()) return Section::sample;
    if (tempo.isHighlighted()) return Section::tempo;
    if (reverb.isHighlighted()) return Section::reverb;
    return Section::none;
}
}
