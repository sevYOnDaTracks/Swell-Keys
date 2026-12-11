#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace swellkeys::ui
{
// Waveform card of the Reverse page: the display key's sample with the segment the voice reads (computed by
// reverse::computeSegment), Start / End handles, fades, loop crossfade, streamed part. Documentation/PHASE5_DESIGN.md §6.3.
//
// SCAFFOLD STATE: empty component, not shown (package D implements it).
class WaveformView : public juce::Component
{
public:
    WaveformView();
    ~WaveformView() override;
};
}
