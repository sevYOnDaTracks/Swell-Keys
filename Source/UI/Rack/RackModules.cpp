#include "RackModules.h"
#include "../Theme/SwellKeysLook.h"
#include "../../PluginProcessor.h"
#include "../../Engine/Effects/TempoReverseEngine.h"

namespace swellkeys::ui
{
namespace
{
const juce::String kDot (juce::CharPointer_UTF8 ("\xc2\xb7"));

bool paramOn (juce::AudioProcessorValueTreeState& s, const char* id) { return s.getRawParameterValue (id)->load() >= 0.5f; }

juce::StringArray idsWithPrefix (const char* const* ids, size_t n, const char* prefix)
{
    juce::StringArray out;
    for (size_t i = 0; i < n; ++i)
        if (juce::String (ids[i]).startsWith (prefix)) out.add (ids[i]);
    return out;
}

juce::String timeText (double seconds)
{
    if (seconds < 1.0) return juce::String (juce::roundToInt (seconds * 1000.0)) + " ms";
    return juce::String (seconds, seconds < 10.0 ? 2 : 1) + " s";
}

// Mix slider on the left of the body, knobs row at the bottom of the right part, the picture above the knobs.
struct StandardLayout
{
    juce::Rectangle<int> mix, visual, knobL, knobR;
};

StandardLayout standardLayout (juce::Rectangle<int> body)
{
    StandardLayout l;
    l.mix = body.removeFromLeft (30);
    body.removeFromLeft (8);
    auto knobs = body.removeFromBottom (82);
    body.removeFromBottom (8);
    l.visual = body;
    l.knobL = knobs.removeFromLeft (knobs.getWidth() / 2);
    l.knobR = knobs;
    return l;
}

void stylePill (juce::TextButton& b, const juce::String& tip)
{
    b.setClickingTogglesState (true);
    b.setTooltip (tip);
}
}

//==============================================================================
namespace visuals
{
void drawWell (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setColour (juce::Colours::black.withAlpha (0.32f));
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (colours::border.withAlpha (0.6f));
    g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);
}

void drawEchoes (juce::Graphics& g, juce::Rectangle<float> r, double timeMs, float feedbackPct, float alpha)
{
    auto area = r.reduced (10.0f, 12.0f);
    const float base = area.getBottom();
    g.setColour (colours::border.withAlpha (0.8f * alpha));
    g.fillRect (area.getX(), base, area.getWidth(), 1.0f);
    const float fb = juce::jlimit (0.0f, 0.98f, feedbackPct * 0.01f);
    // Repeats down to -40 dB (the first echo at full level, as the delay line outputs it).
    const int repeats = fb < 0.01f ? 1 : juce::jlimit (1, 40, 1 + (int) std::floor (std::log (0.01) / std::log ((double) fb)));
    const float spacing = juce::jlimit (5.0f, area.getWidth() * 0.5f, area.getWidth() * (float) (timeMs / 1500.0));
    // Dry hit, then the echoes, as an impulse response.
    auto stem = [&] (float x, float amp, juce::Colour c)
    {
        const float top = base - amp * area.getHeight();
        g.setColour (c.withAlpha (0.55f * alpha * juce::jmax (0.35f, amp)));
        g.fillRect (x - 0.75f, top, 1.5f, base - top);
        const float d = 3.0f + 3.0f * amp;
        g.setColour (c.withAlpha (alpha * juce::jmax (0.3f, amp)));
        g.fillEllipse (x - d * 0.5f, top - d * 0.5f, d, d);
    };
    stem (area.getX() + 2.0f, 1.0f, colours::text);
    float amp = 0.82f;
    for (int i = 1; i <= repeats; ++i)
    {
        const float x = area.getX() + 2.0f + spacing * (float) i;
        if (x > area.getRight()) break;
        stem (x, amp, colours::champagne);
        amp *= fb;
    }
}

void drawRings (juce::Graphics& g, juce::Rectangle<float> r, float lengthSeconds, float sizePct, float alpha)
{
    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (r.toNearestInt());
    const auto c = r.getCentre();
    const float maxR = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f - 5.0f;
    const int rings = juce::jlimit (2, 9, juce::roundToInt (2.0f + lengthSeconds * 1.6f));
    // Size: small rooms keep their reflections close to the source, large ones spread them out.
    const float gamma = juce::jmap (juce::jlimit (0.0f, 100.0f, sizePct) / 100.0f, 1.9f, 0.65f);
    juce::ColourGradient halo (colours::champagne.withAlpha (0.18f * alpha), c.x, c.y, colours::champagne.withAlpha (0.0f), c.x + maxR, c.y, true);
    g.setGradientFill (halo);
    g.fillEllipse (juce::Rectangle<float> (maxR * 2.0f, maxR * 2.0f).withCentre (c));
    for (int k = 1; k <= rings; ++k)
    {
        const float t = (float) k / (float) rings;
        const float rad = juce::jmax (3.0f, maxR * std::pow (t, gamma));
        g.setColour (colours::champagne.withAlpha (alpha * (0.85f - 0.6f * t)));
        g.drawEllipse (juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (c), k == 1 ? 1.4f : 1.0f);
    }
    g.setColour (colours::glow.withAlpha (alpha));
    g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre (c));
}

