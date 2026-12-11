#include "LevelMeter.h"
#include "../Theme/SwellKeysLook.h"

namespace swellkeys::ui
{
void LevelMeter::push (float l, float r, float dt)
{
    const float in[2] = { l, r };
    for (int c = 0; c < 2; ++c)
    {
        const float db = juce::Decibels::gainToDecibels (in[c], -90.0f);
        levelDb[c] = db >= levelDb[c] ? db : juce::jmax (db, levelDb[c] - 20.0f * dt);
        if (db >= holdDb[c]) { holdDb[c] = db; holdTime[c] = 1.2f; }
        else if ((holdTime[c] -= dt) <= 0.0f) holdDb[c] = juce::jmax (levelDb[c], holdDb[c] - 30.0f * dt);
    }
    repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    const float gap = 3.0f, w = (b.getWidth() - gap) * 0.5f;
    auto toY = [&] (float db) { return juce::jmap (juce::jlimit (-60.0f, 0.0f, db), -60.0f, 0.0f, b.getBottom(), b.getY()); };
    for (int c = 0; c < 2; ++c)
    {
        auto bar = juce::Rectangle<float> (b.getX() + (float) c * (w + gap), b.getY(), w, b.getHeight());
        g.setColour (colours::surface);
        g.fillRoundedRectangle (bar, 1.5f);
        const float y = toY (levelDb[c]);
        juce::ColourGradient grad (colours::champagne.withAlpha (0.55f), 0, b.getBottom(), colours::glow, 0, toY (-6.0f), false);
        grad.addColour (1.0, colours::danger);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (bar.withTop (y), 1.5f);
        if (holdDb[c] > -59.0f)
        {
            g.setColour (holdDb[c] > -0.1f ? colours::danger : colours::glow);
            g.fillRect (bar.withY (toY (holdDb[c])).withHeight (1.5f));
        }
    }
}
}
