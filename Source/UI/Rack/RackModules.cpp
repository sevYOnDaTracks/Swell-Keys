#include "RackModules.h"
#include "SwellLang.h"
#include "../Theme/SwellKeysLook.h"
#include "../../PluginProcessor.h"

namespace swellkeys::ui
{
namespace
{
bool paramOn (juce::AudioProcessorValueTreeState& s, const char* id) { return s.getRawParameterValue (id)->load() >= 0.5f; }

juce::StringArray idsWithPrefix (const char* const* ids, size_t n, const char* prefix)
{
    juce::StringArray out;
    for (size_t i = 0; i < n; ++i)
        if (juce::String (ids[i]).startsWith (prefix)) out.add (ids[i]);
    return out;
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
}

//==============================================================================
DelayModule::DelayModule (SwellKeysProcessor& p)
    : FxModule ("delay", "DELAY"), proc (p),
      mix (p.apvts, params::id::dlyMix, "Mix"),
      time (p.apvts, params::id::dlyTimeMs, swell::tr ("Time", "Temps", "Tiempo"), Knob::Style::rack),
      division (p.apvts, params::id::dlyDivision, swell::tr ("Time", "Temps", "Tiempo"), Knob::Style::rack),
      feedback (p.apvts, params::id::dlyFeedback, swell::tr ("Feedback", "Feedback", "Feedback"), Knob::Style::rack)
{
    bindPower (p.apvts, params::id::dlyOn, swell::tr ("Switch the delay on or off", "Activer ou couper le delay", "Activar o desactivar el delay"));
    setParameters (p.apvts, idsWithPrefix (params::effectIds, std::size (params::effectIds), "dly"));
    for (auto* c : std::initializer_list<juce::Component*> { &mix, &time, &division, &feedback }) addBodyControl (*c);
    stylePill (sync, swell::tr ("Sync the delay time to the host tempo (note values, dotted and triplets)", "Cale le temps du delay sur le tempo de l'hôte (valeurs de notes, pointées et triolets)", "Sincroniza el tiempo del delay con el tempo del host (figuras, con puntillo y tresillos)"));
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
    drawSpacedText (g, readout, v.reduced (8.0f, 4.0f).withHeight (16.0f), uiFont (12.0f, true), 0.0f, juce::Justification::centredRight);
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
ReverbModule::ReverbModule (SwellKeysProcessor& p)
    : FxModule ("reverb", "REVERB"), proc (p),
      mix (p.apvts, params::id::revMix, "Mix"),
      length (p.apvts, params::id::revLength, swell::tr ("Length", "Durée", "Duración"), Knob::Style::rack),
      tone (p.apvts, params::id::revTone, swell::tr ("Tone", "Ton", "Tono"), Knob::Style::rack)
{
    bindPower (p.apvts, params::id::revOn, swell::tr ("Switch the reverb on or off", "Activer ou couper la reverb", "Activar o desactivar la reverb"));
    setParameters (p.apvts, idsWithPrefix (params::effectIds, std::size (params::effectIds), "rev"));
    for (auto* c : std::initializer_list<juce::Component*> { &mix, &length, &tone }) addBodyControl (*c);
    stylePill (hq, swell::tr ("High quality: twice the reverb density (smoother tail, more CPU)", "Haute qualité : deux fois plus de densité (queue plus douce, plus de CPU)", "Alta calidad: el doble de densidad (cola más suave, más CPU)"));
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
