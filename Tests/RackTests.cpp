// Swell Keys - FX rack tests (the compact horizontal rack kept from phase 5: Delay | Reverb, their detail editors) and
// the compatibility of states saved by the phase 5 test build, whose Reverse features were withdrawn at the owner's
// request (Documentation/PHASE5_DESIGN.md). Synthetic WAV files are written to a temporary folder; the real library is
// only read (layout audit on a real instrument).
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "UI/Rack/RackModules.h"
#include "Engine/Effects/OutputLimiter.h"
#include "Utilities/AppPaths.h"
#include "TestCommon.h"
#include <iostream>

using namespace swellkeys;
using namespace swellkeys::ui;

namespace
{
bool waitUntil (std::function<bool()> cond, int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (! cond())
    {
        if (juce::Time::getMillisecondCounter() > end) return false;
        pumpMessages (10);
    }
    return true;
}

bool writeTone (const juce::File& f, int midiNote, double seconds, double leadSilence)
{
    f.getParentDirectory().createDirectory();
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
    if (out == nullptr) return false;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (16));
    if (writer == nullptr) return false;
    const int n = (int) (seconds * 48000.0), lead = (int) (leadSilence * 48000.0);
    juce::AudioBuffer<float> b (2, n);
    b.clear();
    const double hz = 440.0 * std::pow (2.0, (midiNote - 69) / 12.0);
    for (int i = lead; i < n; ++i)
    {
        const double t = (i - lead) / 48000.0;
        const auto v = 0.4f * (float) (std::sin (juce::MathConstants<double>::twoPi * hz * t) * std::exp (-1.2 * t));
        b.setSample (0, i, v); b.setSample (1, i, v * 0.9f);
    }
    return writer->writeFromAudioSampleBuffer (b, 0, n);
}

void setParam (SwellKeysProcessor& p, const char* id, float realValue)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (realValue));
}

float param (SwellKeysProcessor& p, const char* id) { return p.apvts.getRawParameterValue (id)->load(); }

void render (SwellKeysProcessor& p, std::vector<std::pair<int, juce::MidiMessage>> events, int total, int block = 512)
{
    juce::AudioBuffer<float> buf (2, block);
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = juce::jmin (block, total - pos);
        buf.setSize (2, n, false, false, true);
        juce::MidiBuffer midi;
        for (auto& [t, m] : events) if (t >= pos && t < pos + n) midi.addEvent (m, t - pos);
        p.processBlock (buf, midi);
    }
}

juce::MouseEvent mouseAt (juce::Component& c, juce::Point<float> pos)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    return juce::MouseEvent (src, pos, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), juce::MouseInputSource::defaultPressure,
                             juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                             juce::MouseInputSource::defaultTiltY, &c, &c, juce::Time::getCurrentTime(), pos, juce::Time::getCurrentTime(), 1, false);
}

struct GestureCounter : juce::AudioProcessorParameter::Listener
{
    explicit GestureCounter (juce::AudioProcessorParameter& prm) : p (prm) { p.addListener (this); }
    ~GestureCounter() override { p.removeListener (this); }
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int, bool starting) override { (starting ? begins : ends)++; }
    juce::AudioProcessorParameter& p;
    int begins = 0, ends = 0;
};

// A stand-in for a later module: proves the rack shares its width and scrolls when minimums no longer fit (never shipped).
class DummyModule : public FxModule
{
public:
    explicit DummyModule (int w) : FxModule ("testDummy", "TEST"), width (w) {}
    int preferredWidth() const override { return width; }
private:
    int width;
};

const char* powerIdOf (const juce::String& moduleId) { return moduleId == "delay" ? params::id::dlyOn : params::id::revOn; }
const char* mixIdOf (const juce::String& moduleId)   { return moduleId == "delay" ? params::id::dlyMix : params::id::revMix; }

VerticalSlider* mixSliderOf (FxModule& m)
{
    for (auto* c : m.getChildren())
        if (auto* v = dynamic_cast<VerticalSlider*> (c)) return v;
    return nullptr;
}

