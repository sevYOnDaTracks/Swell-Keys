// Swell Keys - phase 5 tests, package D: Reverse UI: rack, tabs, Reverse page (D1-D11). Documentation/PHASE5_DESIGN.md §8.
// Owned by package D. Test helpers are copied into the anonymous namespace of this file (no shared test code).
// Synthetic WAV files are written to a temporary folder; the real library is only read (D2 / D8 on a real instrument).
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "UI/Rack/RackModules.h"
#include "Engine/ReverseEngine/SampleReverse.h"
#include "Utilities/AppPaths.h"
#include "TestCommon.h"
#include <algorithm>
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

// A decaying tone with leading silence (the leading trim is visible on the waveform).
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

class FixedPlayHead : public juce::AudioPlayHead
{
public:
    juce::Optional<double> bpm;
    int num = 4, den = 4;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        if (bpm.hasValue()) info.setBpm (*bpm);
        info.setTimeSignature (TimeSignature { num, den });
        info.setIsPlaying (true);
        return info;
    }
};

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

void resetReverse (SwellKeysProcessor& p)
{
    for (auto* id : params::reverseIds) { auto* prm = p.apvts.getParameter (id); prm->setValueNotifyingHost (prm->getDefaultValue()); }
}

juce::MouseEvent mouseAt (juce::Component& c, juce::Point<float> pos, juce::Point<float> downPos, bool dragged)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    return juce::MouseEvent (src, pos, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), juce::MouseInputSource::defaultPressure,
                             juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                             juce::MouseInputSource::defaultTiltY, &c, &c, juce::Time::getCurrentTime(), downPos, juce::Time::getCurrentTime(), 1, dragged);
}

// Counts the host gestures of one parameter.
struct GestureCounter : juce::AudioProcessorParameter::Listener
{
    explicit GestureCounter (juce::AudioProcessorParameter& prm) : p (prm) { p.addListener (this); }
    ~GestureCounter() override { p.removeListener (this); }
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int, bool starting) override { (starting ? begins : ends)++; }
    juce::AudioProcessorParameter& p;
    int begins = 0, ends = 0;
};

// A phase 6 stand-in: proves the rack scrolls when modules no longer fit (never shipped).
class DummyModule : public FxModule
{
public:
    explicit DummyModule (int w) : FxModule ("testDummy", "TEST"), width (w) {}
    int preferredWidth() const override { return width; }
private:
    int width;
};

const char* powerIdOf (const juce::String& moduleId)
{
    if (moduleId == "tempoReverse") return params::id::rfxOn;
    if (moduleId == "delay") return params::id::dlyOn;
    if (moduleId == "reverseReverb") return params::id::rrvOn;
    return params::id::revOn;
}

