#include "ReversePage.h"
#include "../../PluginProcessor.h"

namespace swellkeys::ui
{
ReversePage::ReversePage (SwellKeysProcessor& p) : processor (p) { juce::ignoreUnused (processor); }
ReversePage::~ReversePage() = default;
}