// Layout audit of a component tree: visible children inside their parent, visible siblings never overlapping,
// interactive controls at least 22 x 22, every label / value inside its bounds.
struct Audit
{
    int checked = 0, outside = 0, overlaps = 0, smallTargets = 0, clippedText = 0;
    juce::StringArray problems;
    void visit (juce::Component& parent)
    {
        juce::Array<juce::Component*> shown;
        for (auto* c : parent.getChildren()) if (c->isVisible()) shown.add (c);
        for (int i = 0; i < shown.size(); ++i)
        {
            auto* c = shown[i];
            ++checked;
            const auto name = parent.getName() + "/" + c->getName() + "(" + c->getComponentID() + ")";
            if (! parent.getLocalBounds().contains (c->getBounds())) { ++outside; problems.add ("outside: " + name + " " + c->getBounds().toString()); }
            for (int j = i + 1; j < shown.size(); ++j)
                if (c->getBounds().intersects (shown[j]->getBounds())) { ++overlaps; problems.add ("overlap: " + name + " / " + shown[j]->getName()); }
            const bool interactive = dynamic_cast<juce::Button*> (c) != nullptr || dynamic_cast<juce::Slider*> (c) != nullptr
                                     || dynamic_cast<juce::ComboBox*> (c) != nullptr;
            if (interactive && (c->getWidth() < 22 || c->getHeight() < 22)) { ++smallTargets; problems.add ("small: " + name + " " + c->getBounds().toString()); }
            bool fits = true;
            if (auto* k = dynamic_cast<Knob*> (c)) fits = k->textFits();
            else if (auto* v = dynamic_cast<VerticalSlider*> (c)) fits = v->textFits();
            else if (auto* m = dynamic_cast<FxModule*> (c)) fits = m->headerFits();
            if (! fits) { ++clippedText; problems.add ("text: " + name); }
            visit (*c);
        }
    }
    bool ok() const { return checked > 0 && outside == 0 && overlaps == 0 && smallTargets == 0 && clippedText == 0; }
    juce::String summary() const
    {
        return juce::String (checked) + " components, " + juce::String (outside) + " outside, " + juce::String (overlaps) + " overlaps, "
               + juce::String (smallTargets) + " small targets, " + juce::String (clippedText) + " clipped texts"
               + (problems.isEmpty() ? juce::String() : " - " + problems.joinIntoString ("; ").substring (0, 400));
    }
};

bool isWithdrawnId (const juce::String& id) { return id.startsWith ("rvs") || id.startsWith ("rfx") || id.startsWith ("rrv"); }