const char* mixIdOf (const juce::String& moduleId)
{
    if (moduleId == "tempoReverse") return params::id::rfxMix;
    if (moduleId == "delay") return params::id::dlyMix;
    if (moduleId == "reverseReverb") return params::id::rrvMix;
    return params::id::revMix;
}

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
    void visit (juce::Component& parent, bool checkOverlaps = true)
    {
        juce::Array<juce::Component*> shown;
        for (auto* c : parent.getChildren()) if (c->isVisible()) shown.add (c);
        for (int i = 0; i < shown.size(); ++i)
        {
            auto* c = shown[i];
            ++checked;
            const auto name = parent.getName() + "/" + c->getName() + "(" + c->getComponentID() + ")";
            if (! parent.getLocalBounds().contains (c->getBounds())) { ++outside; problems.add ("outside: " + name + " " + c->getBounds().toString()); }
            if (checkOverlaps)
                for (int j = i + 1; j < shown.size(); ++j)
                    if (c->getBounds().intersects (shown[j]->getBounds())) { ++overlaps; problems.add ("overlap: " + name + " / " + shown[j]->getComponentID()); }
            const bool interactive = dynamic_cast<juce::Button*> (c) != nullptr || dynamic_cast<juce::Slider*> (c) != nullptr
                                     || dynamic_cast<juce::ComboBox*> (c) != nullptr || dynamic_cast<SegmentedControl*> (c) != nullptr;
            if (interactive && (c->getWidth() < 22 || c->getHeight() < 22)) { ++smallTargets; problems.add ("small: " + name + " " + c->getBounds().toString()); }
            if (auto* g = dynamic_cast<ChoiceGrid*> (c))
                for (int k = 0; k < g->getNumCells(); ++k)
                    if (g->getCellBounds (k).getWidth() < 22 || g->getCellBounds (k).getHeight() < 22) { ++smallTargets; problems.add ("small cell " + g->getCell (k).label); }
            bool fits = true;
            if (auto* k = dynamic_cast<Knob*> (c)) fits = k->textFits();
            else if (auto* v = dynamic_cast<VerticalSlider*> (c)) fits = v->textFits();
            else if (auto* t = dynamic_cast<ToggleSwitch*> (c)) fits = t->textFits();
            else if (auto* gr = dynamic_cast<ChoiceGrid*> (c)) fits = gr->textFits();
            else if (auto* s = dynamic_cast<SegmentedControl*> (c)) fits = s->textFits();
            else if (auto* m = dynamic_cast<FxModule*> (c)) fits = m->headerFits();
            if (! fits)
            {
                ++clippedText;
                auto* m = dynamic_cast<FxModule*> (c);
                problems.add ("text: " + name + (m != nullptr ? " header short by " + juce::String (-m->headerSlack()) + " px" : juce::String()));
            }
            visit (*c, checkOverlaps);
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

//==============================================================================
void testRackModules (SwellKeysProcessor& p, SwellKeysEditor& ed)
{
    section ("Reverse UI D1: the FX rack holds the working modules, bound to their parameters");
    auto& rack = ed.getFxRack();
    rack.refresh();
    check (rack.getModuleIds() == juce::StringArray { "tempoReverse", "delay", "reverseReverb", "reverb" },
           "rack modules in chain order: Reverse | Delay | Reverse Reverb | Reverb", rack.getModuleIds().joinIntoString (" | "));
    bool noFake = true;
    for (int i = 0; i < rack.getNumModules(); ++i)
    {
        const auto t = rack.getModule (i)->getTitle().toLowerCase();
        noFake &= ! t.contains ("tone shift") && ! t.contains ("vibrato") && ! t.contains ("filter");
    }
    check (noFake && rack.getNumModules() == 4, "no unimplemented effect in the rack (Tone Shift, Vibrato, Filter come in phase 6)");
    check (ed.getEffectsArea() == juce::Rectangle<int> (336, 336, 738, 244) && rack.getBounds() == ed.getEffectsArea(),
           "rack at x 336-1074, y 336-580 (design space)", rack.getBounds().toString());
    int widths = 0;
    juce::StringArray slack;
    for (int i = 0; i < rack.getNumModules(); ++i)
    {
        widths += rack.getModule (i)->getWidth();
        slack.add (rack.getModule (i)->getModuleId() + " " + juce::String (rack.getModule (i)->headerSlack()));
    }
    std::cout << "    header slack (px): " << slack.joinIntoString (", ") << std::endl;
    check (widths + 3 * FxRack::kGap == 738 && ! rack.isOverflowing() && ! rack.isChevronShown (true) && ! rack.isChevronShown (false) && ! rack.areDotsShown(),
           "module widths fill the rack exactly, no scrolling affordance while everything fits", juce::String (widths) + " + 3 x 8 px");

    // A fresh instance shows the owner's defaults (main, 63d335b): Delay ON (Ping-Pong, synced 1/4, mix 10 %, feedback
    // 20 %), Reverb ON (mix 25 %, 3.27 s, HQ), both reverse modules off.
    {
        auto* delay = dynamic_cast<DelayModule*> (rack.findModule ("delay"));
        auto* reverb = dynamic_cast<ReverbModule*> (rack.findModule ("reverb"));
        auto* dMix = delay != nullptr ? mixSliderOf (*delay) : nullptr;
        auto* rMix = reverb != nullptr ? mixSliderOf (*reverb) : nullptr;
        const bool ok = delay != nullptr && reverb != nullptr && dMix != nullptr && rMix != nullptr
                        && delay->isOn() && reverb->isOn() && ! rack.findModule ("tempoReverse")->isOn() && ! rack.findModule ("reverseReverb")->isOn()
                        && delay->getSyncPill().getToggleState() && delay->getDivisionKnob().isVisible()
                        && delay->getDivisionKnob().slider.getTextFromValue (delay->getDivisionKnob().slider.getValue()) == "1/4"
                        && std::abs (dMix->slider.getValue() - 10.0) < 0.06 && std::abs (delay->getFeedbackKnob().slider.getValue() - 20.0) < 0.06
                        && std::abs (rMix->slider.getValue() - 25.0) < 0.06 && std::abs (reverb->getLengthKnob().slider.getValue() - 3.27) < 0.006
                        && reverb->getHQPill().getToggleState();
        check (ok, "fresh rack shows the owner's defaults: Delay on (sync 1/4, mix 10 %, feedback 20 %), Reverb on (mix 25 %, 3.27 s, HQ), "
                   "Reverse and Reverse Reverb off",
               delay != nullptr && reverb != nullptr && dMix != nullptr && rMix != nullptr
                   ? "delay " + delay->getDivisionKnob().slider.getTextFromValue (delay->getDivisionKnob().slider.getValue()) + ", mix "
                         + juce::String (dMix->slider.getValue(), 1) + "; reverb mix " + juce::String (rMix->slider.getValue(), 1) + ", "
                         + juce::String (reverb->getLengthKnob().slider.getValue(), 2) + " s"
                   : juce::String ("modules missing"));
    }

    // Power switches both ways, Mix sliders both ways, dimmed when off but still usable.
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
        if (power != nullptr) power->triggerClick();   // a click switches the parameter
        pumpMessages (30);
        rack.refresh();
        ok &= param (p, powerIdOf (id)) >= 0.5f && m.isOn() && mix != nullptr && std::abs (mix->getAlpha() - 1.0f) < 1.0e-3f;
        powerBound &= ok;
        if (! ok) detail.add (id);
        if (mix != nullptr)
        {
            mix->slider.setValue (37.0, juce::sendNotificationSync);
            const bool toParam = std::abs (param (p, mixIdOf (id)) - 37.0f) < 0.06f;
            setParam (p, mixIdOf (id), 64.0f);
            pumpMessages (30);
            mixBound &= toParam && std::abs (mix->slider.getValue() - 64.0) < 0.06 && mix->getParameterId() == mixIdOf (id) && mix->getValueText().contains ("64");
        }
        else mixBound = false;
        setParam (p, powerIdOf (id), before);
    }
    check (powerBound, "each module's power switch follows its parameter and switches it (both ways)", detail.joinIntoString (", "));
    check (mixBound, "each module's vertical Mix slider is bound both ways, its value printed");
    check (dimOk, "a module switched off is dimmed to 0.45 and stays usable");

    // Delay: Time knob <-> Division knob with Sync, the SYNC pill bound; Reverb: HQ pill bound.
    {
        auto* delay = dynamic_cast<DelayModule*> (rack.findModule ("delay"));
        auto* reverb = dynamic_cast<ReverbModule*> (rack.findModule ("reverb"));
        setParam (p, params::id::dlySync, 1.0f);
        pumpMessages (30);
        rack.refresh();
        const bool synced = delay != nullptr && delay->getDivisionKnob().isVisible() && ! delay->getTimeKnob().isVisible() && delay->getSyncPill().getToggleState();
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
               "Delay: SYNC pill shows the division knob, free time shows ms (real-ms readout); Reverb: HQ pill bound", delay->getReadout());
    }

    // Reset module: the module's own parameters back to their defaults (host gestures), nothing else touched.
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
               "Reset module: Delay back to its defaults (on, mix 10 %, feedback 20 %) as gestures, the reverb untouched",
               juce::String (delay->getParameterIds().size()) + " parameters");
        rack.findModule ("reverb")->resetToDefaults();
        bool ownDefaults = true;
        for (auto* id : params::effectIds) ownDefaults &= std::abs (p.apvts.getParameter (id)->getValue() - p.apvts.getParameter (id)->getDefaultValue()) < 1.0e-4f;
        check (ownDefaults && param (p, params::id::revOn) >= 0.5f && param (p, params::id::dlyOn) >= 0.5f,
               "after Reset module, Delay and Reverb are both on at the owner's defaults");
        bool rfx = true;
        auto* rev = rack.findModule ("tempoReverse");
        setParam (p, params::id::rfxDivision, 6.0f);
        setParam (p, params::id::rfxAlign, 1.0f);
        rev->resetToDefaults();
        for (auto& id : rev->getParameterIds()) rfx &= id.startsWith ("rfx") && std::abs (p.apvts.getParameter (id)->getValue() - p.apvts.getParameter (id)->getDefaultValue()) < 1.0e-4f;
        check (rfx && rev->getParameterIds().size() == 10 && rack.findModule ("reverseReverb")->getParameterIds().size() == 8,
               "Reset module on Reverse resets the 10 rfx parameters (Reverse Reverb: its 8 rrv parameters)");
    }

    // Tail dot: lit while the delay (on by default) still rings after a note.
    {
        render (p, { { 0, juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110) }, { 4800, juce::MidiMessage::noteOff (1, 60) } }, 24000);
        rack.refresh();
        const bool lit = p.isDelayRunning() && rack.findModule ("delay")->isTailLit();
        check (lit, "the delay's header dot glows while its tail rings (real engine state)");
        render (p, { { 0, juce::MidiMessage::allSoundOff (1) } }, 1024);
    }

    // Required tooltips (exact text of the contract).
    {
        const juce::String revTip = "Reverses the previous segment: what you play comes back reversed one segment later (no latency added). Grid Align (Reverse page) "
                                    "makes the host compensate so it lands on its own segment, at the cost of one segment of latency.";
        const juce::String rrvTip = "A real reverse reverb: a swell rises after each note and stops. A swell before the note would need the future: use Sample Reverse "
                                    "for a swell into the note.";
        check (rack.findModule ("tempoReverse")->getTooltip() == revTip && rack.findModule ("reverseReverb")->getTooltip() == rrvTip
                   && ed.getReversePage().getTempoSection().getTooltip() == revTip && ed.getReversePage().getReverbSection().getTooltip() == rrvTip,
               "D10: honest tooltips on the Reverse and Reverse Reverb modules and sections (required texts)");
    }
}

