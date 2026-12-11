// Swell Keys - headers that must compile on their own: each is the first include of this translation unit, so a
// missing module include (e.g. juce::Decibels without juce_audio_basics) fails the build of the tests.
#include "Engine/Effects/OutputLimiter.h"

// Used by Tests/LevelTests.cpp (so this file is linked): one sample at 'inputDb' through a fresh limiter.
float standaloneLimiterPeak (float inputDb)
{
    swellkeys::fx::OutputLimiter lim;
    lim.prepare (48000.0);
    float s = juce::Decibels::decibelsToGain (inputDb);
    lim.process (&s, nullptr, 1);
    return std::abs (s);
}