//==============================================================================
void testRackModules (SwellKeysProcessor& p, SwellKeysEditor& ed)
{
    section ("FX rack: Delay | Reverb, bound to their parameters, filling the rack");
    auto& rack = ed.getFxRack();
    rack.refresh();
    check (rack.getModuleIds() == juce::StringArray { "delay", "reverb" } && rack.getNumModules() == 2,
           "rack modules in chain order: Delay | Reverb, nothing else", rack.getModuleIds().joinIntoString (" | "));
    const auto banner = ed.getBannerArea(), fx = ed.getEffectsArea();
    check (rack.getBounds() == fx && fx.getX() == banner.getX() && fx.getWidth() == banner.getWidth() && fx.getY() == banner.getBottom() + 10
               && fx.getHeight() >= 240,
           "rack right under the banner, as wide as it", "banner " + banner.toString() + ", rack " + fx.toString());
    auto* d = rack.findModule ("delay");
    auto* r = rack.findModule ("reverb");
    const bool fill = d != nullptr && r != nullptr && d->getX() == 0 && r->getRight() == rack.getWidth() && r->getX() == d->getRight() + FxRack::kGap
                      && std::abs (d->getWidth() - r->getWidth()) <= 1 && d->getHeight() == rack.getHeight() && r->getHeight() == rack.getHeight();
    check (fill && ! rack.isOverflowing() && ! rack.isChevronShown (true) && ! rack.isChevronShown (false) && ! rack.areDotsShown(),
           "two equal modules fill the rack edge to edge (no empty slot), no scrolling affordance",
           d != nullptr && r != nullptr ? d->getBounds().toString() + " | " + r->getBounds().toString() : juce::String ("modules missing"));

    // The owner's defaults: Delay on (Ping-Pong, synced 1/4, mix 10 %, feedback 20 %), Reverb on (Ambient, mix 25 %, 3.27 s, HQ).
    {
        auto* delay = dynamic_cast<DelayModule*> (d);
        auto* reverb = dynamic_cast<ReverbModule*> (r);
        auto* dMix = delay != nullptr ? mixSliderOf (*delay) : nullptr;
        auto* rMix = reverb != nullptr ? mixSliderOf (*reverb) : nullptr;
        const bool ok = delay != nullptr && reverb != nullptr && dMix != nullptr && rMix != nullptr && delay->isOn() && reverb->isOn()
                        && delay->getSyncPill().getToggleState() && delay->getDivisionKnob().isVisible()
                        && delay->getDivisionKnob().slider.getTextFromValue (delay->getDivisionKnob().slider.getValue()) == "1/4"
                        && std::abs (dMix->slider.getValue() - 10.0) < 0.06 && std::abs (delay->getFeedbackKnob().slider.getValue() - 20.0) < 0.06
                        && std::abs (rMix->slider.getValue() - 25.0) < 0.06 && std::abs (reverb->getLengthKnob().slider.getValue() - 3.27) < 0.006
                        && reverb->getHQPill().getToggleState() && (int) param (p, params::id::dlyMode) == 2 && (int) param (p, params::id::revAlgo) == 4;
        check (ok, "fresh rack shows the owner's defaults: Delay on (Ping-Pong, sync 1/4, mix 10 %, feedback 20 %), Reverb on (Ambient, mix 25 %, 3.27 s, HQ)");
    }

    bool powerBound = true, mixBound = true, dimOk = true;
    juce::StringArray detail;
    for (int i = 0; i < rack.getNumModules(); ++i)
    {
        auto& m = *rack.getModule (i);
        const auto id = m.getModuleId();
        auto* power = m.getPowerButton();
        const float before = param (p, powerIdOf (id));
        setParam (p, powerIdOf (id), 1.0f);
        pumpMessages (30);
        rack.refresh();
        bool ok = power != nullptr && power->getToggleState() && m.isOn();
        setParam (p, powerIdOf (id), 0.0f);
        pumpMessages (30);
        rack.refresh();
        ok &= power != nullptr && ! power->getToggleState() && ! m.isOn();
        auto* mix = mixSliderOf (m);
        dimOk &= mix != nullptr && std::abs (mix->getAlpha() - FxModule::kOffAlpha) < 1.0e-3f && mix->isEnabled();
        if (power != nullptr) power->triggerClick();
        pumpMessages (30);
        rack.refresh();
        ok &= param (p, powerIdOf (id)) >= 0.5f && m.isOn() && mix != nullptr && std::abs (mix->getAlpha() - 1.0f) < 1.0e-3f;
        powerBound &= ok;
        if (! ok) detail.add (id);
        if (mix != nullptr)
        {
            const float mixBefore = param (p, mixIdOf (id));
            mix->slider.setValue (37.0, juce::sendNotificationSync);
            const bool toParam = std::abs (param (p, mixIdOf (id)) - 37.0f) < 0.06f;
            setParam (p, mixIdOf (id), 64.0f);
            pumpMessages (30);
            mixBound &= toParam && std::abs (mix->slider.getValue() - 64.0) < 0.06 && mix->getParameterId() == mixIdOf (id) && mix->getValueText().contains ("64");
            setParam (p, mixIdOf (id), mixBefore);
        }
        else mixBound = false;
        setParam (p, powerIdOf (id), before);
    }
    check (powerBound, "each module's power switch follows its parameter and switches it (both ways)", detail.joinIntoString (", "));
    check (mixBound, "each module's vertical Mix slider is bound both ways, its value printed");
    check (dimOk, "a module switched off is dimmed to 0.45 and stays usable");

    {
        auto* delay = dynamic_cast<DelayModule*> (rack.findModule ("delay"));
        auto* reverb = dynamic_cast<ReverbModule*> (rack.findModule ("reverb"));
        setParam (p, params::id::dlySync, 1.0f);
        pumpMessages (30);
        rack.refresh();
        const bool synced = delay->getDivisionKnob().isVisible() && ! delay->getTimeKnob().isVisible() && delay->getSyncPill().getToggleState();
        delay->getSyncPill().triggerClick();
        pumpMessages (30);
        rack.refresh();
        const bool free = param (p, params::id::dlySync) < 0.5f && delay->getTimeKnob().isVisible() && ! delay->getDivisionKnob().isVisible();
        setParam (p, params::id::dlyTimeMs, 500.0f);
        pumpMessages (30);
        rack.refresh();
        const bool readout = delay->getReadout() == "500 ms";
        setParam (p, params::id::dlySync, 1.0f);
        reverb->getHQPill().triggerClick();
        pumpMessages (30);
        const bool hqToggled = (param (p, params::id::revHQ) >= 0.5f) != params::defaults::revHQ;
        reverb->getHQPill().triggerClick();
        pumpMessages (30);
        check (synced && free && readout && hqToggled && (param (p, params::id::revHQ) >= 0.5f) == params::defaults::revHQ,
               "Delay: SYNC pill shows the division knob, free time shows ms; Reverb: HQ pill bound", delay->getReadout());
    }

    {
        auto* delay = rack.findModule ("delay");
        setParam (p, params::id::dlyFeedback, 70.0f);
        setParam (p, params::id::dlyMix, 40.0f);
        setParam (p, params::id::dlyOn, 0.0f);
        setParam (p, params::id::revMix, 33.0f);
        GestureCounter gc (*p.apvts.getParameter (params::id::dlyFeedback));
        delay->resetToDefaults();
        const bool reset = std::abs (param (p, params::id::dlyFeedback) - params::defaults::dlyFeedback) < 0.01f
                           && std::abs (param (p, params::id::dlyMix) - params::defaults::dlyMix) < 0.01f && param (p, params::id::dlyOn) >= 0.5f;
        check (reset && std::abs (param (p, params::id::revMix) - 33.0f) < 0.01f && gc.begins == 1 && gc.ends == 1 && delay->getParameterIds().size() == 10,
               "Reset module: Delay back to its defaults as gestures, the reverb untouched", juce::String (delay->getParameterIds().size()) + " parameters");
        rack.findModule ("reverb")->resetToDefaults();
        bool ownDefaults = true;
        for (auto* id : params::effectIds) ownDefaults &= std::abs (p.apvts.getParameter (id)->getValue() - p.apvts.getParameter (id)->getDefaultValue()) < 1.0e-4f;
        check (ownDefaults && rack.findModule ("reverb")->getParameterIds().size() == 10, "after Reset module, Delay and Reverb are both at the owner's defaults");
    }

    {
        render (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110) }, { 4800, juce::MidiMessage::noteOff (1, 60) } }, 24000);
        rack.refresh();
        check (p.isDelayRunning() && rack.findModule ("delay")->isTailLit(), "the delay's header dot glows while its tail rings (real engine state)");
        render (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 1024);
    }

    // Nothing of the withdrawn Reverse features is left in the editor.
    {
        bool leftover = false;
        std::function<void (juce::Component&)> visit = [&] (juce::Component& c)
        {
            if (auto* m = dynamic_cast<FxModule*> (&c)) leftover |= m->getTitle().containsIgnoreCase ("reverse");
            if (auto* b = dynamic_cast<juce::Button*> (&c)) leftover |= b->getButtonText().containsIgnoreCase ("reverse") || b->getTooltip().containsIgnoreCase ("reverse");
            for (auto* ch : c.getChildren()) visit (*ch);
        };
        visit (ed);
        check (! leftover, "no Reverse module, tab, pill or button left anywhere in the editor");
    }
}

