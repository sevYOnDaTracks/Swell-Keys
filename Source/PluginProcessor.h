#pragma once
#include <functional>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "Engine/VoiceManager/VoiceManager.h"
#include "Engine/Effects/EffectsChain.h"
#include "Engine/Effects/OutputLimiter.h"
#include "Library/LibraryService.h"
#include "Library/PresetManager/PresetManager.h"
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
    void selectInstrument (const juce::String& instrumentId);   // the instrument alone (parameters untouched)
    juce::String getSelectedInstrumentId() const;
    juce::String getLoadedInstrumentId() const;
    // Why the selected instrument does not play (empty while it loads or plays). An instrument missing from the
    // scanned libraries gives "Instrument not found: <id> - Relocate or import the library that contains it."
    juce::String getLoadError() const;
    swellkeys::Instrument::Ptr getLoadedInstrument() const;   // for display only
    bool isLoading() const noexcept { return client->loading.load(); }
    float getLoadProgress() const noexcept { return client->progress.load(); }
    swellkeys::LibraryService& getLibrary() noexcept { return *library; }

    // ---- Presets (message thread only) ----
    swellkeys::PresetManager& getPresets() noexcept { syncPresetModel(); return *presets; }
    // Loads a preset: selects its instrument and sets every parameter (preset value, or the default when the preset
    // does not store it), as host gestures. A preset whose instrument is missing still applies its parameters and
    // gives silence plus getLoadError(). False (see getPresetError()) when the preset cannot be read.
    bool loadPreset (const juce::String& key, bool addToRecents = true);
    void selectInstrumentPreset (const juce::String& instrumentId) { loadPreset ("inst:" + instrumentId); }
    juce::String getCurrentPresetKey() const;
    juce::String getCurrentPresetName() const;
    bool isPresetModified() const;          // a parameter differs from the values the preset applied
    void resetPreset();                     // re-applies those values
    // Saves the instrument + every parameter as a user preset. asNew = Save As; otherwise the current user preset is
    // overwritten (Save As when the current preset is not a user preset). Returns the key, or "" (getPresetError()).
    juce::String saveUserPreset (const juce::String& name, const juce::StringArray& tags, bool asNew);
    juce::String getPresetError() const;    // why the last loadPreset / saveUserPreset failed
    // A user preset was renamed in the browser: the current preset follows when it is that one.
    void presetRenamed (const juce::String& oldKey, const juce::String& newKey, const juce::String& newName);
    // Re-resolves the current preset against the preset manager: follows its file when user preset keys moved
    // (PresetManager::followKey; a deleted preset leaves no key, so Save becomes Save As) and takes its current
    // name (renamed elsewhere). Called on every preset manager change; message thread.
    void refreshCurrentPreset();

    // ---- Streaming statistics (any thread) ----
    const swellkeys::DiskStreamer& getStreamer() const noexcept { return voices.getStreamer(); }
    int getStreamingChannelsHeld() const noexcept { return voices.streamingChannelsHeld(); }

    // ---- Real measurements for the UI ----
    int getActiveVoices() const noexcept { return activeVoices.load(); }
    // Peak since the last call (the UI meter consumes it, so a single reader is assumed).
    float takePeak (int channel) noexcept { return channel == 0 ? peakL.exchange (0.0f) : peakR.exchange (0.0f); }
    bool isSustainDown() const noexcept { return sustainDown.load(); }
    // Look-ahead peak limiter at the very end of the output (Engine/Effects/OutputLimiter.h): samples it has reduced
    // since the processor was created, and its deepest reduction (dB, >= 0) since the last take. Switching it off is
    // for the tests only (comparisons): the output is then only delayed by the same latency.
    juce::int64 getLimitedSampleCount() const noexcept { return limitedSamples.load(); }
    float takeLimiterMaxReductionDb() noexcept { return juce::jmax (0.0f, -juce::Decibels::gainToDecibels (limiterMinGain.exchange (1.0f), -200.0f)); }
    void setOutputLimiterEnabled (bool on) noexcept { limiterEnabled = on; }
    float getPitchBendSemis() const noexcept { return bendDisplay.load(); }
    double getCurrentSampleRate() const noexcept { return currentRate.load(); }
    int getCurrentBlockSize() const noexcept { return currentBlock.load(); }

    // ---- Effects (any thread) ----
    // Host tempo seen by the last processed block (120 BPM when the host gives none).
    double getHostBpm() const noexcept { return hostBpm.load(); }
    // Delay time in ms the delay runs at: the Time parameter, or the synced division at the host tempo.
    double getDelayTimeMs() const noexcept;
    bool isReverbRunning() const noexcept { return reverbRunning.load(); }   // on, or its tail still ringing
    bool isDelayRunning() const noexcept  { return delayRunning.load(); }
    // The effect settings the audio thread uses for these parameter values (tests and tail estimate).
    swellkeys::fx::FxSettings currentFxSettings (double bpm) const noexcept;

    // ---- Reverse (phase 5; any thread unless stated) ----
    // Key the Reverse page draws: the last played key after transpose; if none yet, the middle of the loaded
    // instrument's sampled range (-1 without an instrument).
    int getDisplayKey() const;
    bool hasHostTempo() const noexcept { return hostHasTempo.load(); }        // the last block's host gave a tempo
    int getTimeSigNumerator() const noexcept { return timeSigNum.load(); }    // last block (4/4 when the host gives none)
    int getTimeSigDenominator() const noexcept { return timeSigDen.load(); }
    float getTempoReversePhase() const noexcept { return effects.tempoReverseEngine().segmentPhase(); }   // 0..1
    bool isTempoReverseRunning() const noexcept { return tempoReverseRunning.load(); }
    bool isReverseReverbRunning() const noexcept { return reverseReverbRunning.load(); }
    bool isReverseReverbReady() const noexcept { return effects.reverseReverbEngine().isImpulseReady(); }
    bool isReverseReverbImpulseBuilt() const noexcept { return effects.reverseReverbEngine().isLatestImpulseBuilt(); }   // tests
    // Latency the host is told (getLatencySamples): the output limiter's look-ahead + the Grid Align segment.
    int getGridAlignLatencySamples() const noexcept { return gridAlignLatency.load(); }    // Tempo Reverse Grid Align part (0 when off)
    int getOutputLimiterLatencySamples() const noexcept { return limiterLatency.load(); }   // limiter part (1.5 ms at most)
    int getReportedLatencySamples() const noexcept { return limiterLatency.load() + gridAlignLatency.load(); }
    // The Sample Reverse settings new notes get now (parameters + the last block's tempo and time signature).
    swellkeys::reverse::SampleReverseParams currentSampleReverseParams() const noexcept;
    // A reverse-resident version of the instrument was requested and has not been delivered yet.
    bool isReverseResidencyPending() const noexcept { return reverseResidencyPending.load(); }
    // Message thread (also run by the 10 Hz ReverseService timer): reports the Grid Align latency when it changed and
    // asks for the reverse-resident instrument when Sample Reverse needs it. Public for tests.
    void updateReverseServices();
    // Tests only (null otherwise): runs inside updateReverseServices between its check of the selected instrument and
    // its request, to exercise a concurrent selectInstrument at exactly that point.
    std::function<void()> testHookBeforeReverseRequest;

    juce::AudioProcessorValueTreeState apvts;
    juce::MidiKeyboardState keyboardState;

    static constexpr int kStateFormatVersion = 2;   // 2: preset key, name and applied values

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
    void readTransport() noexcept;                          // audio thread: play head -> transport, tempo atomics
    void updateReportedLatency (bool immediate);            // message thread (timer: false) / prepareToPlay (true)
    void reportLatency();                                   // setLatencySamples (limiter + Grid Align)
    bool wantsReverseResidency() const noexcept;
    void syncPresetModel();                                 // message thread: gives the current model to the presets
    using ParamValues = std::map<juce::String, float>;      // parameter id -> real value
    ParamValues currentValues() const;
    ParamValues defaultValues() const;
    void applyValues (const ParamValues&);                  // absent ids -> default, host gestures
    static juce::String valuesToJson (const ParamValues&);
    static ParamValues valuesFromJson (const juce::String&);

    juce::SharedResourcePointer<swellkeys::LibraryService> library;
    juce::SharedResourcePointer<swell::Licence> licence;
    juce::SharedResourcePointer<swellkeys::PresetManager> presets;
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
    struct FxParams
    {
        std::atomic<float>* revOn = nullptr; std::atomic<float>* revAlgo = nullptr; std::atomic<float>* revMix = nullptr;
        std::atomic<float>* revLength = nullptr; std::atomic<float>* revTone = nullptr; std::atomic<float>* revPredelay = nullptr;
        std::atomic<float>* revSize = nullptr; std::atomic<float>* revDamping = nullptr; std::atomic<float>* revWidth = nullptr;
        std::atomic<float>* revHQ = nullptr;
        std::atomic<float>* dlyOn = nullptr; std::atomic<float>* dlySync = nullptr; std::atomic<float>* dlyTimeMs = nullptr;
        std::atomic<float>* dlyDivision = nullptr; std::atomic<float>* dlyFeedback = nullptr; std::atomic<float>* dlyMix = nullptr;
        std::atomic<float>* dlyLowCut = nullptr; std::atomic<float>* dlyHighCut = nullptr; std::atomic<float>* dlyMode = nullptr;
        std::atomic<float>* dlyWidth = nullptr;
    } fxp;
    struct ReverseParams
    {
        std::atomic<float>* rvsMode = nullptr; std::atomic<float>* rvsStart = nullptr; std::atomic<float>* rvsEnd = nullptr;
        std::atomic<float>* rvsLength = nullptr; std::atomic<float>* rvsSync = nullptr; std::atomic<float>* rvsDivision = nullptr;
        std::atomic<float>* rvsFadeIn = nullptr; std::atomic<float>* rvsFadeOut = nullptr; std::atomic<float>* rvsLoop = nullptr;
        std::atomic<float>* rvsXfade = nullptr; std::atomic<float>* rvsMix = nullptr;
        std::atomic<float>* rfxOn = nullptr; std::atomic<float>* rfxDivision = nullptr; std::atomic<float>* rfxSync = nullptr;
        std::atomic<float>* rfxFreeMs = nullptr; std::atomic<float>* rfxContinuous = nullptr; std::atomic<float>* rfxFadeIn = nullptr;
        std::atomic<float>* rfxFadeOut = nullptr; std::atomic<float>* rfxXfade = nullptr; std::atomic<float>* rfxMix = nullptr;
        std::atomic<float>* rfxAlign = nullptr;
        std::atomic<float>* rrvOn = nullptr; std::atomic<float>* rrvMix = nullptr; std::atomic<float>* rrvLength = nullptr;
        std::atomic<float>* rrvSync = nullptr; std::atomic<float>* rrvDivision = nullptr; std::atomic<float>* rrvPredelay = nullptr;
        std::atomic<float>* rrvTone = nullptr; std::atomic<float>* rrvFade = nullptr;
    } rvp;
    swellkeys::fx::EffectsChain effects;
    swellkeys::fx::OutputLimiter outputLimiter;
    std::atomic<bool> limiterEnabled { true };
    std::atomic<juce::int64> limitedSamples { 0 };
    std::atomic<float> limiterMinGain { 1.0f };
    std::atomic<double> hostBpm { 120.0 };
    std::atomic<bool> reverbRunning { false }, delayRunning { false };
    // Reverse: transport of the current block (audio thread), what the UI and the message thread may read.
    swellkeys::fx::TransportInfo transport;
    std::array<int, swellkeys::fx::FxContext::kMaxNoteOns> noteOnOffsets {};
    std::atomic<bool> hostHasTempo { false }, tempoReverseRunning { false }, reverseReverbRunning { false };
    std::atomic<int> timeSigNum { 4 }, timeSigDen { 4 };
    std::atomic<int> gridAlignLatency { 0 };    // Grid Align part of the reported latency, read by the audio thread (dry delay)
    std::atomic<int> limiterLatency { 0 };      // output limiter part of the reported latency (its look-ahead at this rate)
    // Grid Align latency: the last real host tempo (blocks, or the saved state before the first block) and the tempo
    // the reported latency was computed from (hysteresis while playing, latched offline).
    std::atomic<bool> hostPlaying { false }, knownTempo { false }, appliedTempoKnown { false };
    std::atomic<double> knownBpm { 120.0 }, appliedBpm { 120.0 };
    std::atomic<int> knownNum { 4 }, knownDen { 4 }, appliedNum { 4 }, appliedDen { 4 };
    std::atomic<int> latencyDebounce { 0 }, steadyTicks { 0 };
    std::atomic<double> lastTickBpm { 0.0 };
    static constexpr int kLatencyDebounceTicks = 3;   // timer ticks (10 Hz) a tempo-only change past 1 % must last while playing
    static constexpr int kLatencySteadyTicks = 10;    // ticks the tempo must hold still for a change under 1 % (1 s)
    std::atomic<int> lastPlayedKey { -1 };      // note after transpose of the last note-on (Reverse page)
    std::atomic<bool> reverseResidencyPending { false };
    juce::String reverseRequestedFor;           // message thread: instrument id a reverse-resident version was asked for
    struct ReverseService : juce::Timer         // 10 Hz, message thread
    {
        explicit ReverseService (SwellKeysProcessor& p) : owner (p) {}
        void timerCallback() override { owner.updateReverseServices(); }
        SwellKeysProcessor& owner;
    };
    ReverseService reverseService { *this };

    std::atomic<int> activeVoices { 0 }, currentBlock { 0 };
    std::atomic<float> peakL { 0 }, peakR { 0 }, bendDisplay { 0 };
    std::atomic<double> currentRate { 0 };
    std::atomic<double> releaseTriggerTail { 0 };   // longest release-trigger sample of the delivered instrument (s)
    std::atomic<bool> sustainDown { false };

    mutable juce::CriticalSection uiLock;
    juce::String selectedId, loadedId, loadError;
    juce::String presetKey, presetName, presetError;
    ParamValues presetValues;          // what the current preset applied (isPresetModified / resetPreset)
    bool presetNameFromId = false;     // migrated v1 state restored before the scan: the name is the id for now
    // PresetManager::keyGeneration() when presetKey was last resolved (unknown after a restore: the file is used).
    static constexpr juce::uint64 kUnknownGeneration = ~(juce::uint64) 0;
    juce::uint64 presetKeyGeneration = kUnknownGeneration;
    juce::String presetFilePath;       // file of the current library / user preset (saved in the state)
    std::atomic<bool> stateRestored { false };   // a project / host state was restored: no first-run default
    swellkeys::Instrument::Ptr loadedForDisplay;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SwellKeysProcessor)
};