void drawSwell (juce::Graphics& g, juce::Rectangle<float> r, const fx::ReverseReverbSettings& s, float alpha, juce::Colour colour, bool withAxis)
{
    auto area = r.reduced (8.0f, 8.0f);
    const float base = area.getBottom();
    const float total = s.predelayMs * 0.001f + s.lengthSeconds;
    const float span = juce::jmax (0.05f, total * 1.08f);
    // The note (t = 0): a small tick at the left of the axis.
    g.setColour (colours::border.withAlpha (0.8f * alpha));
    g.fillRect (area.getX(), base, area.getWidth(), 1.0f);
    g.setColour (colours::text.withAlpha (0.8f * alpha));
    g.fillRect (area.getX(), base - 6.0f, 1.5f, 7.0f);
    juce::Path line, fill;
    const int n = juce::jmax (8, (int) area.getWidth());
    for (int i = 0; i <= n; ++i)
    {
        const float t = span * (float) i / (float) n;
        const float e = juce::jlimit (0.0f, 1.0f, fx::ReverseReverbEngine::envelopeAt (s, t));
        const float x = area.getX() + area.getWidth() * (float) i / (float) n;
        const float y = base - e * area.getHeight();
        if (i == 0) { line.startNewSubPath (x, y); fill.startNewSubPath (x, base); fill.lineTo (x, y); }
        else { line.lineTo (x, y); fill.lineTo (x, y); }
    }
    fill.lineTo (area.getRight(), base);
    fill.closeSubPath();
    juce::ColourGradient grad (colour.withAlpha (0.32f * alpha), 0.0f, area.getY(), colour.withAlpha (0.02f * alpha), 0.0f, base, false);
    g.setGradientFill (grad);
    g.fillPath (fill);
    g.setColour (colour.withAlpha (alpha));
    g.strokePath (line, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    if (withAxis)
    {
        g.setColour (colours::textDim.withAlpha (alpha));
        g.setFont (uiFont (12.0f));
        g.drawText ("note", juce::Rectangle<float> (area.getX() + 4.0f, base - 16.0f, 40.0f, 14.0f), juce::Justification::centredLeft);
        g.drawText (timeText (total), juce::Rectangle<float> (area.getRight() - 70.0f, base - 16.0f, 70.0f, 14.0f), juce::Justification::centredRight);
    }
}
}

