#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

namespace swellkeys::ui
{
// Detail editor of a rack module (Delay or Reverb): an overlay over the centre column with every parameter of that
// module at a comfortable size. Close with x, Esc or a second click. Documentation/PHASE5_DESIGN.md §6.2.
//
// SCAFFOLD STATE: empty component, never shown (package D implements it).
class ModuleEditor : public juce::Component
{
public:
    ModuleEditor();
    ~ModuleEditor() override;
};
}
