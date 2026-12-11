// Swell Keys - host test: loads the built VST3 and AU like a DAW does.
// Usage: SwellKeysHostTest <path to Swell Keys.vst3> [<path to Swell Keys.component>]
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#if JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
#endif
// Lets queued JUCE messages (async updates, change broadcasts) run, without a modal loop.
static void pumpMessages (int ms)
{
   #if JUCE_MAC
    CFRunLoopRunInMode (kCFRunLoopDefaultMode, ms / 1000.0, false);
   #else
    juce::Thread::sleep (ms);
   #endif
}


static int passed = 0, failed = 0;
static void check (bool ok, const juce::String& what, const juce::String& detail = {})
{
    ok ? ++passed : ++failed;
    std::cout << (ok ? "  [ok]   " : "  [FAIL] ") << what << (detail.isNotEmpty() ? "  (" + detail + ")" : juce::String()) << std::endl;
}

static void testFormat (juce::AudioPluginFormat& format, const juce::String& path)
{
    std::cout << "\n== " << format.getName() << ": " << path << std::endl;
    juce::OwnedArray<juce::PluginDescription> found;
    format.findAllTypesForFile (found, path);
    check (found.size() == 1, "plug-in found", juce::String (found.size()) + " type(s)");
    if (found.isEmpty()) return;
    const auto& d = *found[0];
    check (d.isInstrument, "registered as an instrument (not an effect)", d.category);
    check (d.name == "Swell Keys" && d.manufacturerName == "Swell Audio", "name / manufacturer", d.name + " / " + d.manufacturerName);

    juce::String err;
    auto inst = format.createInstanceFromDescription (d, 48000, 256, err);
    check (inst != nullptr, "instance created", err);
    if (inst == nullptr) return;
    check (inst->acceptsMidi() && ! inst->producesMidi(), "accepts MIDI");
    check (inst->getTotalNumInputChannels() == 0 && inst->getTotalNumOutputChannels() == 2, "no audio input, stereo output",
           juce::String (inst->getTotalNumInputChannels()) + " in / " + juce::String (inst->getTotalNumOutputChannels()) + " out");
    const auto& params = inst->getParameters();
    check (params.size() >= 11, "automatable parameters exposed", juce::String (params.size()));

    for (double sr : { 44100.0, 96000.0 })
    {
        inst->setPlayConfigDetails (0, 2, sr, 256);
        inst->prepareToPlay (sr, 256);
        juce::AudioBuffer<float> buf (2, 256);
        bool finite = true;
        for (int b = 0; b < 200; ++b)
        {
            juce::MidiBuffer midi;
            if (b % 20 == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 48 + b / 20, (juce::uint8) 100), 3);
            if (b % 20 == 10) midi.addEvent (juce::MidiMessage::noteOff (1, 48 + b / 20), 9);
            inst->processBlock (buf, midi);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < 256; ++i) finite &= std::isfinite (buf.getSample (c, i));
        }
        const int latency = inst->getLatencySamples();
        inst->releaseResources();
        check (finite, "plays MIDI at " + juce::String (sr / 1000.0, 1) + " kHz without invalid samples");
        // The output limiter's look-ahead, reported through the format so the host compensates it: 1.5 ms rounded down.
        check (latency == (int) std::floor (0.0015 * sr) && latency > 0, "reports its latency to the host at " + juce::String (sr / 1000.0, 1) + " kHz",
               juce::String (latency) + " samples (" + juce::String (latency * 1000.0 / sr, 2) + " ms)");
    }

    juce::MemoryBlock state;
    params[1]->setValueNotifyingHost (0.42f);
    inst->getStateInformation (state);
    auto inst2 = format.createInstanceFromDescription (d, 48000, 256, err);
    inst2->setStateInformation (state.getData(), (int) state.getSize());
    check (std::abs (inst2->getParameters()[1]->getValue() - 0.42f) < 0.001f, "state round trip through the host format");

    if (inst->hasEditor())
    {
        std::unique_ptr<juce::AudioProcessorEditor> ed (inst->createEditorIfNeeded());
        check (ed != nullptr && ed->getWidth() > 600, "editor opens", ed ? juce::String (ed->getWidth()) + " x " + juce::String (ed->getHeight()) : juce::String());
        pumpMessages (300);
        if (ed) inst->editorBeingDeleted (ed.get());
    }
    inst2 = nullptr;
    inst = nullptr;
    pumpMessages (200);
    check (true, "instances closed without crash");
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc < 2) { std::cout << "usage: SwellKeysHostTest <vst3> [<component>]\n"; return 2; }
    juce::VST3PluginFormat vst3;
    testFormat (vst3, argv[1]);
   #if JUCE_MAC
    if (argc > 2)
    {
        juce::AudioUnitPluginFormat au;
        juce::OwnedArray<juce::PluginDescription> found;
        // AU are looked up by identifier once installed in ~/Library/Audio/Plug-Ins/Components.
        juce::String id;
        for (auto& f : au.searchPathsForPlugins ({}, false, false))
            if (f.contains ("Skys") && f.contains ("Swel")) id = f;
        if (id.isNotEmpty()) testFormat (au, id); else check (false, "AU registered with the system", "install the .component first");
    }
   #endif
    std::cout << "\n" << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