void testSharingAndScrolling (SwellKeysEditor& ed)
{
    section ("FX rack: later modules share the width, then scroll when their minimums no longer fit");
    auto& rack = ed.getFxRack();
    const auto delayBefore = rack.findModule ("delay")->getBounds(), reverbBefore = rack.findModule ("reverb")->getBounds();
    rack.addModule (std::make_unique<DummyModule> (220), 50);
    rack.refresh();
    {
        auto* first = rack.getModule (0);
        auto* last = rack.getModule (2);
        check (rack.getNumModules() == 3 && ! rack.isOverflowing() && first->getX() == 0 && last->getRight() == rack.getWidth()
                   && std::abs (first->getWidth() - last->getWidth()) <= 2,
               "a 3rd module that fits: the three share the rack edge to edge", first->getBounds().toString() + " ... " + last->getBounds().toString());
    }
    rack.removeModule ("testDummy");
    rack.addModule (std::make_unique<DummyModule> (480), 50);
    rack.refresh();
    auto* dummy = rack.findModule ("testDummy");
    check (rack.getNumModules() == 3 && rack.getModuleIds()[2] == "testDummy" && rack.isOverflowing() && rack.areDotsShown()
               && rack.isChevronShown (true) && ! rack.isChevronShown (false) && rack.findModule ("delay")->getWidth() == rackwidth::delay,
           "minimums past the rack width: modules at their minimum, right chevron and dots appear",
           "content " + juce::String (rack.getMaxScroll() + rack.getWidth()) + " px in " + juce::String (rack.getWidth()));
    rack.setScrollOffset (rack.getMaxScroll());
    check (rack.getStripArea().contains (dummy->getBounds()) && ! rack.isChevronShown (true) && rack.isChevronShown (false),
           "scrolled to the end: the last module is whole, left chevron shown", dummy->getBounds().toString());
    rack.stepModule (-1);
    waitUntil ([&] { return rack.getScrollOffset() < rack.getMaxScroll(); }, 1500);
    check (rack.getScrollOffset() < rack.getMaxScroll(), "a chevron click steps back (animated)", juce::String (rack.getScrollOffset()));
    juce::MouseWheelDetails wheel { 0.0f, -0.5f, false, false, false };
    const int o1 = rack.getScrollOffset();
    rack.mouseWheelMove (mouseAt (rack, { 300.0f, 100.0f }), wheel);
    check (rack.getScrollOffset() > o1, "the mouse wheel scrolls the strip");
    rack.removeModule ("testDummy");
    check (rack.getNumModules() == 2 && ! rack.isOverflowing() && ! rack.areDotsShown() && rack.getScrollOffset() == 0
               && rack.findModule ("delay")->getBounds() == delayBefore && rack.findModule ("reverb")->getBounds() == reverbBefore,
           "back to Delay | Reverb: the same layout as before, no chevrons, no dots");
}