void testDivisionGrid (SwellKeysProcessor& p, SwellKeysEditor& ed)
{
    section ("Reverse UI D4: the Reverse module's division grid and switches");
    auto* rev = dynamic_cast<TempoReverseModule*> (ed.getFxRack().findModule ("tempoReverse"));
    if (rev == nullptr) { check (false, "Reverse module"); return; }
    auto& grid = rev->getDivisionGrid();
    juce::StringArray labels;
    for (int i = 0; i < grid.getNumCells(); ++i) labels.add (grid.getCell (i).label);
    check (labels == juce::StringArray { "1/16", "1/8", "1/4", "1/2", "1 Bar", "Free" }, "3 x 2 grid: 1/16 1/8 1/4 / 1/2 1 Bar Free", labels.joinIntoString (" "));
    bool cellsMatch = true;
    for (int i = 0; i < grid.getNumCells(); ++i)
        cellsMatch &= juce::String (reverse::kFxDivisions[(size_t) grid.getCell (i).index].name) == grid.getCell (i).label;
    check (cellsMatch, "each cell maps to its rfxDivision choice (names from ReverseTypes)");
    check (grid.getLitCell() == labels.indexOf ("1/4") && (int) param (p, params::id::rfxDivision) == reverse::kFxDivisionDefault, "default 1/4 lit");

    GestureCounter gc (*p.apvts.getParameter (params::id::rfxDivision));
    grid.clickCell (labels.indexOf ("1/8"));
    pumpMessages (30);
    check ((int) param (p, params::id::rfxDivision) == 2 && grid.getLitCell() == labels.indexOf ("1/8") && gc.begins == 1 && gc.ends == 1,
           "clicking 1/8 sets rfxDivision to the 1/8 index (2) as one gesture", juce::String (param (p, params::id::rfxDivision)));
    setParam (p, params::id::rfxDivision, 6.0f);   // 2 Bars, from the Reverse page or automation
    pumpMessages (30);
    rev->refresh();
    check (grid.getLitCell() == -1 && rev->getReadout().startsWith ("2 Bars"), "2 Bars (automation): no cell lit, the readout says it", rev->getReadout());
    setParam (p, params::id::rfxDivision, (float) reverse::kFxDivisionFree);
    setParam (p, params::id::rfxFreeMs, 750.0f);
    pumpMessages (30);
    rev->refresh();
    check (grid.getLitCell() == labels.indexOf ("Free") && rev->getReadout().contains ("750 ms"), "Free lit, readout from the free length", rev->getReadout());
    setParam (p, params::id::rfxDivision, 3.0f);
    pumpMessages (30);
    rev->refresh();
    check (rev->getReadout().contains ("1/4") && rev->getReadout().contains ("500 ms"), "1/4 at 120 BPM reads 500 ms", rev->getReadout());

    bool switches = true;
    for (auto* sw : { &rev->getContinuousSwitch(), &rev->getFadeInSwitch() })
    {
        const char* id = sw == &rev->getContinuousSwitch() ? params::id::rfxContinuous : params::id::rfxFadeIn;
        const bool def = param (p, id) >= 0.5f;
        setParam (p, id, def ? 0.0f : 1.0f);
        pumpMessages (30);
        switches &= sw->getToggleState() != def;
        sw->button.triggerClick();
        pumpMessages (30);
        switches &= (param (p, id) >= 0.5f) == def && sw->getToggleState() == def && sw->getParameterId() == id;
    }
    check (switches, "Continuous and Fade In switches bound both ways (defaults: Continuous off, Fade In on)");
    setParam (p, params::id::rfxAlign, 1.0f);
    pumpMessages (30);
    rev->refresh();
    const bool badge = rev->headerFits();
    const int spare = rev->headerSlack();
    setParam (p, params::id::rfxAlign, 0.0f);
    check (badge, "ALIGN badge in the Reverse header when Grid Align is on (fits the header)", juce::String (spare) + " px spare");
    resetReverse (p);
    pumpMessages (30);
}

