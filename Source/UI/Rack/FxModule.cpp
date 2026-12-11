#include "FxModule.h"

namespace swellkeys::ui
{
FxModule::FxModule (const juce::String& id, const juce::String& t) : moduleId (id), title (t) { setComponentID (id); }
FxModule::~FxModule() = default;
}
