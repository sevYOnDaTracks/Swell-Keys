#pragma once
#include "FxModule.h"

// The concrete rack modules (Documentation/PHASE5_DESIGN.md §6.2), in chain order:
//   Reverse (Tempo Reverse FX, 220) | Delay (160) | Reverse Reverb (166) | Reverb (168)
// Only modules that really work appear: Tone Shift, Vibrato and Filter come in phase 6.
//
// SCAFFOLD STATE: empty (package D adds the module classes here).
namespace swellkeys::ui
{
}