// The detail editor's picture and knob rows fill the body under the header (16 px padding): at most a few px blank
// above or below them.
juce::String detailBodyGaps (const EffectsPanel& panel, int& worst)
{
    const int bodyTop = EffectsPanel::kHeaderHeight + 16, bodyBottom = panel.getHeight() - 16;
    juce::Rectangle<int> knobs;
    for (auto* c : panel.getChildren())
        if (dynamic_cast<Knob*> (c) != nullptr && c->isVisible()) knobs = knobs.isEmpty() ? c->getBounds() : knobs.getUnion (c->getBounds());
    const auto v = panel.getVisualArea();
    worst = std::max ({ knobs.getY() - bodyTop, bodyBottom - knobs.getBottom(), v.getY() - bodyTop, bodyBottom - v.getBottom() });
    return "knobs " + knobs.toString() + ", picture " + v.toString() + ", body " + juce::String (bodyTop) + ".." + juce::String (bodyBottom);
}

void testModuleEditor (SwellKeysProcessor& p, SwellKeysEditor& ed)
{
    section ("FX rack: detail editors");
    auto& rack = ed.getFxRack();
    auto& me = ed.getModuleEditor();
    rack.findModule ("delay")->expand();
    juce::StringArray dly;
    for (auto* id : params::effectIds) if (juce::String (id).startsWith ("dly")) dly.add (id);
    auto* panel = me.getPanel();
    bool all = panel != nullptr && me.isOpen() && me.getModuleId() == "delay";
    for (auto& id : dly) all &= panel != nullptr && panel->getBoundParameterIds().contains (id);
    check (all && dly.size() == 10 && me.getBounds() == ed.getBannerArea().getUnion (ed.getEffectsArea()),
           "Delay name -> detail editor over the banner and the rack with all 10 delay parameters", me.getBounds().toString());
    {
        setParam (p, params::id::dlyFeedback, 55.0f);
        pumpMessages (40);
        bool follows = false;
        for (auto* c : panel->getChildren())
            if (auto* k = dynamic_cast<Knob*> (c))
                if (k->getParameterId() == params::id::dlyFeedback) follows = std::abs (k->slider.getValue() - 55.0) < 0.05;
        check (follows, "the detail editor's Feedback knob follows the parameter");
        setParam (p, params::id::dlyFeedback, params::defaults::dlyFeedback);
    }
    Audit a;
    a.visit (me);
    check (a.ok(), "Delay detail editor layout: inside, no overlap, targets >= 22 px, texts fit", a.summary());
    {
        int worst = 0;
        const auto d = detailBodyGaps (*me.getPanel(), worst);
        check (worst <= 4, "Delay detail editor: the picture and the knob rows fill the body, no blank band", d);
    }
    me.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    check (! me.isOpen() && ! me.isVisible() && rack.isVisible(), "Esc closes it");
    ed.openModuleEditor ("reverb");
    juce::StringArray rev;
    for (auto* id : params::effectIds) if (juce::String (id).startsWith ("rev")) rev.add (id);
    bool allRev = me.isOpen() && me.getPanel() != nullptr && me.getPanel()->getEffect() == EffectsPanel::Effect::reverb;
    for (auto& id : rev) allRev &= me.getPanel() != nullptr && me.getPanel()->getBoundParameterIds().contains (id);
    check (allRev && rev.size() == 10, "Reverb -> its detail editor with all 10 reverb parameters (algorithm, size, damping, width...)");
    Audit ar;
    ar.visit (me);
    check (ar.ok(), "Reverb detail editor layout: inside, no overlap, targets >= 22 px, texts fit", ar.summary());
    {
        int worst = 0;
        const auto d = detailBodyGaps (*me.getPanel(), worst);
        check (worst <= 4, "Reverb detail editor: the picture and the knob rows fill the body, no blank band", d);
    }
    {
        // The overlay covers the module names: a click where REVERB was reaches the detail editor, not the module.
        auto* rv = rack.findModule ("reverb");
        auto* content = me.getParentComponent();   // the editor's scaled content (the editor itself is not on screen here)
        const auto namePt = content->getLocalPoint (rv, rv->getExpandArea().getCentre());
        auto* hit = content->getComponentAt (namePt);
        check (hit != nullptr && (hit == &me || me.isParentOf (hit)), "the open detail editor covers the module names",
               namePt.toString() + (hit == nullptr ? " -> nothing" : hit == rv || rv->isParentOf (hit) ? " -> the Reverb module" : juce::String()));
        ed.openModuleEditor ("reverb");
        check (me.isOpen() && me.getModuleId() == "reverb", "opening the module already shown keeps it open");
    }
    me.getCloseButton().triggerClick();
    pumpMessages (20);
    check (! me.isOpen() && ! me.isVisible() && rack.isVisible(), "its x button closes it");
    check (! me.open ("tempoReverse") && ! me.open ("reverseReverb") && ! me.isOpen(), "no detail editor for the withdrawn Reverse modules");

    {
        // Tooltips (the rack's controls carry many) are drawn in Geist like the rest, not in the system sans-serif.
        auto* look = dynamic_cast<SwellKeysLook*> (&ed.getLookAndFeel());
        const auto tl = SwellKeysLook::layoutTooltip ("Delay Mix - drag up or down, double-click to reset", juce::Colours::white);
        const auto geist = uiFont (13.0f, true).getTypefaceName();
        bool inGeist = look != nullptr && tl.getNumLines() > 0 && geist.containsIgnoreCase ("Geist");
        juce::String faces;
        for (int i = 0; i < tl.getNumLines(); ++i)
            for (auto* run : tl.getLine (i).runs)
            {
                inGeist &= run->font.getTypefaceName() == geist;
                faces << run->font.getTypefaceName() << " ";
            }
        juce::Rectangle<int> parent (0, 0, 1000, 800);
        const auto b = look != nullptr ? look->getTooltipBounds ("Delay Mix", { 100, 100 }, parent) : juce::Rectangle<int>();
        check (inGeist && parent.contains (b) && b.getWidth() >= 40, "tooltips are laid out and drawn in Geist", faces + b.toString());
    }
}

