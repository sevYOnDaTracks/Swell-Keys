#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "Engine/VoiceManager/VoiceManager.h"
#include "Library/LibraryService.h"
#include "Parameters/Parameters.h"
#include "Licence/SwellLicence.h"

class SwellKeysProcessor : public juce::AudioProcessor, private juce::ChangeListener, private juce::AsyncUpdater
{
public:
    SwellKeysProcessor();
    ~SwellKeysProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Swell Keys"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override;
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- Instrument selection (message thread / any non-audio thread) ----
    void selectInstrument (const juce::String& instrumentId);
    void selectRelative (int delta);                  // previous / next in browser order, wraps around
    juce::String getSelectedInstrumentId() const;
    juce::String getLoadedInstrumentId() const;
    juce::String getLoadError() const;
    swellkeys::Instrument::Ptr getLoadedInstrument() const;   // for display only
    bool isLoading() const noexcept { return client->loading.load(); }
    float getLoadProgress() const noexcept { return client->progress.load(); }
    swellkeys::LibraryService& getLibrary() noexcept { return *library; }

    // ---- Real measurements for the UI ----
    int getActiveVoices() const noexcept { return activeVoices.load(); }
    // Peak since the last call (the UI meter consumes it, so a single reader is assumed).
    float takePeak (int channel) noexcept { return channel == 0 ? peakL.exchange (0.0f) : peakR.exchange (0.0f); }
    bool isSustainDown() const noexcept { return sustainDown.load(); }
    float getPitchBendSemis() const noexcept { return bendDisplay.load(); }
    double getCurrentSampleRate() const noexcept { return currentRate.load(); }
    int getCurrentBlockSize() const noexcept { return currentBlock.load(); }

    juce::AudioProcessorValueTreeState apvts;
    juce::MidiKeyboardState keyboardState;

    static constexpr int kStateFormatVersion = 1;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void handleAsyncUpdate() override;    // chooses the default instrument when none was selected or restored
    static swellkeys::Instrument* emptyMarker() noexcept { static char marker; return reinterpret_cast<swellkeys::Instrument*> (&marker); }
    void consumePendingInstrument() noexcept;
    void retireUnusedSlots() noexcept;
    void handleMidi (const juce::MidiMessage&) noexcept;
    void renderSegment (juce::AudioBuffer<float>&, int start, int num) noexcept;
    void updateSettings() noexcept;
    void deliver (swellkeys::Instrument::Ptr, const juce::String& id, const juce::String& error);

    juce::SharedResourcePointer<swellkeys::LibraryService> library;
    juce::SharedResourcePointer<swell::Licence> licence;
    std::shared_ptr<swellkeys::LibraryService::Client> client;

    // Instrument hand-off: the service thread publishes 'pending' (with one reference held); the audio thread
    // moves it into a slot. Slots are audio-thread only; an old slot is retired (sent back to the service thread,
    // which releases it) once no voice uses it, so an instrument is never freed on the audio thread.
    std::atomic<swellkeys::Instrument*> pending { nullptr };
    struct Slot { swellkeys::Instrument* instrument = nullptr; };
    std::array<Slot, 8> slots;
    int currentSlot = -1;

    swellkeys::VoiceManager voices;
    juce::SmoothedValue<float> bendSemis, fineSemis;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> masterGain { 1.0f };
    float bendTarget = 0.0f;
    bool wasUnlocked = true;
    juce::HeapBlock<float> scratch;   // stereo render buffer for mono outputs
    int scratchSize = 0;

    std::atomic<float>* pVolume = nullptr; std::atomic<float>* pAttack = nullptr; std::atomic<float>* pDecay = nullptr;
    std::atomic<float>* pSustain = nullptr; std::atomic<float>* pRelease = nullptr; std::atomic<float>* pCurve = nullptr;
    std::atomic<float>* pPoly = nullptr; std::atomic<float>* pTranspose = nullptr; std::atomic<float>* pFine = nullptr;
    std::atomic<float>* pBendRange = nullptr; std::atomic<float>* pVelSens = nullptr;

    std::atomic<int> activeVoices { 0 }, currentBlock { 0 };
    std::atomic<float> peakL { 0 }, peakR { 0 }, bendDisplay { 0 };
    std::atomic<double> currentRate { 0 };
    std::atomic<bool> sustainDown { false };

    mutable juce::CriticalSection uiLock;
    juce::String selectedId, loadedId, loadError;
    swellkeys::Instrument::Ptr loadedForDisplay;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SwellKeysProcessor)
};