void testScrolling (SwellKeysEditor& ed)
{
    section ("Reverse UI D3: phase 6 growth: the rack scrolls when modules no longer fit");
    auto& rack = ed.getFxRack();
    const auto before = rack.getModule (3)->getBounds();
    rack.addModule (std::make_unique<DummyModule> (220), 50);
    rack.refresh();
    auto* dummy = rack.findModule ("testDummy");
    check (rack.getNumModules() == 5 && rack.getModuleIds()[4] == "testDummy" && rack.isOverflowing() && rack.areDotsShown()
               && rack.isChevronShown (true) && ! rack.isChevronShown (false),
           "a 5th module (test dummy, chain position 50) overflows: right chevron and dots appear",
           "content " + juce::String (rack.getMaxScroll() + rack.getWidth()) + " px in " + juce::String (rack.getWidth()));
    check (rack.getStripArea().getHeight() == rack.getHeight() - FxRack::kDotsHeight && dummy->getHeight() == rack.getStripArea().getHeight(),
           "the dots sit under the strip");
    rack.setScrollOffset (rack.getMaxScroll());
    const auto strip = rack.getStripArea();
    check (strip.contains (dummy->getBounds()) && ! rack.isChevronShown (true) && rack.isChevronShown (false),
           "scrolled to the end: the last module is whole, left chevron shown", dummy->getBounds().toString());
    rack.stepModule (-1);
    auto snapped = [&]
    {
        for (int i = 0; i < rack.getNumModules(); ++i)
            if (std::abs (rack.getModule (i)->getX() - strip.getX()) <= 1) return i;
        return -1;
    };
    waitUntil ([&] { return rack.getScrollOffset() < rack.getMaxScroll() && snapped() > 0; }, 1500);
    check (snapped() > 0 && rack.getScrollOffset() < rack.getMaxScroll(), "a chevron click snaps the previous module to the left edge (animated)",
           "offset " + juce::String (rack.getScrollOffset()) + ", module " + juce::String (snapped()) + " at the left edge");
    juce::MouseWheelDetails wheel { 0.0f, 0.5f, false, false, false };
    const int o1 = rack.getScrollOffset();
    rack.mouseWheelMove (mouseAt (rack, { 300.0f, 100.0f }, { 300.0f, 100.0f }, false), wheel);
    check (rack.getScrollOffset() < o1, "the mouse wheel scrolls the strip");
    rack.removeModule ("testDummy");
    check (rack.getNumModules() == 4 && ! rack.isOverflowing() && ! rack.areDotsShown() && ! rack.isChevronShown (true) && ! rack.isChevronShown (false)
               && rack.getScrollOffset() == 0 && rack.getModule (3)->getBounds() == before,
           "without overflow: no chevrons, no dots, the layout as before");
}

void testModuleEditor (SwellKeysProcessor& p, SwellKeysEditor& ed)
{
    section ("Reverse UI D5: detail editors and expand targets");
    auto& rack = ed.getFxRack();
    auto& me = ed.getModuleEditor();
    rack.findModule ("delay")->expand();
    juce::StringArray dly;
    for (auto* id : params::effectIds) if (juce::String (id).startsWith ("dly")) dly.add (id);
    auto* panel = me.getPanel();
    bool all = panel != nullptr && me.isOpen() && me.getModuleId() == "delay";
    for (auto& id : dly) all &= panel != nullptr && panel->getBoundParameterIds().contains (id);
    check (all && dly.size() == 10 && me.getBounds() == juce::Rectangle<int> (336, 126, 738, 454),
           "Delay header -> detail editor over the centre column with all 10 delay parameters", me.getBounds().toString());
    // Its controls are live: a parameter change shows in the editor's knob.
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
    check (a.ok(), "detail editor layout: inside, no overlap, targets >= 22 px, texts fit", a.summary());
    me.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    check (! me.isOpen() && ! me.isVisible() && rack.isVisible(), "Esc closes it");
    ed.openModuleEditor ("reverb");
    juce::StringArray rev;
    for (auto* id : params::effectIds) if (juce::String (id).startsWith ("rev")) rev.add (id);
    bool allRev = me.isOpen() && me.getPanel() != nullptr && me.getPanel()->getEffect() == EffectsPanel::Effect::reverb;
    for (auto& id : rev) allRev &= me.getPanel() != nullptr && me.getPanel()->getBoundParameterIds().contains (id);
    check (allRev && rev.size() == 10, "Reverb -> its detail editor with all 10 reverb parameters (algorithm, size, damping, width...)");
    ed.openModuleEditor ("reverb");
    check (! me.isOpen(), "a second click closes it");
    rack.findModule ("reverb")->expand();
    check (me.isOpen(), "the module's name / chevron opens it");
    ed.showPage (SwellKeysEditor::Page::reverse);
    check (! me.isOpen(), "switching to the Reverse page closes the detail editor");
    ed.showPage (SwellKeysEditor::Page::instrument);

    rack.findModule ("tempoReverse")->expand();
    check (ed.getPage() == SwellKeysEditor::Page::reverse && ed.getReversePage().getHighlighted() == ReversePage::Section::tempo,
           "Reverse header -> Reverse page with section B highlighted");
    ed.showPage (SwellKeysEditor::Page::instrument);
    rack.findModule ("reverseReverb")->expand();
    check (ed.getPage() == SwellKeysEditor::Page::reverse && ed.getReversePage().getHighlighted() == ReversePage::Section::reverb,
           "Reverse Reverb header -> Reverse page with section C highlighted");
    ed.showPage (SwellKeysEditor::Page::instrument);
}