//==============================================================================
double tempoReverseSegmentSeconds (const SwellKeysProcessor& p)
{
    const double bpm = p.getHostBpm();
    const int num = p.getTimeSigNumerator(), den = p.getTimeSigDenominator();
    const auto s = p.currentFxSettings (bpm).tempoReverse;
    const double fromEngine = fx::TempoReverseEngine::segmentSeconds (s, bpm, num, den);
    if (fromEngine > 0.0) return fromEngine;
    // The engine's formula (Documentation/PHASE5_DESIGN.md §2.1), for builds where it is not implemented yet.
    const int div = juce::jlimit (0, (int) reverse::kFxDivisions.size() - 1, s.division);
    const double raw = div == reverse::kFxDivisionFree ? (double) s.freeMs * 0.001 : reverse::secondsFor (reverse::kFxDivisions[(size_t) div], bpm, num, den);
    return juce::jlimit (0.01, fx::TempoReverseEngine::kMaxSegmentSeconds, raw);
}

juce::String tempoReverseReadout (const SwellKeysProcessor& p)
{
    const auto s = p.currentFxSettings (p.getHostBpm()).tempoReverse;
    const int div = juce::jlimit (0, (int) reverse::kFxDivisions.size() - 1, s.division);
    const double secs = tempoReverseSegmentSeconds (p);
    auto t = juce::String (reverse::kFxDivisions[(size_t) div].name) + " " + kDot + " " + timeText (secs);
    if (secs >= fx::TempoReverseEngine::kMaxSegmentSeconds - 1.0e-6) t << " (max)";
    return t;
}

//==============================================================================
TempoReverseModule::TempoReverseModule (SwellKeysProcessor& p)
    : FxModule ("tempoReverse", "REVERSE"), proc (p),
      mix (p.apvts, params::id::rfxMix, "Mix"),
      grid (*p.apvts.getParameter (params::id::rfxDivision),
            { { "1/16", 1 }, { "1/8", 2 }, { "1/4", 3 }, { "1/2", 4 }, { "1 Bar", 5 }, { "Free", reverse::kFxDivisionFree } }, 3),
      continuous (p.apvts, params::id::rfxContinuous, "Continuous"),
      fadeIn (p.apvts, params::id::rfxFadeIn, "Fade In")
{
    jassert (juce::String (reverse::kFxDivisions[5].name) == "1 Bar");
    bindPower (p.apvts, params::id::rfxOn, "Switch the Reverse effect on or off");
    setParameters (p.apvts, idsWithPrefix (params::reverseIds, std::size (params::reverseIds), "rfx"));
    for (auto* c : std::initializer_list<juce::Component*> { &mix, &grid, &continuous, &fadeIn }) addBodyControl (*c);
    setTooltip (kTooltip);
    continuous.button.setTooltip ("On: every segment is reversed. Off: only the segments where you play a note");
    fadeIn.button.setTooltip ("Softens the start of each reversed segment");
    setTailSource ([&p] { return p.isTempoReverseRunning(); });
    refresh();
}

void TempoReverseModule::layoutBody (juce::Rectangle<int> body)
{
    auto switches = body.removeFromBottom (42);
    body.removeFromBottom (8);
    mix.setBounds (body.removeFromLeft (30));
    body.removeFromLeft (10);
    const int groupH = 72 + 12 + 16 + 6 + 4;
    auto col = body.withSizeKeepingCentre (body.getWidth(), juce::jmin (body.getHeight(), groupH));
    grid.setBounds (col.removeFromTop (72));
    col.removeFromTop (12);
    readoutArea = col.removeFromTop (16);
    col.removeFromTop (6);
    phaseArea = col.removeFromTop (4);
    const int sw = switches.getWidth() / 2;
    continuous.setBounds (switches.removeFromLeft (sw).reduced (2, 0));
    fadeIn.setBounds (switches.reduced (2, 0));
}

void TempoReverseModule::paintBody (juce::Graphics& g, juce::Rectangle<int>)
{
    const float a = getBodyAlpha();
    g.setColour (colours::text.withAlpha (0.9f * a));
    drawSpacedText (g, readout, readoutArea.toFloat(), uiFont (12.0f, true), 0.02f, juce::Justification::centredLeft);
    // Live position in the current segment (only while the effect runs).
    const auto bar = phaseArea.toFloat();
    g.setColour (colours::border.withAlpha (0.9f * a));
    g.fillRoundedRectangle (bar, 2.0f);
    if (running)
    {
        g.setColour (colours::glow.withAlpha (a));
        g.fillRoundedRectangle (bar.withWidth (juce::jmax (2.0f, bar.getWidth() * juce::jlimit (0.0f, 1.0f, phase))), 2.0f);
    }
}