void testLayoutAudit (SwellKeysEditor& ed)
{
    section ("FX rack: layout at 1x, 0.6x and 1.5x");
    for (const double sz : { 1.0, 0.6, 1.5 })
    {
        ed.setSize (juce::roundToInt (SwellKeysEditor::designWidth * sz), juce::roundToInt (SwellKeysEditor::designHeight * sz));
        ed.refreshNow();
        auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, 1.0f);
        Audit rack;
        rack.visit (ed.getFxRack());
        check (rack.ok() && img.getWidth() == juce::roundToInt (SwellKeysEditor::designWidth * sz),
               "rack at " + juce::String (sz, 1) + "x: every control inside its module, no overlap, targets >= 22 px, texts fit", rack.summary());
    }
    ed.setSize (SwellKeysEditor::designWidth, SwellKeysEditor::designHeight);
}

void runOn (SwellKeysProcessor& p, const juce::String& what, bool full)
{
    std::unique_ptr<juce::AudioProcessorEditor> base (p.createEditor());
    auto* ed = dynamic_cast<SwellKeysEditor*> (base.get());
    check (ed != nullptr, "editor created (" + what + ")");
    if (ed == nullptr) return;
    ed->setSize (SwellKeysEditor::designWidth, SwellKeysEditor::designHeight);
    pumpMessages (100);
    if (full)
    {
        testRackModules (p, *ed);
        testSharingAndScrolling (*ed);
        testModuleEditor (p, *ed);
    }
    testLayoutAudit (*ed);
    p.editorBeingDeleted (ed);
    base.reset();
    check (true, "editor destroyed without crash (" + what + ")");
}

