#include "ReverseReverbEngine.h"

// Scaffold stub: package C implements Documentation/PHASE5_DESIGN.md §3.
namespace swellkeys::fx
{
ReverseReverbEngine::ReverseReverbEngine() = default;
ReverseReverbEngine::~ReverseReverbEngine() = default;

void ReverseReverbEngine::prepare (double sampleRate, int) { sr = sampleRate; }
void ReverseReverbEngine::reset() noexcept {}
void ReverseReverbEngine::wake() noexcept {}
void ReverseReverbEngine::resumeFromIdle() noexcept {}
void ReverseReverbEngine::setSettings (const ReverseReverbSettings&) noexcept {}

void ReverseReverbEngine::process (const float*, const float*, float* outL, float* outR, int n) noexcept
{
    juce::FloatVectorOperations::clear (outL, n);
    juce::FloatVectorOperations::clear (outR, n);
}

void ReverseReverbEngine::setNonRealtime (bool) noexcept {}
bool ReverseReverbEngine::isImpulseReady() const noexcept { return true; }
float ReverseReverbEngine::envelopeAt (const ReverseReverbSettings&, float) noexcept { return 0.0f; }
double ReverseReverbEngine::tailSeconds (const ReverseReverbSettings&) noexcept { return 0.0; }
}