void TempoReverseModule::refreshBody()
{
    const auto r = tempoReverseReadout (proc);
    const bool run = proc.isTempoReverseRunning();
    const float ph = run ? proc.getTempoReversePhase() : 0.0f;
    setHeaderBadge (paramOn (proc.apvts, params::id::rfxAlign) ? "ALIGN" : "");
    if (r != readout) { readout = r; repaint (readoutArea); }
    if (run != running || std::abs (ph - phase) > 0.002f)
    {
        running = run;
        phase = ph;
        repaint (phaseArea.expanded (2));
    }
}

//==============================================================================
DelayModule::DelayModule (SwellKeysProcessor& p)
    : FxModule ("delay", "DELAY"), proc (p),
      mix (p.apvts, params::id::dlyMix, "Mix"),
      time (p.apvts, params::id::dlyTimeMs, "Time", Knob::Style::rack),
      division (p.apvts, params::id::dlyDivision, "Time", Knob::Style::rack),
      feedback (p.apvts, params::id::dlyFeedback, "Feedback", Knob::Style::rack)
{
    bindPower (p.apvts, params::id::dlyOn, "Switch the delay on or off");
    setParameters (p.apvts, idsWithPrefix (params::effectIds, std::size (params::effectIds), "dly"));
    for (auto* c : std::initializer_list<juce::Component*> { &mix, &time, &division, &feedback }) addBodyControl (*c);
    stylePill (sync, "Sync the delay time to the host tempo (note values, dotted and triplets)");
    syncAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, params::id::dlySync, sync);
    addHeaderControl (sync, 48);
    setTailSource ([&p] { return p.isDelayRunning(); });
    refresh();
}

void DelayModule::layoutBody (juce::Rectangle<int> body)
{
    const auto l = standardLayout (body);
    mix.setBounds (l.mix);
    visualArea = l.visual;
    time.setBounds (l.knobL);
    division.setBounds (l.knobL);
    feedback.setBounds (l.knobR);
}

void DelayModule::paintBody (juce::Graphics& g, juce::Rectangle<int>)
{
    const float a = getBodyAlpha();
    const auto v = visualArea.toFloat();
    visuals::drawWell (g, v);
    visuals::drawEchoes (g, v.withTrimmedTop (16.0f), shownMs, shownFeedback, a);
    const bool synced = paramOn (proc.apvts, params::id::dlySync);
    g.setColour ((synced ? colours::glow : colours::text).withAlpha (a));
    drawSpacedText (g, readout, v.reduced (8.0f, 4.0f).withHeight (16.0f), uiFont (12.0f, true), 0.02f, juce::Justification::centredRight);
}

void DelayModule::refreshBody()
{
    const bool synced = paramOn (proc.apvts, params::id::dlySync);
    if (division.isVisible() != synced || time.isVisible() == synced)
    {
        division.setVisible (synced);
        time.setVisible (! synced);
    }
    const double ms = proc.getDelayTimeMs();
    const float fb = proc.apvts.getRawParameterValue (params::id::dlyFeedback)->load();
    if (std::abs (ms - shownMs) > 0.05 || std::abs (fb - shownFeedback) > 0.05f)
    {
        shownMs = ms;
        shownFeedback = fb;
        readout = ms < 100.0 ? juce::String (ms, 1) + " ms" : juce::String (juce::roundToInt (ms)) + " ms";
        repaint (visualArea);
    }
}