//==============================================================================
// States written by the phase 5 test build: Reverse parameters (version hint 3) and the host tempo of Grid Align.
void testPhase5States (SwellKeysProcessor& p)
{
    section ("Withdrawn Reverse: projects and presets of the phase 5 test build still load, their Reverse values ignored");
    bool noIds = true;
    for (auto* prm : p.getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (prm))
            noIds &= ! isWithdrawnId (rp->paramID) && rp->getVersionHint() <= params::kVersionHintEffects;
    check (noIds && params::kVersionHint == params::kVersionHintEffects,
           "no rvs / rfx / rrv parameter in the host's automation list, latest version hint back to 2 (hint 3 retired)",
           juce::String (p.getParameters().size()) + " parameters");
    const int limiterLatency = [] { fx::OutputLimiter lim; lim.prepare (48000.0); return lim.getLatencySamples(); }();
    check (p.getLatencySamples() == limiterLatency && limiterLatency > 0,
           "reported latency = the output limiter's look-ahead only", juce::String (p.getLatencySamples()) + " samples");

    // A non-default sound, saved by this build.
    setParam (p, params::id::dlyFeedback, 47.0f);
    setParam (p, params::id::revMix, 31.0f);
    setParam (p, params::id::attack, 0.25f);
    juce::MemoryBlock current;
    p.getStateInformation (current);

    // The same project as the phase 5 test build wrote it: Reverse parameters (some switched on), the host tempo, and
    // the same values in the preset snapshot.
    auto xml = juce::AudioProcessor::getXmlFromBinary (current.getData(), (int) current.getSize());
    check (xml != nullptr, "state parsed");
    if (xml == nullptr) return;
    auto tree = juce::ValueTree::fromXml (*xml);
    const std::pair<const char*, float> reverseValues[] = { { "rvsMode", 1.0f }, { "rvsMix", 100.0f }, { "rvsLength", 3.0f }, { "rfxOn", 1.0f },
                                                            { "rfxAlign", 1.0f }, { "rfxDivision", 3.0f }, { "rrvOn", 1.0f }, { "rrvMix", 70.0f } };
    for (auto& [id, v] : reverseValues)
    {
        juce::ValueTree c ("PARAM");
        c.setProperty ("id", id, nullptr);
        c.setProperty ("value", v, nullptr);
        tree.appendChild (c, nullptr);
    }
    tree.setProperty ("hostBpm", 97.0, nullptr);
    tree.setProperty ("hostTimeSigNum", 3, nullptr);
    tree.setProperty ("hostTimeSigDen", 4, nullptr);
    {
        auto snap = juce::JSON::parse (tree.getProperty ("presetSnapshot").toString());
        if (auto* o = snap.getDynamicObject())
            for (auto& [id, v] : reverseValues) o->setProperty (id, (double) v);
        tree.setProperty ("presetSnapshot", juce::JSON::toString (snap, true), nullptr);
    }
    juce::MemoryBlock phase5;
    if (auto x = tree.createXml()) juce::AudioProcessor::copyXmlToBinary (*x, phase5);

    SwellKeysProcessor q;
    q.setPlayConfigDetails (0, 2, 48000, 512);
    q.prepareToPlay (48000, 512);
    q.setStateInformation (phase5.getData(), (int) phase5.getSize());
    pumpMessages (100);
    bool same = true;
    juce::StringArray diff;
    for (auto* prm : p.getParameters())
        if (auto* a = dynamic_cast<juce::RangedAudioParameter*> (prm))
            if (auto* b = q.apvts.getParameter (a->paramID); b == nullptr || std::abs (a->getValue() - b->getValue()) > 1.0e-6f)
            {
                same = false;
                diff.add (a->paramID);
            }
    check (same, "a phase 5 project loads without error: every parameter as saved, the Reverse values ignored", diff.joinIntoString (", "));
    check (q.getLatencySamples() == limiterLatency, "its Grid Align latency is gone: only the limiter's look-ahead is reported",
           juce::String (q.getLatencySamples()) + " samples");
    check (p.isPresetModified() && q.isPresetModified() && q.getCurrentPresetKey() == p.getCurrentPresetKey(),
           "same preset, modified exactly as in the saving instance (the ignored Reverse values change nothing)");
    juce::MemoryBlock resaved;
    q.getStateInformation (resaved);
    const auto resavedText = resaved.toString();
    bool clean = true;
    for (auto& [id, v] : reverseValues) clean &= ! resavedText.contains (id);
    check (clean && ! resavedText.contains ("hostBpm") && ! resavedText.contains ("hostTimeSig"),
           "saved again, the project no longer carries the Reverse values or the host tempo");
    check (resaved == current, "saved again, it is byte-identical to the same project saved by this build",
           juce::String ((int) resaved.getSize()) + " vs " + juce::String ((int) current.getSize()) + " bytes");

    // Projects of this build (version 2) round-trip unchanged.
    {
        SwellKeysProcessor r;
        r.setStateInformation (current.getData(), (int) current.getSize());
        pumpMessages (50);
        juce::MemoryBlock again;
        r.getStateInformation (again);
        check (again == current, "a version 2 project of this build restores and saves back byte-identical");
    }

    // A project of a later build, with a parameter this build does not have (not a retired id): its value is kept and
    // saved back, as JUCE keeps it, so that build finds it again. Only the retired Reverse ids are dropped.
    {
        auto future = juce::ValueTree::fromXml (*xml);
        juce::ValueTree c ("PARAM");
        c.setProperty ("id", "futureParam", nullptr);
        c.setProperty ("value", 0.625f, nullptr);
        future.appendChild (c, nullptr);
        auto snap = juce::JSON::parse (future.getProperty ("presetSnapshot").toString());
        if (auto* o = snap.getDynamicObject()) o->setProperty ("futureParam", 0.375);
        future.setProperty ("presetSnapshot", juce::JSON::toString (snap, true), nullptr);
        juce::MemoryBlock later;
        if (auto x = future.createXml()) juce::AudioProcessor::copyXmlToBinary (*x, later);
        SwellKeysProcessor r;
        r.setStateInformation (later.getData(), (int) later.getSize());
        pumpMessages (50);
        juce::MemoryBlock back;
        r.getStateInformation (back);
        bool kept = false, inSnapshot = false;
        if (auto bx = juce::AudioProcessor::getXmlFromBinary (back.getData(), (int) back.getSize()))
        {
            const auto bt = juce::ValueTree::fromXml (*bx);
            const auto fp = bt.getChildWithProperty ("id", "futureParam");
            kept = fp.isValid() && std::abs ((float) fp.getProperty ("value") - 0.625f) < 1.0e-6f;
            const auto bs = juce::JSON::parse (bt.getProperty ("presetSnapshot").toString());
            inSnapshot = bs.getDynamicObject() != nullptr && bs.getDynamicObject()->hasProperty ("futureParam")
                         && std::abs ((double) bs["futureParam"] - 0.375) < 1.0e-6;
        }
        check (kept && inSnapshot && r.isPresetModified() == p.isPresetModified(),
               "a later build's unknown parameter survives a load and save here (state and preset snapshot)");
    }

    // A user preset saved by the phase 5 test build (Reverse values in its parameters).
    {
        const auto key = p.saveUserPreset ("Phase 5 Reverse preset", {}, true);
        const auto* info = key.isNotEmpty() ? p.getPresets().find (key) : nullptr;
        bool loaded = false;
        juce::String detail = key.isEmpty() ? p.getPresetError() : juce::String();
        if (info != nullptr && info->file.existsAsFile())
        {
            const auto file = info->file;
            auto json = juce::JSON::parse (file.loadFileAsString());
            if (auto* params = json["parameters"].getDynamicObject())
                for (auto& [id, v] : reverseValues) params->setProperty (id, (double) v);
            file.replaceWithText (juce::JSON::toString (json, false));
            setParam (p, params::id::dlyFeedback, 12.0f);
            loaded = p.loadPreset (key, false);
            pumpMessages (50);
            loaded &= std::abs (param (p, params::id::dlyFeedback) - 47.0f) < 0.06f && ! p.isPresetModified();
            detail = "feedback " + juce::String (param (p, params::id::dlyFeedback), 1) + (p.getPresetError().isNotEmpty() ? ", " + p.getPresetError() : juce::String());
            p.getPresets().remove (key);
        }
        check (loaded, "a phase 5 user preset loads: its own values applied, the Reverse ones ignored, not shown as modified", detail);
    }
    for (auto* id : { params::id::dlyFeedback, params::id::revMix, params::id::attack })
    {
        auto* prm = p.apvts.getParameter (id);
        prm->setValueNotifyingHost (prm->getDefaultValue());
    }
}
}