void testPages (SwellKeysProcessor& p, SwellKeysEditor& ed)
{
    section ("Reverse UI D6 / D7: page tabs and the quick Reverse access");
    auto& tabs = ed.getPageTabs();
    check (tabs.getTabNames() == juce::StringArray { "Instrument", "Reverse" } && ed.getPage() == SwellKeysEditor::Page::instrument,
           "tabs are exactly Instrument | Reverse, a new editor opens on Instrument", tabs.getTabNames().joinIntoString (" | "));
    check (tabs.getBounds() == juce::Rectangle<int> (336, 86, 1084, 32) && tabs.getTabBounds (0).getWidth() == 120 && tabs.getTabBounds (0).getHeight() == 28,
           "tabs row at y 86-118, pills 120 x 28", tabs.getBounds().toString());
    const auto browser = ed.getBrowser().getBounds();
    juce::Rectangle<int> keyboard;
    auto* content = ed.getBrowser().getParentComponent();
    for (auto* c : content->getChildren())
        if (dynamic_cast<juce::MidiKeyboardComponent*> (c) != nullptr) keyboard = c->getBounds();
    tabs.onTabClicked (1);
    auto& page = ed.getReversePage();
    juce::Rectangle<int> keyboard2;
    for (auto* c : content->getChildren())
        if (dynamic_cast<juce::MidiKeyboardComponent*> (c) != nullptr) keyboard2 = c->getBounds();
    check (ed.getPage() == SwellKeysEditor::Page::reverse && page.isVisible() && ! ed.getFxRack().isVisible() && tabs.getCurrentTab() == 1
               && page.getBounds() == juce::Rectangle<int> (336, 126, 1084, 454) && ! ed.getPlaybackModeControl().isVisible(),
           "Reverse tab: the Reverse page covers the centre and right columns", page.getBounds().toString());
    check (ed.getBrowser().getBounds() == browser && ed.getBrowser().isVisible() && keyboard == keyboard2 && ! keyboard.isEmpty(),
           "switching pages never moves or hides the browser or the keyboard", browser.toString() + " / " + keyboard.toString());
    tabs.onTabClicked (0);
    check (ed.getPage() == SwellKeysEditor::Page::instrument && ! page.isVisible() && ed.getFxRack().isVisible() && ed.getBrowser().getBounds() == browser,
           "back to Instrument");

    // Banner: Forward | Reverse | Ping-Pong bound to rvsMode, and the button to the Reverse page.
    auto& seg = ed.getPlaybackModeControl();
    const auto pill = ed.getPlaybackPillArea();
    check (seg.getNumSegments() == 3 && seg.getSegmentBounds (0).getWidth() >= 76 && seg.getHeight() == 28 && pill.contains (seg.getBounds())
               && ed.getBannerArea().contains (pill) && pill.getRight() == ed.getBannerArea().getRight() - 14 && pill.getY() == ed.getBannerArea().getY() + 14
               && ed.getBannerArea() == juce::Rectangle<int> (336, 126, 738, 200),
           "quick access: a pill at the banner's top right (14 px inset), 3 segments of 76 x 28", pill.toString());
    GestureCounter gc (*p.apvts.getParameter (params::id::rvsMode));
    seg.clickSegment (1);
    pumpMessages (30);
    check ((int) param (p, params::id::rvsMode) == 1 && seg.getSelectedIndex() == 1 && gc.begins == 1 && gc.ends == 1, "clicking Reverse sets rvsMode (one gesture)");
    setParam (p, params::id::rvsMode, 2.0f);
    pumpMessages (40);
    check (seg.getSelectedIndex() == 2, "the banner control follows automation (Ping-Pong)");
    ed.getOpenReverseButton().triggerClick();
    pumpMessages (20);
    check (ed.getPage() == SwellKeysEditor::Page::reverse && ed.getReversePage().getHighlighted() == ReversePage::Section::sample,
           "the banner's button opens the Reverse page (section A highlighted)");
    ed.showPage (SwellKeysEditor::Page::instrument);
    resetReverse (p);
    pumpMessages (40);
    check (seg.getSelectedIndex() == 0, "back to Forward");
}

