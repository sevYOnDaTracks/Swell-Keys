#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

// Asynchronous dialogs shown inside the plug-in window (an AlertWindow added as a child of 'host', modal through
// enterModalState): a plug-in must never run a modal loop, the host keeps running while a dialog is open.
// They block their own editor only: the other windows of the process (other Swell Keys editors) keep their mouse
// and keyboard.
namespace swellkeys::ui::dialogs
{
struct Field { juce::String label, initialText; };

// Text entry (one editor per field). onOk receives the texts, in field order. Nothing happens on Cancel.
void askForText (juce::Component& host, const juce::String& title, const juce::String& message, const std::vector<Field>& fields,
                 const juce::String& okText, std::function<void (const juce::StringArray&)> onOk);
// OK / Cancel question; onOk runs only on OK.
void confirm (juce::Component& host, const juce::String& title, const juce::String& message, const juce::String& okText,
              std::function<void()> onOk);
// Information or error with a single OK button.
void inform (juce::Component& host, const juce::String& title, const juce::String& message);
// The window that should hold dialogs for 'c': its plug-in editor, else its top-level component.
juce::Component& hostFor (juce::Component& c);
// Closes every dialog still open in 'host' (editor destruction): their callbacks do nothing.
void closeAll (juce::Component& host);

// "a, b ,c" -> { "a", "b", "c" } (trimmed, empty entries dropped).
juce::StringArray splitTags (const juce::String&);
}
