#include "Dialogs.h"
#include "../Theme/SwellKeysLook.h"
#include "SwellLang.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace swellkeys::ui::dialogs
{
namespace
{
// Marks our dialogs so closeAll() only deletes those.
const juce::Identifier kDialogTag ("swellKeysDialog");

// JUCE's modal stack is process-wide: a plain modal AlertWindow would also block every other window of the process,
// so the other Swell Keys editors of the same host (one binary for every instance) would refuse clicks and send their
// key presses to this hidden dialog. These dialogs are modal for their own editor only.
class EditorDialog : public juce::AlertWindow
{
public:
    using juce::AlertWindow::AlertWindow;

    bool canModalEventBeSentToComponent (const juce::Component* target) override
    {
        if (target == nullptr) return false;
        auto* host = getParentComponent();
        if (host == nullptr || host == target || host->isParentOf (target)) return false;   // our editor: blocked
        // Another window: free, unless another of our dialogs (lower in the modal stack) blocks its own editor.
        for (int i = 0; i < juce::Component::getNumCurrentlyModalComponents(); ++i)
            if (auto* other = dynamic_cast<EditorDialog*> (juce::Component::getCurrentlyModalComponent (i)))
                if (other != this && other->blocksItsEditor (target))
                    return false;
        return true;
    }

private:
    bool blocksItsEditor (const juce::Component* target) const
    {
        auto* host = getParentComponent();
        return host != nullptr && (host == target || host->isParentOf (target)) && target != this && ! isParentOf (target);
    }
};

// The editor's look and feel is set straight away: AlertWindow lays out its title and message and gives its text
// editors their font while it is still unparented (default look and feel, system font), and only re-reads them on a
// look-and-feel change. Without this the title, the message and pre-filled text were drawn in the system font.
std::unique_ptr<juce::AlertWindow> makeDialog (juce::Component& host, const juce::String& title, const juce::String& message)
{
    auto w = std::make_unique<EditorDialog> (title, message, juce::MessageBoxIconType::NoIcon);
    w->setLookAndFeel (&host.getLookAndFeel());
    return w;
}

void launch (juce::Component& host, std::unique_ptr<juce::AlertWindow> owned, std::function<void (juce::AlertWindow&, int)> onResult)
{
    auto* w = owned.release();
    w->getProperties().set (kDialogTag, true);
    host.addAndMakeVisible (w);   // inherits the editor's look and feel
    w->setAlwaysOnTop (true);
    w->setCentrePosition (host.getLocalBounds().getCentre());
    juce::Component::SafePointer<juce::AlertWindow> safe (w);
    // deleteWhenDismissed: the window still exists while the callback runs, then it is deleted.
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, onResult] (int result)
    {
        if (auto* a = safe.getComponent())
            if (onResult) onResult (*a, result);
    }), true);
}
}

juce::Component& hostFor (juce::Component& c)
{
    if (auto* ed = dynamic_cast<juce::AudioProcessorEditor*> (&c)) return *ed;
    if (auto* ed = c.findParentComponentOfClass<juce::AudioProcessorEditor>()) return *ed;
    return *c.getTopLevelComponent();
}

void askForText (juce::Component& host, const juce::String& title, const juce::String& message, const std::vector<Field>& fields,
                 const juce::String& okText, std::function<void (const juce::StringArray&)> onOk)
{
    auto w = makeDialog (host, title, message);
    for (size_t i = 0; i < fields.size(); ++i)
    {
        w->addTextEditor ("field" + juce::String ((int) i), fields[i].initialText, fields[i].label);
        if (auto* te = w->getTextEditor ("field" + juce::String ((int) i)))
        {
            te->setFont (uiFont (15.0f));
            te->applyFontToAllText (uiFont (15.0f));   // the pre-filled text too, not only what is typed later
            te->setIndents (8, 6);
        }
    }
    w->addButton (okText, 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (swell::tr ("Cancel", "Annuler", "Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    const int n = (int) fields.size();
    launch (host, std::move (w), [onOk, n] (juce::AlertWindow& a, int result)
    {
        if (result != 1 || ! onOk) return;
        juce::StringArray values;
        for (int i = 0; i < n; ++i) values.add (a.getTextEditorContents ("field" + juce::String (i)));
        onOk (values);
    });
    // Focus the first field so the user can type at once.
    for (auto* child : host.getChildren())
        if (auto* a = dynamic_cast<juce::AlertWindow*> (child))
            if (auto* te = a->getTextEditor ("field0")) { te->grabKeyboardFocus(); te->selectAll(); }
}

void confirm (juce::Component& host, const juce::String& title, const juce::String& message, const juce::String& okText,
              std::function<void()> onOk)
{
    auto w = makeDialog (host, title, message);
    w->addButton (okText, 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton (swell::tr ("Cancel", "Annuler", "Cancelar"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    launch (host, std::move (w), [onOk] (juce::AlertWindow&, int result) { if (result == 1 && onOk) onOk(); });
}

void inform (juce::Component& host, const juce::String& title, const juce::String& message)
{
    auto w = makeDialog (host, title, message);
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    launch (host, std::move (w), {});
}

void closeAll (juce::Component& host)
{
    for (int i = host.getNumChildComponents(); --i >= 0;)
        if (auto* c = host.getChildComponent (i); c != nullptr && c->getProperties().contains (kDialogTag))
            delete c;   // the modal manager drops it; its callback finds nothing and does nothing
}

juce::StringArray splitTags (const juce::String& text)
{
    juce::StringArray tags;
    tags.addTokens (text, ",;", "\"");
    tags.trim();
    tags.removeEmptyStrings();
    return tags;
}
}