void testReversePage (SwellKeysProcessor& p, SwellKeysEditor& ed, const juce::String& what)
{
    section ("Reverse UI D8 / D9 / D10: the Reverse page (" + what + ")");
    ed.showPage (SwellKeysEditor::Page::reverse);
    auto& page = ed.getReversePage();
    page.refresh();
    juce::StringArray titles;
    for (auto* s : page.getSections()) titles.add (s->getTitle());
    check (titles == juce::StringArray { "SAMPLE REVERSE", "TEMPO REVERSE", "REVERSE REVERB" }, "three titled sections A, B, C", titles.joinIntoString (", "));
    check (page.getWaveform().getBounds() == juce::Rectangle<int> (0, 0, 1084, 150) && page.getSampleSection().getWidth() == 404
               && page.getTempoSection().getWidth() == 344 && page.getReverbSection().getWidth() == 312 && page.getReverbSection().getBottom() == 454,
           "waveform card 1084 x 150, sections 404 / 344 / 312 wide, 294 high");

    // Sample section: the mode control is bound; Forward greys the reverse-only controls.
    auto& a = page.getSampleSection();
    page.refresh();
    const bool greyedForward = ! a.start.isEnabled() && ! a.end.isEnabled() && ! a.length.isEnabled() && ! a.mix.isEnabled() && a.mode.isEnabled();
    a.mode.clickSegment (1);
    pumpMessages (30);
    page.refresh();
    const bool activeReverse = (int) param (p, params::id::rvsMode) == 1 && a.start.isEnabled() && a.mix.isEnabled() && ! a.crossfade.isEnabled();
    setParam (p, params::id::rvsLoop, 1.0f);
    pumpMessages (30);
    page.refresh();
    const bool xfadeLoop = a.crossfade.isEnabled();
    setParam (p, params::id::rvsMode, 2.0f);
    pumpMessages (30);
    page.refresh();
    const bool xfadePing = ! a.crossfade.isEnabled();
    setParam (p, params::id::rvsSync, 1.0f);
    pumpMessages (30);
    page.refresh();
    const bool syncKnob = a.division.isVisible() && ! a.length.isVisible();
    check (greyedForward && activeReverse && xfadeLoop && xfadePing && syncKnob,
           "Sample Reverse: Forward greys Start/End/Length/Mix, Crossfade only for Reverse + Loop, Sync shows the Division knob");

    // Regression: Fade Out has no effect with Loop on (the voice never ends a pass there): it is greyed then.
    {
        auto fadeOutEnabled = [&] (float mode, bool loop)
        {
            setParam (p, params::id::rvsMode, mode);
            setParam (p, params::id::rvsLoop, loop ? 1.0f : 0.0f);
            pumpMessages (30);
            page.refresh();
            return a.fadeOut.isEnabled();
        };
        const bool revNoLoop = fadeOutEnabled (1.0f, false), revLoop = fadeOutEnabled (1.0f, true);
        const bool pingNoLoop = fadeOutEnabled (2.0f, false), pingLoop = fadeOutEnabled (2.0f, true);
        const bool fwd = fadeOutEnabled (0.0f, false);
        check (revNoLoop && ! revLoop && pingNoLoop && ! pingLoop && ! fwd,
               "Sample Reverse: Fade Out greyed with Loop on (Reverse and Ping-Pong) and in Forward, live otherwise",
               juce::String ("Reverse ") + (revNoLoop ? "on" : "off") + "/" + (revLoop ? "on" : "off") + ", Ping-Pong " + (pingNoLoop ? "on" : "off") + "/"
                   + (pingLoop ? "on" : "off"));
    }
    resetReverse (p);
    setParam (p, params::id::rvsMode, 1.0f);
    pumpMessages (30);
    page.refresh();

    // Waveform: the display key's sample, peaks cached, overlays from the engine maths.
    auto& wv = page.getWaveform();
    const auto& o = wv.getOverlay();
    auto inst = p.getLoadedInstrument();
    check (o.hasSample && inst != nullptr && o.displayKey == p.getDisplayKey(), "the waveform shows the display key's sample", wv.getTitleText());
    const int computed = wv.getPeakComputations();
    for (int i = 0; i < 10; ++i)
    {
        page.refresh();
        page.createComponentSnapshot (page.getLocalBounds(), true, 1.0f);
    }
    check (wv.getPeakComputations() == computed && computed > 0, "peaks cached: unchanged over 10 repaints", juce::String (computed) + " computation(s)");

    // Regression: the hidden page holds no instrument (it would keep a dropped, possibly reverse-resident, instrument
    // in RAM until the page is shown again); shown again, it reads it back.
    if (inst != nullptr)
    {
        const bool heldWhenShown = wv.getHeldInstrument() == inst.get();
        const int refsShown = inst->getReferenceCount();
        ed.showPage (SwellKeysEditor::Page::instrument);
        const bool pageHidden = ! page.isVisible();
        const bool released = wv.getHeldInstrument() == nullptr && ! wv.getOverlay().hasSample;
        const int refsHidden = inst->getReferenceCount();
        ed.showPage (SwellKeysEditor::Page::reverse);
        page.refresh();
        const bool back = wv.getHeldInstrument() == inst.get() && wv.getOverlay().hasSample && wv.getOverlay().displayKey == p.getDisplayKey();
        check (heldWhenShown && pageHidden && released && refsHidden == refsShown - 1 && back,
               "hidden Reverse page releases the instrument (one reference fewer) and reads it again when shown",
               "references " + juce::String (refsShown) + " shown -> " + juce::String (refsHidden) + " hidden");
    }
    if (inst != nullptr && o.hasSample)
    {
        const auto& s = inst->samples[(size_t) o.sampleIndex];
        int cand[KeyMap::kMaxCandidates] = {};
        const int n = inst->keyMap.find (inst->zones, o.displayKey, 100, false, cand);
        const auto& zone = inst->zones[(size_t) (n > 0 ? cand[0] : 0)];
        const double rate = p.getCurrentSampleRate();
        auto checkMarkers = [&] (const juce::String& label)
        {
            page.refresh();
            const auto prm = p.currentSampleReverseParams();
            const double inc = reverse::playbackIncrement (s, zone, o.displayKey, 0.0f, rate);
            const auto seg = reverse::computeSegment (s, prm, inc, rate);
            double lo = (double) s.startFrame, hi;
            if (seg.valid) { lo = (double) seg.windowLo; hi = (double) seg.windowHi; }
            else
            {
                const auto useful = s.usefulEndFrame > s.startFrame + 64 ? s.usefulEndFrame : s.endFrame;
                hi = (double) juce::jmin (useful, s.isStreamed() ? s.numFrames - 3 : s.endFrame);
            }
            const double startF = lo + prm.startPct * 0.01 * (hi - lo);
            const double endF = lo + juce::jmin (100.0f, juce::jmax (prm.endPct, prm.startPct + 5.0f)) * 0.01 * (hi - lo);
            const float wx = (float) wv.getWaveArea().getX(), ww = (float) wv.getWaveArea().getWidth();
            auto px = [&] (double f) { return wx + ww * (float) (f / (double) s.endFrame); };
            bool ok = n > 0 && std::abs (wv.frameToX (o.startMarker) - px (startF)) <= 1.0f && std::abs (wv.frameToX (o.endMarker) - px (endF)) <= 1.0f
                      && std::abs ((float) wv.getHandleBounds (false).getCentreX() - px (startF)) <= 1.0f
                      && std::abs ((float) wv.getHandleBounds (true).getCentreX() - px (endF)) <= 1.0f && o.segment.valid == seg.valid;
            if (seg.valid)
                ok &= std::abs (wv.frameToX (o.segment.segLo) - px (seg.segLo)) <= 1.0f && std::abs (wv.frameToX (o.segment.segHi) - px (seg.segHi)) <= 1.0f;
            check (ok, "overlay x = engine frames mapped to pixels (+-1 px): " + label,
                   (seg.valid ? juce::String ("reverse segment ") + juce::String (seg.segLo, 0) + " - " + juce::String (seg.segHi, 0)
                              : juce::String ("no segment from computeSegment yet (stub): forward window ")) + " start x "
                       + juce::String (px (startF), 1) + ", end x " + juce::String (px (endF), 1));
        };
        checkMarkers ("defaults");
        setParam (p, params::id::rvsStart, 20.0f);
        setParam (p, params::id::rvsEnd, 80.0f);
        checkMarkers ("Start 20 %, End 80 %");
        setParam (p, params::id::rvsEnd, 22.0f);
        page.refresh();
        check (wv.getOverlay().endTooClose, "End closer than 5 % to Start is flagged (drawn red, the engine uses Start + 5 %)");
        checkMarkers ("End 22 % -> Start + 5 %");
        setParam (p, params::id::rvsEnd, 80.0f);
        page.refresh();
        // Dragging the Start handle sets rvsStart, as one host gesture.
        {
            GestureCounter gc (*p.apvts.getParameter (params::id::rvsStart));
            const auto h = wv.getHandleBounds (false).getCentre().toFloat();
            const juce::Point<float> to (wv.frameToX (o.windowLo + 0.40 * (o.windowHi - o.windowLo)), h.y);
            wv.mouseDown (mouseAt (wv, h, h, false));
            wv.mouseDrag (mouseAt (wv, to, h, true));
            wv.mouseUp (mouseAt (wv, to, h, true));
            check (std::abs (param (p, params::id::rvsStart) - 40.0f) < 0.6f && gc.begins == 1 && gc.ends == 1 && wv.getHandleBounds (false).getWidth() >= 22,
                   "dragging the Start handle sets rvsStart (one gesture, 24 px hit area)", juce::String (param (p, params::id::rvsStart), 1) + " %");
        }
        check (wv.getTitleText().contains (inst->samples[(size_t) o.sampleIndex].relativePath.fromLastOccurrenceOf ("/", false, false)),
               "header: note, file name and duration", wv.getTitleText());
        resetReverse (p);
        setParam (p, params::id::rvsMode, 1.0f);
        pumpMessages (30);
    }

    // D9: tempo readout follows the host.
    {
        FixedPlayHead ph;
        ph.bpm = 97.0;
        ph.num = 3;
        p.setPlayHead (&ph);
        render (p, {}, 512);
        page.refresh();
        const auto t97 = wv.getTempoText();
        p.setPlayHead (nullptr);
        render (p, {}, 512);
        page.refresh();
        const auto tNone = wv.getTempoText();
        check (t97.startsWith ("97.0 BPM") && t97.contains ("3/4") && t97.contains ("host") && tNone == "120 BPM (no host tempo)",
               "tempo readout: host tempo after a block at 97 BPM, then the fallback without one", t97 + " / " + tNone);
    }

    // B section: latency line, Free Length only for Free; C section: Sync shows the Division knob.
    {
        auto& b = page.getTempoSection();
        page.refresh();
        const bool line0 = b.getLatencyText() == "No latency added: reversed audio is one segment late";
        const bool freeGreyed = ! b.freeLength.isEnabled();
        b.grid.clickCell (reverse::kFxDivisionFree);
        pumpMessages (30);
        page.refresh();
        const bool freeOn = b.freeLength.isEnabled() && (int) param (p, params::id::rfxDivision) == reverse::kFxDivisionFree;
        check (line0 && freeGreyed && freeOn && b.grid.getNumCells() == 9, "Tempo Reverse: all 9 divisions, Free Length only for Free, latency line",
               b.getLatencyText());
        setParam (p, params::id::rfxOn, 1.0f);
        setParam (p, params::id::rfxAlign, 1.0f);
        setParam (p, params::id::rfxDivision, 7.0f);   // 4 Bars at 120 BPM = 8 s
        pumpMessages (30);
        page.refresh();
        check (b.getLatencyText() == "Grid Align needs a segment of 4 s or less", "Grid Align with a segment over 4 s says why it is inactive", b.getLatencyText());
        auto& c = page.getReverbSection();
        setParam (p, params::id::rrvSync, 1.0f);
        pumpMessages (30);
        page.refresh();
        check (c.division.isVisible() && ! c.length.isVisible(), "Reverse Reverb: Sync shows the Division knob");
        resetReverse (p);
        setParam (p, params::id::rvsMode, 1.0f);
        pumpMessages (30);
        page.refresh();
    }

    // D2 on the page, D10 paint time.
    {
        Audit au;
        au.visit (page);
        check (au.ok(), "Reverse page layout: inside, no overlap, targets >= 22 px, texts fit", au.summary());
        std::vector<double> ms;
        for (int i = 0; i < 21; ++i)
        {
            page.repaint();
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            page.createComponentSnapshot (page.getLocalBounds(), true, 1.0f);
            ms.push_back (juce::Time::getMillisecondCounterHiRes() - t0);
        }
        std::sort (ms.begin(), ms.end());
        // The same with the peak layer redrawn each time (a handle drag): reported, and held to a looser bound.
        std::vector<double> cold;
        auto& wave = page.getWaveform();
        for (int i = 0; i < 11; ++i)
        {
            setParam (p, params::id::rvsMode, (float) ((i + 1) % 2));   // Forward <-> Reverse: the lit region changes, the layer is redrawn
            page.refresh();
            const int renders = wave.getPeakLayerRenders();
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            page.createComponentSnapshot (page.getLocalBounds(), true, 1.0f);
            cold.push_back (juce::Time::getMillisecondCounterHiRes() - t0);
            if (wave.getPeakLayerRenders() == renders) cold.back() = 1000.0;   // must have been redrawn
        }
        std::sort (cold.begin(), cold.end());
        check (cold[5] < 25.0, "Reverse page paint when the regions change (peak layer redrawn) below 25 ms", juce::String (cold[5], 2) + " ms median");
        if (ms[10] >= 8.0)
            for (auto* c : page.getChildren())
            {
                const auto t0 = juce::Time::getMillisecondCounterHiRes();
                c->createComponentSnapshot (c->getLocalBounds(), true, 1.0f);
                std::cout << "    paint " << c->getName() << " " << typeid (*c).name() << ": " << (juce::Time::getMillisecondCounterHiRes() - t0) << " ms" << std::endl;
            }
        check (ms[10] < 8.0, "Reverse page paint below 8 ms at 1x (median of 21 snapshots, steady state: cached peak layer)", juce::String (ms[10], 2) + " ms (max " + juce::String (ms.back(), 2) + " ms)");
    }
    resetReverse (p);
    ed.showPage (SwellKeysEditor::Page::instrument);
}

