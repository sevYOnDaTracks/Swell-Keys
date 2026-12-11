// Swell Keys - renders a short phrase on instruments of the library, to listen to the engine outside a DAW.
// Usage: SwellKeysRender <library folder> <output folder> [instrument id filter] [sample rate] [--reverse]
// --reverse (phase 5): each instrument is also rendered in Reverse, Ping-Pong, with Tempo Reverse FX (1/4, synced to a
// 120 BPM transport), with the Reverse Reverb and all together (files "<id> - <variant>.wav"), to listen to them.
#include "PluginProcessor.h"
#include "Utilities/AppPaths.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_extra/juce_gui_extra.h>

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


// A playing 120 BPM 4/4 transport whose position follows the rendered samples (Tempo Reverse FX syncs to it).
struct RenderPlayHead : juce::AudioPlayHead
{
    double ppq = 0.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm (120.0);
        info.setIsPlaying (true);
        info.setPpqPosition (ppq);
        info.setPpqPositionOfLastBarStart (std::floor (ppq / 4.0) * 4.0);
        info.setBarCount ((juce::int64) std::floor (ppq / 4.0));
        info.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 });
        return info;
    }
};

static void setParam (SwellKeysProcessor& p, const char* id, float realValue)
{
    if (auto* prm = p.apvts.getParameter (id)) prm->setValueNotifyingHost (prm->convertTo0to1 (realValue));
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc < 3) { std::cout << "usage: SwellKeysRender <library> <output folder> [filter] [rate] [--reverse]\n"; return 2; }
    bool reverseVariants = false;
    for (int i = 3; i < argc; ++i)
        if (juce::String (argv[i]) == "--reverse") { reverseVariants = true; for (int j = i; j + 1 < argc; ++j) argv[j] = argv[j + 1]; --argc; break; }
    swell::Licence::unlockForTesting();
    auto support = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("swellkeys-render-support");
    swellkeys::paths::setSupportFolderOverride (support);
    swellkeys::paths::setLibraryRootOverride (juce::File (argv[1]));
    juce::SharedResourcePointer<swellkeys::PresetManager> presets;   // never the user's own preset folder
    presets->setUserPresetFolderOverride (support.getChildFile ("User Presets"));
    const juce::File outDir (argv[2]);
    outDir.createDirectory();
    const juce::String filter = argc > 3 ? juce::String (argv[3]) : juce::String();
    const double sr = argc > 4 ? juce::String (argv[4]).getDoubleValue() : 48000.0;

    SwellKeysProcessor p;
    p.setPlayConfigDetails (0, 2, sr, 512);
    p.prepareToPlay (sr, 512);
    while (! p.getLibrary().hasScanned()) pumpMessages (20);
    auto model = p.getLibrary().model();

    // Phrase (seconds, note, velocity, length): chord progression with the pedal, a melody, low and high notes.
    struct N { double t; int note; int vel; double len; };
    std::vector<N> phrase;
    const int chords[4][4] = { { 48, 55, 60, 64 }, { 45, 52, 57, 60 }, { 41, 48, 53, 57 }, { 43, 50, 55, 59 } };
    for (int c = 0; c < 4; ++c) for (int k = 0; k < 4; ++k) phrase.push_back ({ c * 1.6 + k * 0.012, chords[c][k], 70 + 8 * k, 1.5 });
    const int mel[] = { 72, 74, 76, 79, 77, 76, 74, 72 };
    for (int i = 0; i < 8; ++i) phrase.push_back ({ 0.8 + i * 0.6, mel[i], 60 + (i * 9) % 50, 0.5 });
    phrase.push_back ({ 7.0, 24, 110, 2.0 });
    phrase.push_back ({ 7.0, 36, 100, 2.0 });
    phrase.push_back ({ 7.6, 96, 90, 1.0 });
    phrase.push_back ({ 8.0, 100, 80, 1.0 });
    const double length = 10.5;

    juce::WavAudioFormat wav;
    for (auto& inst : model->instruments)
    {
        if (filter.isNotEmpty() && ! inst.id.containsIgnoreCase (filter)) continue;
        p.selectInstrument (inst.id);
        while (p.isLoading() || p.getLoadedInstrumentId() != inst.id)
        {
            pumpMessages (20);
            if (p.getLoadError().isNotEmpty()) break;
        }
        struct Variant { const char* suffix; int mode; bool tempoFx, reverseReverb; };
        std::vector<Variant> variants { { "", 0, false, false } };
        if (reverseVariants)
            variants.insert (variants.end(), { { " - Reverse", 1, false, false }, { " - Ping-Pong", 2, false, false },
                                               { " - Tempo Reverse", 0, true, false }, { " - Reverse Reverb", 0, false, true },
                                               { " - Reverse + all", 1, true, true } });
        for (auto& v : variants)
        {
            RenderPlayHead head;
            p.setPlayHead (reverseVariants ? &head : nullptr);
            setParam (p, swellkeys::params::id::rvsMode, (float) v.mode);
            setParam (p, swellkeys::params::id::rfxOn, v.tempoFx ? 1.0f : 0.0f);
            setParam (p, swellkeys::params::id::rrvOn, v.reverseReverb ? 1.0f : 0.0f);
            const int total = (int) (length * sr);
            juce::AudioBuffer<float> out (2, total), block (2, 512);
            juce::MidiBuffer first; p.processBlock (block, first);
            for (int pos = 0; pos < total; pos += 512)
            {
                const int n = juce::jmin (512, total - pos);
                block.setSize (2, n, false, false, true);
                juce::MidiBuffer midi;
                auto at = [&] (double t) { return (int) std::round (t * sr); };
                if (pos == 0) midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 0);
                for (int c = 1; c < 5; ++c) if (at (c * 1.6 - 0.05) >= pos && at (c * 1.6 - 0.05) < pos + n)
                {
                    midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 0), at (c * 1.6 - 0.05) - pos);
                    if (c < 4) midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), at (c * 1.6 - 0.05) - pos + 1);
                }
                for (auto& e : phrase)
                {
                    if (at (e.t) >= pos && at (e.t) < pos + n) midi.addEvent (juce::MidiMessage::noteOn (1, e.note, (juce::uint8) e.vel), at (e.t) - pos);
                    if (at (e.t + e.len) >= pos && at (e.t + e.len) < pos + n) midi.addEvent (juce::MidiMessage::noteOff (1, e.note), at (e.t + e.len) - pos);
                }
                head.ppq = pos * 120.0 / (60.0 * sr);
                p.processBlock (block, midi);
                for (int c = 0; c < 2; ++c) out.copyFrom (c, pos, block, c, 0, n);
            }
            auto file = outDir.getChildFile (inst.id.replaceCharacter ('/', '-') + v.suffix + ".wav");
            file.deleteFile();
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
            auto w = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
            if (w == nullptr) { std::cout << "cannot write " << file.getFullPathName() << std::endl; p.setPlayHead (nullptr); continue; }
            w->writeFromAudioSampleBuffer (out, 0, total);
            std::cout << inst.id << v.suffix << "  peak " << juce::Decibels::gainToDecibels (out.getMagnitude (0, total)) << " dBFS  -> " << file.getFullPathName() << std::endl;
            juce::MidiBuffer off; off.addEvent (juce::MidiMessage::allSoundOff (1), 0); p.processBlock (block, off);
            // Let the tails ring out before the next variant.
            for (int k = 0; k < (int) (6.0 * sr / 512); ++k) { juce::MidiBuffer none; block.setSize (2, 512, false, false, true); p.processBlock (block, none); }
            p.setPlayHead (nullptr);
        }
    }
    // UI capture of the last instrument (scale 1 = 1440 x 810 design size, rendered at 2x for Retina).
    {
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        ed->setSize (1440, 810);
        pumpMessages (400);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
        auto png = outDir.getChildFile ("ui.png");
        png.deleteFile();
        juce::FileOutputStream os (png);
        juce::PNGImageFormat().writeImageToStream (img, os);
        std::cout << "UI capture -> " << png.getFullPathName() << std::endl;
        p.editorBeingDeleted (ed.get());
    }
    support.deleteRecursively();
    return 0;
}