void runRackTests (const juce::File& libraryRoot, bool quick)
{
    juce::ignoreUnused (quick);
    auto base = testTempFolder().getChildFile ("swellkeys-rack-tests");
    base.deleteRecursively();
    auto lib = base.getChildFile ("Library");
    const bool written = writeTone (lib.getChildFile ("Keys/Rack Tone/Rack Tone C4.wav"), 60, 3.0, 0.2)
                      && writeTone (lib.getChildFile ("Keys/Rack Tone/Rack Tone C5.wav"), 72, 3.0, 0.2);
    check (written, "synthetic library written (temporary folder)");
    const auto savedSupport = paths::supportFolder();
    paths::setSupportFolderOverride (base.getChildFile ("Support"));
    paths::setLibraryRootOverride (lib);
    {
        const juce::String id = "Keys/Rack Tone";
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 512);
        p.prepareToPlay (48000, 512);
        waitUntil ([&] { return p.getLibrary().hasScanned() && p.getCurrentPresetKey().isNotEmpty(); }, 30000);
        p.loadPreset ("inst:" + id, false);
        waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == id; }, 30000);
        check (p.getLoadedInstrumentId() == id, "synthetic instrument loaded");
        render (p, {}, 1024);
        runOn (p, "synthetic instrument", true);
        testPhase5States (p);
    }

    if (libraryRoot.isDirectory())
    {
        paths::setLibraryRootOverride (libraryRoot);
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 512);
        p.prepareToPlay (48000, 512);
        waitUntil ([&] { return p.getLibrary().hasScanned() && p.getCurrentPresetKey().isNotEmpty(); }, 60000);
        waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrument() != nullptr; }, 60000);
        check (p.getLoadedInstrument() != nullptr, "real library: an instrument loaded", p.getLoadedInstrumentId());
        render (p, {}, 1024);
        runOn (p, "real library: " + p.getLoadedInstrumentId(), false);
    }
    paths::setSupportFolderOverride (savedSupport);
    paths::setLibraryRootOverride ({});
    base.deleteRecursively();
}
