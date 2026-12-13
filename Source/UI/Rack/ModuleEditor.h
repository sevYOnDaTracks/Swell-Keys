#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "../Components/EffectsPanel.h"
#include "../Components/IconButton.h"
#include "SwellLang.h"

class SwellKeysProcessor;

namespace swellkeys::ui
{
// Detail editor of a rack module (Delay or Reverb): an overlay over the centre column (banner + rack) with every
// parameter of that module at a comfortable size. It covers the module names; close with x or Esc.
// Documentation/PHASE5_DESIGN.md §6.2.
class ModuleEditor : public juce::Component
{
public:
    explicit ModuleEditor (SwellKeysProcessor&);
    ~ModuleEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override {}   // swallows clicks: nothing under the overlay reacts

    // Shows the editor of "delay" or "reverb" (false for any other module: nothing shown).
    bool open (const juce::String& moduleId);
    void close();
    bool isOpen() const noexcept { return isVisible() && panel != nullptr; }
    const juce::String& getModuleId() const noexcept { return shownId; }
    EffectsPanel* getPanel() const noexcept { return panel.get(); }
    std::function<void()> onClose;   // after close()
    juce::Button& getCloseButton() noexcept { return closeButton; }   // tests

private:
    SwellKeysProcessor& proc;
    std::unique_ptr<EffectsPanel> panel;
    IconButton closeButton { IconButton::Icon::close, swell::tr ("Close the details (Esc)", "Fermer les détails (Échap)", "Cerrar los detalles (Esc)") };
    juce::String shownId;
};
}