//==============================================================================
ReverseReverbModule::ReverseReverbModule (SwellKeysProcessor& p)
    : FxModule ("reverseReverb", "REVERSE REVERB"), proc (p),
      mix (p.apvts, params::id::rrvMix, "Mix"),
      length (p.apvts, params::id::rrvLength, "Length", Knob::Style::rack),
      division (p.apvts, params::id::rrvDivision, "Length", Knob::Style::rack),
      tone (p.apvts, params::id::rrvTone, "Tone", Knob::Style::rack)
{
    bindPower (p.apvts, params::id::rrvOn, "Switch the reverse reverb on or off");
    setParameters (p.apvts, idsWithPrefix (params::reverseIds, std::size (params::reverseIds), "rrv"));
    for (auto* c : std::initializer_list<juce::Component*> { &mix, &length, &division, &tone }) addBodyControl (*c);
    setTooltip (kTooltip);
    setTailSource ([&p] { return p.isReverseReverbRunning(); });
    refresh();
}

void ReverseReverbModule::layoutBody (juce::Rectangle<int> body)
{
    const auto l = standardLayout (body);
    mix.setBounds (l.mix);
    visualArea = l.visual;
    length.setBounds (l.knobL);
    division.setBounds (l.knobL);
    tone.setBounds (l.knobR);
}

void ReverseReverbModule::paintBody (juce::Graphics& g, juce::Rectangle<int>)
{
    const auto v = visualArea.toFloat();
    visuals::drawWell (g, v);
    visuals::drawSwell (g, v.reduced (2.0f, 6.0f), shown, getBodyAlpha(), colours::champagne, false);
}

void ReverseReverbModule::refreshBody()
{
    const bool synced = paramOn (proc.apvts, params::id::rrvSync);
    if (division.isVisible() != synced || length.isVisible() == synced)
    {
        division.setVisible (synced);
        length.setVisible (! synced);
    }
    const auto s = proc.currentFxSettings (proc.getHostBpm()).reverseReverb;
    if (! hasShown || std::abs (s.lengthSeconds - shown.lengthSeconds) > 1.0e-4f || std::abs (s.predelayMs - shown.predelayMs) > 1.0e-3f
        || std::abs (s.tone - shown.tone) > 1.0e-4f || std::abs (s.fade - shown.fade) > 1.0e-4f)
    {
        shown = s;
        hasShown = true;
        repaint (visualArea);
    }
}

//==============================================================================
ReverbModule::ReverbModule (SwellKeysProcessor& p)
    : FxModule ("reverb", "REVERB"), proc (p),
      mix (p.apvts, params::id::revMix, "Mix"),
      length (p.apvts, params::id::revLength, "Length", Knob::Style::rack),
      tone (p.apvts, params::id::revTone, "Tone", Knob::Style::rack)
{
    bindPower (p.apvts, params::id::revOn, "Switch the reverb on or off");
    setParameters (p.apvts, idsWithPrefix (params::effectIds, std::size (params::effectIds), "rev"));
    for (auto* c : std::initializer_list<juce::Component*> { &mix, &length, &tone }) addBodyControl (*c);
    stylePill (hq, "High quality: twice the reverb density (smoother tail, more CPU)");
    hqAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.apvts, params::id::revHQ, hq);
    addHeaderControl (hq, 38);
    setTailSource ([&p] { return p.isReverbRunning(); });
    refresh();
}

void ReverbModule::layoutBody (juce::Rectangle<int> body)
{
    const auto l = standardLayout (body);
    mix.setBounds (l.mix);
    visualArea = l.visual;
    length.setBounds (l.knobL);
    tone.setBounds (l.knobR);
}

void ReverbModule::paintBody (juce::Graphics& g, juce::Rectangle<int>)
{
    const auto v = visualArea.toFloat();
    visuals::drawWell (g, v);
    visuals::drawRings (g, v.reduced (4.0f), shownLength, shownSize, getBodyAlpha());
}

void ReverbModule::refreshBody()
{
    const float len = proc.apvts.getRawParameterValue (params::id::revLength)->load();
    const float size = proc.apvts.getRawParameterValue (params::id::revSize)->load();
    if (std::abs (len - shownLength) > 1.0e-3f || std::abs (size - shownSize) > 1.0e-2f)
    {
        shownLength = len;
        shownSize = size;
        repaint (visualArea);
    }
}
}