void testLayoutAudit (SwellKeysEditor& ed)
{
    section ("Reverse UI D2: layout at 1x, 0.6x and 1.5x");
    for (const double sz : { 1.0, 0.6, 1.5 })
    {
        ed.setSize (juce::roundToInt (SwellKeysEditor::designWidth * sz), juce::roundToInt (SwellKeysEditor::designHeight * sz));
        ed.refreshNow();
        auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, 1.0f);
        Audit rack;
        rack.visit (ed.getFxRack());
        bool modulesInside = true;
        for (int i = 0; i < ed.getFxRack().getNumModules(); ++i) modulesInside &= ed.getFxRack().getLocalBounds().contains (ed.getFxRack().getModule (i)->getBounds());
        const bool pillOk = ed.getPlaybackPillArea().contains (ed.getPlaybackModeControl().getBounds()) && ed.getPlaybackPillArea().contains (ed.getOpenReverseButton().getBounds())
                            && ! ed.getPlaybackModeControl().getBounds().intersects (ed.getOpenReverseButton().getBounds()) && ed.getPlaybackModeControl().textFits()
                            && ed.getOpenReverseButton().getWidth() >= 22 && ed.getOpenReverseButton().getHeight() >= 22;
        check (rack.ok() && modulesInside && pillOk && img.getWidth() == juce::roundToInt (SwellKeysEditor::designWidth * sz),
               "rack at " + juce::String (sz, 1) + "x: every control inside its module, modules inside the rack, no overlap, targets >= 22 px, texts fit",
               rack.summary());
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
        testDivisionGrid (p, *ed);
        testScrolling (*ed);
        testModuleEditor (p, *ed);
        testPages (p, *ed);
    }
    testLayoutAudit (*ed);
    testReversePage (p, *ed, what);
    p.editorBeingDeleted (ed);
    base.reset();
    check (true, "editor destroyed without crash (" + what + ")");
}
}

