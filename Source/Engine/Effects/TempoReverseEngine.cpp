#include "TempoReverseEngine.h"

// Scaffold stub: package B implements Documentation/PHASE5_DESIGN.md §2.
namespace swellkeys::fx
{
void TempoReverseEngine::prepare (double sampleRate) { sr = sampleRate; reset(); }
void TempoReverseEngine::reset() noexcept { phase.store (0.0f); }
void TempoReverseEngine::beginBlock (const FxContext&, int) noexcept {}
void TempoReverseEngine::process (float*, float*, int, const TempoReverseSettings&) noexcept {}
bool TempoReverseEngine::isRunning() const noexcept { return false; }
float TempoReverseEngine::segmentPhase() const noexcept { return phase.load(); }
double TempoReverseEngine::segmentSeconds (const TempoReverseSettings&, double, int, int) noexcept { return 0.0; }
int TempoReverseEngine::latencySamplesFor (const TempoReverseSettings&, double, int, int, double) noexcept { return 0; }
}
