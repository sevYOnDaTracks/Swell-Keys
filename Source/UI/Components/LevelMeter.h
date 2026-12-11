#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_basics/juce_audio_basics.h>

namespace swellkeys::ui
{
// Peak meter L/R fed with the real output peaks of the processor (ballistics: instant attack, 20 dB/s fall).
class LevelMeter : public juce::Component
{
public:
    void push (float peakL, float peakR, float dtSeconds);
    void paint (juce::Graphics&) override;
private:
    float levelDb[2] { -90.0f, -90.0f }, holdDb[2] { -90.0f, -90.0f };
    float holdTime[2] {};
};
}