void runReversePageTests (const juce::File& libraryRoot, bool quick)
{
    juce::ignoreUnused (quick);
    auto base = testTempFolder().getChildFile ("swellkeys-reverse-page-tests");
    base.deleteRecursively();
    auto lib = base.getChildFile ("Library");
    const bool written = writeTone (lib.getChildFile ("Keys/Rev Tone/Rev Tone C4.wav"), 60, 3.0, 0.2)
                      && writeTone (lib.getChildFile ("Keys/Rev Tone/Rev Tone C5.wav"), 72, 3.0, 0.2);
    check (written, "synthetic library written (temporary folder)");
    const auto savedSupport = paths::supportFolder();
    paths::setSupportFolderOverride (base.getChildFile ("Support"));
    paths::setLibraryRootOverride (lib);
    {
        const juce::String id = "Keys/Rev Tone";
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 512);
        p.prepareToPlay (48000, 512);
        waitUntil ([&] { return p.getLibrary().hasScanned() && p.getCurrentPresetKey().isNotEmpty(); }, 30000);
        p.loadPreset ("inst:" + id, false);
        waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == id; }, 30000);
        check (p.getLoadedInstrumentId() == id, "synthetic instrument loaded");
        render (p, {}, 1024);
        runOn (p, "synthetic instrument", true);

        // Streamed instrument: the part not in RAM is shown as such.
        {
            auto& library = p.getLibrary();
            const auto saved = library.loadOptions();
            auto streamed = saved;
            streamed.streaming = StreamingMode::always;
            streamed.preloadFrames = 8192;
            library.setLoadOptions (streamed);
            p.selectInstrument ({});
            p.selectInstrument (id);
            waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == id && p.getLoadedInstrument() != nullptr; }, 10000);
            std::unique_ptr<juce::AudioProcessorEditor> base2 (p.createEditor());
            auto* ed = dynamic_cast<SwellKeysEditor*> (base2.get());
            ed->setSize (SwellKeysEditor::designWidth, SwellKeysEditor::designHeight);
            ed->showPage (SwellKeysEditor::Page::reverse);
            auto& wv = ed->getReversePage().getWaveform();
            wv.refresh();
            const auto& o = wv.getOverlay();
            const auto inst = p.getLoadedInstrument();
            const bool reverseResident = inst != nullptr && inst->reverseResidentSeconds > 0.0;
            check (o.hasSample && o.streamed && o.residentEnd < o.endFrame
                       && (reverseResident || wv.getStreamNote().startsWith ("Streamed: reverse uses the first")),
                   "streamed sample: the part not in RAM is hatched, with how much reverse can use", wv.getStreamNote());
            p.editorBeingDeleted (ed);
            base2.reset();
            library.setLoadOptions (saved);
            p.selectInstrument ({});
            p.selectInstrument (id);
            waitUntil ([&] { return ! p.isLoading() && p.getLoadedInstrumentId() == id; }, 10000);
        }
    }

    // The real library: layout and the Reverse page on a real instrument (read only).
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
