#include "FxRack.h"
#include <algorithm>

namespace swellkeys::ui
{
FxRack::FxRack (juce::AudioProcessorValueTreeState& s, std::function<double()> delayMs, std::function<double()> hostBpm)
    : panel (s, std::move (delayMs), std::move (hostBpm))
{
    addAndMakeVisible (panel);
}

FxRack::~FxRack() = default;

void FxRack::resized() { panel.setBounds (getLocalBounds()); }

void FxRack::refresh() { panel.refresh(); }

void FxRack::addModule (std::unique_ptr<FxModule> m, int chainPosition)
{
    if (m == nullptr) return;
    m->setChainPosition (chainPosition);
    addChildComponent (*m);   // scaffold: kept, not shown (package D lays the strip out)
    modules.push_back (std::move (m));
    std::stable_sort (modules.begin(), modules.end(), [] (const auto& a, const auto& b) { return a->getChainPosition() < b->getChainPosition(); });
}
}
