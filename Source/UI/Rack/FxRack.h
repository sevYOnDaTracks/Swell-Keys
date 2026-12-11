#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "FxModule.h"
#include "../Components/EffectsPanel.h"
#include <memory>
#include <vector>

namespace swellkeys::ui
{
// The effects area of the main page: a compact horizontal rack of modules in signal order
// (Reverse | Delay | Reverse Reverb | Reverb), scrolling horizontally when phase 6 modules no longer fit.
// See Documentation/PHASE5_DESIGN.md §6.2.
//
// SCAFFOLD STATE: wraps the existing EffectsPanel (Delay + Reverb) at the same bounds, so the main page looks and
// behaves exactly as before. addModule() keeps modules but does not show them yet. Package D replaces the inside.
class FxRack : public juce::Component
{
public:
    // 'delayMs' / 'hostBpm': what the processor runs at (read on the message thread).
    FxRack (juce::AudioProcessorValueTreeState&, std::function<double()> delayMs, std::function<double()> hostBpm);
    ~FxRack() override;

    void resized() override;
    void refresh();   // re-reads switches and readouts at once (a timer does it continuously)

    // Modules sorted by chain position; when their total width exceeds the rack, the strip scrolls (phase 6).
    void addModule (std::unique_ptr<FxModule>, int chainPosition);
    int getNumModules() const noexcept { return (int) modules.size(); }

    // Scaffold: the panel the rack currently wraps (tests, screenshots).
    EffectsPanel& getEffectsPanel() noexcept { return panel; }

private:
    EffectsPanel panel;
    std::vector<std::unique_ptr<FxModule>> modules;
};
}
