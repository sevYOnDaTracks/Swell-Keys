#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace swellkeys;

SwellKeysProcessor::SwellKeysProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "SwellKeys", params::createLayout())
{
    pVolume    = apvts.getRawParameterValue (params::id::masterVolume);
    pAttack    = apvts.getRawParameterValue (params::id::attack);
    pDecay     = apvts.getRawParameterValue (params::id::decay);
    pSustain   = apvts.getRawParameterValue (params::id::sustain);
    pRelease   = apvts.getRawParameterValue (params::id::release);
    pCurve     = apvts.getRawParameterValue (params::id::envCurve);
    pPoly      = apvts.getRawParameterValue (params::id::polyphony);
    pTranspose = apvts.getRawParameterValue (params::id::transpose);
    pFine      = apvts.getRawParameterValue (params::id::fineTune);
    pBendRange = apvts.getRawParameterValue (params::id::pitchBendRange);
    pVelSens   = apvts.getRawParameterValue (params::id::velocitySens);
    auto raw = [this] (const char* id) { auto* v = apvts.getRawParameterValue (id); jassert (v != nullptr); return v; };
    fxp.revOn = raw (params::id::revOn);           fxp.revAlgo = raw (params::id::revAlgo);     fxp.revMix = raw (params::id::revMix);
    fxp.revLength = raw (params::id::revLength);   fxp.revTone = raw (params::id::revTone);     fxp.revPredelay = raw (params::id::revPredelay);
    fxp.revSize = raw (params::id::revSize);       fxp.revDamping = raw (params::id::revDamping); fxp.revWidth = raw (params::id::revWidth);
    fxp.revHQ = raw (params::id::revHQ);
    fxp.dlyOn = raw (params::id::dlyOn);           fxp.dlySync = raw (params::id::dlySync);     fxp.dlyTimeMs = raw (params::id::dlyTimeMs);
    fxp.dlyDivision = raw (params::id::dlyDivision); fxp.dlyFeedback = raw (params::id::dlyFeedback); fxp.dlyMix = raw (params::id::dlyMix);
    fxp.dlyLowCut = raw (params::id::dlyLowCut);   fxp.dlyHighCut = raw (params::id::dlyHighCut); fxp.dlyMode = raw (params::id::dlyMode);
    fxp.dlyWidth = raw (params::id::dlyWidth);
    rvp.rvsMode = raw (params::id::rvsMode);       rvp.rvsStart = raw (params::id::rvsStart);   rvp.rvsEnd = raw (params::id::rvsEnd);
    rvp.rvsLength = raw (params::id::rvsLength);   rvp.rvsSync = raw (params::id::rvsSync);     rvp.rvsDivision = raw (params::id::rvsDivision);
    rvp.rvsFadeIn = raw (params::id::rvsFadeIn);   rvp.rvsFadeOut = raw (params::id::rvsFadeOut); rvp.rvsLoop = raw (params::id::rvsLoop);
    rvp.rvsXfade = raw (params::id::rvsXfade);     rvp.rvsMix = raw (params::id::rvsMix);
    rvp.rfxOn = raw (params::id::rfxOn);           rvp.rfxDivision = raw (params::id::rfxDivision); rvp.rfxSync = raw (params::id::rfxSync);
    rvp.rfxFreeMs = raw (params::id::rfxFreeMs);   rvp.rfxContinuous = raw (params::id::rfxContinuous); rvp.rfxFadeIn = raw (params::id::rfxFadeIn);
    rvp.rfxFadeOut = raw (params::id::rfxFadeOut); rvp.rfxXfade = raw (params::id::rfxXfade);   rvp.rfxMix = raw (params::id::rfxMix);
    rvp.rfxAlign = raw (params::id::rfxAlign);
    rvp.rrvOn = raw (params::id::rrvOn);           rvp.rrvMix = raw (params::id::rrvMix);       rvp.rrvLength = raw (params::id::rrvLength);
    rvp.rrvSync = raw (params::id::rrvSync);       rvp.rrvDivision = raw (params::id::rrvDivision); rvp.rrvPredelay = raw (params::id::rrvPredelay);
    rvp.rrvTone = raw (params::id::rrvTone);       rvp.rrvFade = raw (params::id::rrvFade);
    // The output limiter's look-ahead, before the host prepares the plug-in (updated for the real rate in prepareToPlay).
    limiterLatency = outputLimiter.getLatencySamples();
    reportLatency();

    client = std::make_shared<LibraryService::Client>();
    client->deliver = [this] (Instrument::Ptr inst, const juce::String& id, const juce::String& error) { deliver (inst, id, error); };
    library->registerClient (client);
    library->addChangeListener (this);
    presets->addChangeListener (this);   // user preset keys may move: the current preset follows its file
    // The default instrument is chosen later, on the message thread: a host restoring a project calls
    // setStateInformation right after construction, and that saved instrument must win.
    if (library->hasScanned()) triggerAsyncUpdate();
    reverseService.startTimerHz (10);   // Grid Align latency, reverse-resident instrument (message thread)
}

SwellKeysProcessor::~SwellKeysProcessor()
{
    reverseService.stopTimer();
    cancelPendingUpdate();
    presets->removeChangeListener (this);
    library->removeChangeListener (this);
    {
        const juce::ScopedLock sl (client->lock);   // waits for a delivery in progress, then cuts the link
        client->deliver = nullptr;
    }
    library->unregisterClient (client);
    // Audio has stopped: release what the audio side still holds (on this thread, never the audio thread).
    if (auto* p = pending.exchange (nullptr); p != nullptr && p != emptyMarker()) p->decReferenceCount();
    for (auto& s : slots) if (s.instrument != nullptr) { s.instrument->decReferenceCount(); s.instrument = nullptr; }
    library->wake();   // lets the service release instruments still queued for retirement
}

//==============================================================================
void SwellKeysProcessor::deliver (Instrument::Ptr inst, const juce::String& id, const juce::String& error)
{
    // Service thread, under client->lock. A failed load publishes the "empty" marker: the audio thread then
    // stops playing the previous instrument (a missing instrument must give silence, not the old sound).
    if (inst != nullptr) inst->incReferenceCount();   // owned by 'pending', then by an audio slot
    releaseTriggerTail = inst != nullptr ? inst->longestReleaseTriggerSeconds() : 0.0;
    if (auto* old = pending.exchange (inst != nullptr ? inst.get() : emptyMarker()); old != nullptr && old != emptyMarker())
        old->decReferenceCount();   // never reached the audio thread: safe to release here
    reverseResidencyPending = false;   // the latest request (reverse-resident or not) is answered
    const juce::ScopedLock sl (uiLock);
    if (inst != nullptr) { loadedId = id; loadedForDisplay = inst; loadError.clear(); }
    else loadError = error;
}

void SwellKeysProcessor::syncPresetModel()
{
    // Every instance shares the preset manager: the first one to see a new model hands it over.
    auto m = library->model();
    if (presets->libraryModel() != m) presets->setLibraryModel (m);
}

void SwellKeysProcessor::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (source == &presets.getObject()) refreshCurrentPreset();
    else handleAsyncUpdate();
}

void SwellKeysProcessor::handleAsyncUpdate()
{
    // Library (re)scanned.
    syncPresetModel();
    auto m = library->model();
    juce::String id;
    {
        const juce::ScopedLock sl (uiLock);
        id = selectedId;
        if (presetNameFromId && library->hasScanned())
        {
            // A phase 2 project restored before the scan: its preset gets the instrument's name once known.
            if (const auto* e = m->find (id)) presetName = e->displayName;
            presetNameFromId = false;
        }
    }
    refreshCurrentPreset();
    // First run without a saved state: start on the first preset of the library view, in browse order. Never over a
    // restored state, even one without an instrument: its parameters are the project's.
    if (id.isEmpty() && ! stateRestored.load() && ! m->instruments.empty())
    {
        juce::String first;
        for (auto& p : presets->all())
            if (p.source != PresetSource::user && p.instrumentAvailable) { first = p.key; break; }
        {
            // setStateInformation may have run meanwhile (any thread): checked again just before applying.
            const juce::ScopedLock sl (uiLock);
            if (stateRestored.load() || selectedId.isNotEmpty()) first.clear();
        }
        if (first.isNotEmpty()) loadPreset (first, false);   // not a user choice: not added to the recents
    }
}

void SwellKeysProcessor::selectInstrument (const juce::String& id)
{
    // Sample Reverse on: ask for the reverse-resident version straight away (only differs for a streamed instrument).
    const bool reverseResident = wantsReverseResidency();
    {
        // Same lock as updateReverseServices' check-and-request (and as a delivery; order client->lock, then uiLock):
        // a request for the previous instrument can never land after this one.
        const juce::ScopedLock cl (client->lock);
        {
            const juce::ScopedLock sl (uiLock);
            selectedId = id;
            loadError.clear();   // the service reports again if this one fails
            reverseRequestedFor = reverseResident ? id : juce::String();
        }
        client->reverseResident = reverseResident;
        library->request (*client, id);
    }
    if (id.isEmpty())
    {
        // No instrument: the service delivers nothing for an empty id, so the previous one would keep playing.
        // Same lock as a delivery: an older request still loading can no longer be delivered after this.
        const juce::ScopedLock cl (client->lock);
        deliver (nullptr, {}, {});
        const juce::ScopedLock sl (uiLock);
        loadedId.clear();
        loadedForDisplay = nullptr;
    }
}

juce::String SwellKeysProcessor::getSelectedInstrumentId() const { const juce::ScopedLock sl (uiLock); return selectedId; }
juce::String SwellKeysProcessor::getLoadedInstrumentId() const   { const juce::ScopedLock sl (uiLock); return loadedId; }
juce::String SwellKeysProcessor::getLoadError() const
{
    juce::String err, id;
    { const juce::ScopedLock sl (uiLock); err = loadError; id = selectedId; }
    if (err.isNotEmpty() && id.isNotEmpty() && library->hasScanned() && library->model()->find (id) == nullptr)
        return "Instrument not found: " + id + juce::String (juce::CharPointer_UTF8 (" \xe2\x80\x94 ")) + "Relocate or import the library that contains it.";
    return err;
}
Instrument::Ptr SwellKeysProcessor::getLoadedInstrument() const  { const juce::ScopedLock sl (uiLock); return loadedForDisplay; }

//==============================================================================
SwellKeysProcessor::ParamValues SwellKeysProcessor::currentValues() const
{
    ParamValues v;
    for (auto* prm : getParameters())
        if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (prm))
            v[p->paramID] = p->convertFrom0to1 (p->getValue());
    return v;
}

SwellKeysProcessor::ParamValues SwellKeysProcessor::defaultValues() const
{
    ParamValues v;
    for (auto* prm : getParameters())
        if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (prm))
            v[p->paramID] = p->convertFrom0to1 (p->getDefaultValue());
    return v;
}

// Normalised value a preset asks for: its stored value when present, otherwise the parameter's default.
static float presetTarget (const juce::RangedAudioParameter& p, const std::map<juce::String, float>& values)
{
    const auto it = values.find (p.paramID);
    return it != values.end() ? p.convertTo0to1 (p.getNormalisableRange().snapToLegalValue (it->second)) : p.getDefaultValue();
}

void SwellKeysProcessor::applyValues (const ParamValues& values)
{
    for (auto* prm : getParameters())
        if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (prm))
        {
            const float target = presetTarget (*p, values);
            if (std::abs (p->getValue() - target) < 1.0e-7f) continue;   // unchanged: no automation point for nothing
            p->beginChangeGesture();
            p->setValueNotifyingHost (target);
            p->endChangeGesture();
        }
}

juce::String SwellKeysProcessor::valuesToJson (const ParamValues& values)
{
    auto* o = new juce::DynamicObject();
    for (auto& [id, v] : values) o->setProperty (id, (double) v);
    return juce::JSON::toString (juce::var (o), true);
}

SwellKeysProcessor::ParamValues SwellKeysProcessor::valuesFromJson (const juce::String& json)
{
    ParamValues values;
    const auto v = juce::JSON::parse (json);
    if (auto* o = v.getDynamicObject())
        for (auto& nv : o->getProperties())
            if (nv.value.isDouble() || nv.value.isInt() || nv.value.isInt64())
                values[nv.name.toString()] = (float) (double) nv.value;
    return values;
}

bool SwellKeysProcessor::loadPreset (const juce::String& key, bool addToRecents)
{
    syncPresetModel();
    PresetData d;
    juce::String err;
    if (! presets->load (key, d, err))
    {
        if (! key.startsWith ("inst:") || key.length() <= 5)
        {
            const juce::ScopedLock sl (uiLock);
            presetError = err;
            return false;
        }
        // Instrument preset of an instrument that is not in the scanned libraries: defaults + the missing-instrument
        // path (silence and a clear error), like a project that refers to it.
        d = {};
        d.instrumentId = key.substring (5);
        d.name = d.instrumentId.fromLastOccurrenceOf ("/", false, false);
    }
    if (d.name.isEmpty())
        if (const auto* info = presets->find (key)) d.name = info->name;

    // Parameters first: the instrument switch is asynchronous, and new notes must already use the preset's settings.
    ParamValues wanted;
    for (auto& [id, v] : d.parameters) wanted[id] = v;
    applyValues (wanted);
    const auto applied = currentValues();
    const auto* loadedInfo = presets->find (key);
    const auto file = loadedInfo != nullptr && loadedInfo->source != PresetSource::instrument ? loadedInfo->file.getFullPathName() : juce::String();
    bool needsRequest = true;
    {
        const juce::ScopedLock sl (uiLock);
        presetKey = key;
        presetKeyGeneration = presets->keyGeneration();
        presetFilePath = file;
        presetName = d.name;
        presetValues = applied;
        presetError.clear();
        presetNameFromId = false;
        needsRequest = d.instrumentId != selectedId || loadError.isNotEmpty();
    }
    if (needsRequest) selectInstrument (d.instrumentId);
    if (library->hasScanned() && library->model()->find (d.instrumentId) == nullptr)
    {
        const juce::ScopedLock sl (uiLock);
        loadError = "Instrument not found: " + d.instrumentId;   // shown at once (getLoadError adds the advice)
    }
    if (addToRecents && presets->find (key) != nullptr)
        presets->pushRecent (key);
    return true;
}

juce::String SwellKeysProcessor::getCurrentPresetKey() const  { const juce::ScopedLock sl (uiLock); return presetKey; }
juce::String SwellKeysProcessor::getCurrentPresetName() const { const juce::ScopedLock sl (uiLock); return presetName; }
juce::String SwellKeysProcessor::getPresetError() const       { const juce::ScopedLock sl (uiLock); return presetError; }

bool SwellKeysProcessor::isPresetModified() const
{
    ParamValues ref;
    { const juce::ScopedLock sl (uiLock); ref = presetValues; }
    if (ref.empty()) return false;
    for (auto* prm : getParameters())
        if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (prm))
            if (std::abs (p->getValue() - presetTarget (*p, ref)) > 1.0e-4f)
                return true;
    return false;
}

void SwellKeysProcessor::resetPreset()
{
    ParamValues ref;
    { const juce::ScopedLock sl (uiLock); ref = presetValues; }
    if (! ref.empty()) applyValues (ref);
}

juce::String SwellKeysProcessor::saveUserPreset (const juce::String& name, const juce::StringArray& tags, bool asNew)
{
    syncPresetModel();
    refreshCurrentPreset();   // the key must still be the current preset's file before it is overwritten
    auto fail = [this] (const juce::String& e) { const juce::ScopedLock sl (uiLock); presetError = e; return juce::String(); };
    const auto instrumentId = getSelectedInstrumentId();
    if (instrumentId.isEmpty()) return fail ("No instrument selected.");
    if (name.trim().isEmpty()) return fail ("A preset name cannot be empty.");

    const auto current = getCurrentPresetKey();
    PresetData existing;
    juce::String err;
    const bool haveCurrent = current.isNotEmpty() && presets->load (current, existing, err);
    const auto* info = presets->find (current);
    const bool overwrite = ! asNew && info != nullptr && info->source == PresetSource::user;

    PresetData d;
    d.name = name.trim();
    d.tags = UserData::cleanTags (tags);
    d.instrumentId = instrumentId;
    auto m = library->model();
    if (const auto* e = m->find (instrumentId))
    {
        d.instrumentFolder = e->id;
        if (juce::isPositiveAndBelow (e->rootIndex, (int) m->roots.size()))
        {
            const auto prefix = m->roots[(size_t) e->rootIndex].idPrefix();
            if (prefix.isNotEmpty() && d.instrumentFolder.startsWith (prefix)) d.instrumentFolder = d.instrumentFolder.substring (prefix.length());
        }
        d.category = e->categoryFolder;
        for (auto& s : e->samples)
            d.mapping.push_back ({ s.relativePath, s.rootNote, s.velocity, s.roundRobin, s.isRelease });
    }
    else if (haveCurrent && existing.instrumentId == instrumentId)
    {
        // Instrument not installed right now: keep what the preset knew about it.
        d.instrumentFolder = existing.instrumentFolder;
        d.mapping = existing.mapping;
        d.category = existing.category;
    }
    if (haveCurrent && existing.instrumentId == instrumentId && existing.category.isNotEmpty() && ! current.startsWith ("inst:"))
        d.category = existing.category;   // a category chosen in the preset file stays
    if (overwrite)
    {
        d.author = existing.author;
        d.description = existing.description;
        d.illustration = existing.illustration;
    }
    const auto values = currentValues();
    for (auto& [id, v] : values) d.parameters[id] = v;

    const auto key = overwrite ? presets->overwrite (current, d) : presets->saveNew (d);
    if (key.isEmpty())
        return fail (presets->lastError().isNotEmpty() ? presets->lastError() : juce::String ("The preset could not be saved."));
    const auto* saved = presets->find (key);
    {
        const juce::ScopedLock sl (uiLock);
        presetKey = key;
        presetKeyGeneration = presets->keyGeneration();
        presetFilePath = saved != nullptr ? saved->file.getFullPathName() : juce::String();
        presetName = saved != nullptr ? saved->name : d.name;
        presetValues = values;
        presetError.clear();
        presetNameFromId = false;
    }
    presets->pushRecent (key);
    return key;
}

void SwellKeysProcessor::presetRenamed (const juce::String& oldKey, const juce::String& newKey, const juce::String& newName)
{
    // The key moves logged by the preset manager say exactly where the current preset went (its key may have been
    // given to a copy of it): follow them rather than trusting the keys alone.
    juce::ignoreUnused (oldKey, newKey, newName);
    refreshCurrentPreset();
}

void SwellKeysProcessor::refreshCurrentPreset()
{
    syncPresetModel();
    juce::String key, file;
    juce::uint64 since;
    {
        const juce::ScopedLock sl (uiLock);
        key = presetKey;
        file = presetFilePath;
        since = presetKeyGeneration;
    }
    if (key.isEmpty()) return;
    auto k = key;
    if (since != kUnknownGeneration)
        k = presets->followKey (key, since);
    else if (file.isNotEmpty() && key.startsWith ("user:"))
    {
        // Restored state: if the key now belongs to another file while the saved file is still there (rewritten
        // elsewhere with a new id), the file wins.
        const auto* info = presets->find (key);
        if (info == nullptr || info->file.getFullPathName() != file)
            if (const auto byFile = presets->keyForFile (juce::File (file)); byFile.isNotEmpty()) k = byFile;
    }
    const auto* info = presets->find (k);
    const juce::ScopedLock sl (uiLock);
    if (presetKey != key || presetKeyGeneration != since) return;   // changed meanwhile
    presetKey = k;
    presetKeyGeneration = presets->keyGeneration();
    if (k.isEmpty()) presetFilePath.clear();   // the preset was deleted: Save becomes Save As
    if (info != nullptr)
    {
        if (info->source != PresetSource::instrument) presetFilePath = info->file.getFullPathName();
        presetName = info->name;   // renamed elsewhere (another instance, another host)
        presetNameFromId = false;
    }
}

//==============================================================================
void SwellKeysProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentRate = sampleRate;
    currentBlock = samplesPerBlock;
    voices.prepare (sampleRate);
    bendSemis.reset (sampleRate, 0.008);
    fineSemis.reset (sampleRate, 0.02);
    masterGain.reset (sampleRate, 0.03);
    bendTarget = 0.0f;
    bendSemis.setCurrentAndTargetValue (0.0f);
    fineSemis.setCurrentAndTargetValue (pFine->load() * 0.01f);
    // Never exactly 0: the multiplicative smoother would produce NaN ramping away from it.
    masterGain.setCurrentAndTargetValue (juce::jmax (0.0001f, juce::Decibels::decibelsToGain (pVolume->load(), -60.0f)));
    scratchSize = juce::jmax (samplesPerBlock, 4096);
    scratch.calloc ((size_t) scratchSize * 2);
    // Allocates every effect buffer for this rate; tails cleared, every effect asleep. The Reverse Reverb's first IR is
    // built from the current parameters (at the last known tempo, for its Sync), not from the engine defaults.
    {
        const auto initialFx = currentFxSettings (knownBpm.load());
        effects.prepare (sampleRate, &initialFx);
    }
    outputLimiter.prepare (sampleRate);
    limiterLatency = outputLimiter.getLatencySamples();   // the limiter's look-ahead (1.5 ms at most), reported below
    reverbRunning = false;
    delayRunning = false;
    tempoReverseRunning = false;
    reverseReverbRunning = false;
    keyboardState.reset();
    updateReportedLatency (true);   // Grid Align (0 unless Tempo Reverse + Grid Align are on), at the last known tempo
    reportLatency();                // limiter + Grid Align (the limiter's look-ahead changes with the rate)
}

void SwellKeysProcessor::releaseResources()
{
    voices.resetImmediately();
    effects.reset();
    outputLimiter.reset();
    reverbRunning = false;
    delayRunning = false;
    tempoReverseRunning = false;
    reverseReverbRunning = false;
}

bool SwellKeysProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono()) return false;
    return layouts.getMainInputChannelSet().isDisabled() || layouts.inputBuses.isEmpty();
}

double SwellKeysProcessor::getTailLengthSeconds() const
{
    // Release-trigger samples (damper, key-up noise) start at note-off and play to their end whatever the Release
    // setting: the tail covers the longest one of the instrument, slowed down by a negative fine tune.
    const double fineDown = std::exp2 (juce::jmax (0.0f, -pFine->load() * 0.01f) / 12.0);
    double tail = juce::jmax ((double) pRelease->load(), releaseTriggerTail.load() * fineDown) + 0.05;
    // Effects: the echoes down by 60 dB, then the reverb's longest decay (delay -> reverb in series).
    const auto fx = currentFxSettings (hostBpm.load());
    if (fx.delayOn)  tail += fx::EffectsChain::delayTailSeconds (fx.delay);
    if (fx.reverbOn) tail += fx::EffectsChain::reverbTailSeconds (fx.reverb);
    // Reverse effects (phase 5), in series with the others.
    if (fx.tempoReverse.on)
        tail += fx::EffectsChain::tempoReverseTailSeconds (fx.tempoReverse, hostBpm.load(), timeSigNum.load(), timeSigDen.load(),
                                                           gridAlignLatency.load(), currentRate.load());
    if (fx.reverseReverbOn) tail += fx::EffectsChain::reverseReverbTailSeconds (fx.reverseReverb);
    return tail + (double) fx::OutputLimiter::kMaxLatencyMs * 0.001;   // the limiter's look-ahead
}

fx::FxSettings SwellKeysProcessor::currentFxSettings (double bpm) const noexcept
{
    fx::FxSettings s;
    s.reverbOn = fxp.revOn->load() >= 0.5f;
    s.reverbMix = fxp.revMix->load() * 0.01f;
    s.reverb.algorithm = juce::jlimit (0, fx::kReverbAlgorithmCount - 1, (int) std::lround (fxp.revAlgo->load()));
    s.reverb.lengthSeconds = fxp.revLength->load();
    s.reverb.tone = fxp.revTone->load() * 0.01f;
    s.reverb.predelayMs = fxp.revPredelay->load();
    s.reverb.size = fxp.revSize->load() * 0.01f;
    s.reverb.damping = fxp.revDamping->load() * 0.01f;
    s.reverb.width = fxp.revWidth->load() * 0.01f;
    s.reverb.hq = fxp.revHQ->load() >= 0.5f;
    s.delayOn = fxp.dlyOn->load() >= 0.5f;
    s.delayMix = fxp.dlyMix->load() * 0.01f;
    s.delay.timeSeconds = fx::delaySecondsFor (fxp.dlySync->load() >= 0.5f, (int) std::lround (fxp.dlyDivision->load()), fxp.dlyTimeMs->load(), bpm);
    s.delay.feedback = fxp.dlyFeedback->load() * 0.01f;
    s.delay.lowCut = fxp.dlyLowCut->load();
    s.delay.highCut = fxp.dlyHighCut->load();
    s.delay.mode = juce::jlimit (0, 2, (int) std::lround (fxp.dlyMode->load()));
    s.delay.width = fxp.dlyWidth->load() * 0.01f;

    auto on = [] (const std::atomic<float>* v) { return v->load() >= 0.5f; };
    auto index = [] (const std::atomic<float>* v, int count) { return juce::jlimit (0, count - 1, (int) std::lround (v->load())); };
    s.tempoReverse.on = on (rvp.rfxOn);
    s.tempoReverse.division = index (rvp.rfxDivision, (int) reverse::kFxDivisions.size());
    s.tempoReverse.sync = on (rvp.rfxSync);
    s.tempoReverse.freeMs = rvp.rfxFreeMs->load();
    s.tempoReverse.continuous = on (rvp.rfxContinuous);
    s.tempoReverse.fadeIn = on (rvp.rfxFadeIn);
    s.tempoReverse.fadeOut = on (rvp.rfxFadeOut);
    s.tempoReverse.crossfadeMs = rvp.rfxXfade->load();
    s.tempoReverse.mix = rvp.rfxMix->load() * 0.01f;
    s.tempoReverse.align = on (rvp.rfxAlign);
    s.reverseReverbOn = on (rvp.rrvOn);
    s.reverseReverbMix = rvp.rrvMix->load() * 0.01f;
    // Sync is resolved here: the engine only sees a length in seconds.
    s.reverseReverb.lengthSeconds = on (rvp.rrvSync)
        ? (float) juce::jlimit ((double) fx::ReverseReverbEngine::kMinLengthSeconds, (double) fx::ReverseReverbEngine::kMaxLengthSeconds,
                                reverse::secondsFor (reverse::kReverbDivisions[(size_t) index (rvp.rrvDivision, (int) reverse::kReverbDivisions.size())],
                                                     bpm, timeSigNum.load(), timeSigDen.load()))
        : rvp.rrvLength->load();
    s.reverseReverb.predelayMs = rvp.rrvPredelay->load();
    s.reverseReverb.tone = rvp.rrvTone->load() * 0.01f;
    s.reverseReverb.fade = rvp.rrvFade->load() * 0.01f;
    return s;
}

reverse::SampleReverseParams SwellKeysProcessor::currentSampleReverseParams() const noexcept
{
    reverse::SampleReverseParams r;
    r.mode = reverse::modeFromIndex ((int) std::lround (rvp.rvsMode->load()));
    r.startPct = rvp.rvsStart->load();
    r.endPct = rvp.rvsEnd->load();
    r.sync = rvp.rvsSync->load() >= 0.5f;
    r.lengthSeconds = rvp.rvsLength->load();
    r.division = juce::jlimit (0, (int) reverse::kSampleDivisions.size() - 1, (int) std::lround (rvp.rvsDivision->load()));
    r.fadeInMs = rvp.rvsFadeIn->load();
    r.fadeOutMs = rvp.rvsFadeOut->load();
    r.loop = rvp.rvsLoop->load() >= 0.5f;
    r.crossfadeMs = rvp.rvsXfade->load();
    r.mix = rvp.rvsMix->load() * 0.01f;
    r.bpm = reverse::sanitiseBpm (hostBpm.load());
    r.timeSigNum = timeSigNum.load();
    r.timeSigDen = timeSigDen.load();
    return r;
}

int SwellKeysProcessor::getDisplayKey() const
{
    const int played = lastPlayedKey.load();
    if (played >= 0) return played;
    if (auto inst = getLoadedInstrument()) return (inst->lowestRoot + inst->highestRoot) / 2;
    return -1;
}

bool SwellKeysProcessor::wantsReverseResidency() const noexcept
{
    return reverse::modeFromIndex ((int) std::lround (rvp.rvsMode->load())) != reverse::Mode::forward;
}

void SwellKeysProcessor::updateReportedLatency (bool immediate)
{
    // Tempo Reverse Grid Align reports one segment of latency (0 otherwise), on top of the output limiter's look-ahead
    // (reportLatency: the host is told the sum). Set from the message thread (and prepareToPlay) only; the audio thread
    // reads the Grid Align part from 'gridAlignLatency' (its dry delay).
    //  - The tempo is the last real host tempo: from the blocks, or before any block from the saved state, so the first
    //    prepareToPlay of a restored project already reports the project's latency (not 120 BPM, 4/4).
    //  - A settings change (on, Align, division...) or a change to / from 0 applies at once.
    //  - A tempo-only change applies at once while the transport is stopped. While it plays, only past 1 % and after
    //    kLatencyDebounceTicks timer ticks, or once the tempo has held still for kLatencySteadyTicks (a tempo ramp or a
    //    floating tempo would otherwise make the host re-apply its compensation, often by reactivating the plug-in, up
    //    to 10 times a second; after a ramp the exact value comes back once). During an offline render it is latched
    //    for the whole render. The first real tempo after a fallback (no tempo known yet) always applies.
    const double sr = currentRate.load();
    const auto rfx = currentFxSettings (hostBpm.load()).tempoReverse;
    const double bpm = knownBpm.load();
    const int num = knownNum.load(), den = knownDen.load();
    const bool tempoKnown = knownTempo.load();
    const int target = sr > 0.0 ? fx::TempoReverseEngine::latencySamplesFor (rfx, bpm, num, den, sr) : 0;
    const int current = gridAlignLatency.load();
    if (! immediate)
    {
        // How long the tempo has held still (timer ticks): a steady tempo gets its exact latency, once.
        steadyTicks = std::abs (bpm - lastTickBpm.load()) <= 1.0e-6 * bpm ? steadyTicks.load() + 1 : 0;
        lastTickBpm = bpm;
    }
    if (target == current)
    {
        latencyDebounce = 0;
        if (tempoKnown)   // what is reported is exactly the latency at the real tempo
        {
            appliedBpm = bpm;
            appliedNum = num;
            appliedDen = den;
            appliedTempoKnown = true;
        }
        return;
    }
    if (! immediate && sr > 0.0 && target != 0 && current != 0 && appliedTempoKnown.load())
    {
        const int atApplied = fx::TempoReverseEngine::latencySamplesFor (rfx, appliedBpm.load(), appliedNum.load(), appliedDen.load(), sr);
        if (atApplied == current)   // same settings: only the tempo moved
        {
            if (isNonRealtime()) return;
            if (hostPlaying.load())
            {
                if (std::abs (target - current) <= 0.01 * (double) current)
                {
                    latencyDebounce = 0;
                    if (steadyTicks.load() < kLatencySteadyTicks) return;   // within 1 %: only once the tempo holds still
                }
                else if (++latencyDebounce < kLatencyDebounceTicks) return;
            }
        }
    }
    latencyDebounce = 0;
    appliedBpm = bpm;
    appliedNum = num;
    appliedDen = den;
    appliedTempoKnown = tempoKnown;
    gridAlignLatency = target;
    reportLatency();
}

void SwellKeysProcessor::reportLatency()
{
    // The one place the host is told the latency: the output limiter's look-ahead (always) plus the Tempo Reverse Grid
    // Align segment (when on). Neither part overwrites the other. Constructor, prepareToPlay and the message thread only.
    setLatencySamples (limiterLatency.load() + gridAlignLatency.load());
}

void SwellKeysProcessor::updateReverseServices()
{
    updateReportedLatency (false);

    // Sample Reverse reads RAM only: a streamed instrument is reloaded with a longer resident part (once per
    // instrument; switching back to Forward keeps that version until the next instrument change).
    if (! wantsReverseResidency()) return;
    auto inst = getLoadedInstrument();
    if (inst == nullptr || inst->streamedSampleCount() == 0 || inst->reverseResidentSeconds > 0.0) return;
    // The check and the request are one step under client->lock, like selectInstrument: a selectInstrument running on
    // another thread (setStateInformation) cannot slip in between and be overwritten by a request for the old id.
    const juce::ScopedLock cl (client->lock);
    juce::String id;
    {
        const juce::ScopedLock sl (uiLock);
        if (selectedId.isEmpty() || inst->id != selectedId || reverseRequestedFor == selectedId) return;
        id = selectedId;
        reverseRequestedFor = id;
    }
    if (testHookBeforeReverseRequest) testHookBeforeReverseRequest();
    reverseResidencyPending = true;
    client->reverseResident = true;
    library->request (*client, id);   // running notes keep the current version (slot hand-off)
}

double SwellKeysProcessor::getDelayTimeMs() const noexcept
{
    return 1000.0 * fx::delaySecondsFor (fxp.dlySync->load() >= 0.5f, (int) std::lround (fxp.dlyDivision->load()), fxp.dlyTimeMs->load(), hostBpm.load());
}

void SwellKeysProcessor::updateSettings() noexcept
{
    VoiceManager::Settings s = voices.getSettings();
    s.env.attack = pAttack->load();
    s.env.decay = pDecay->load();
    s.env.sustain = pSustain->load() * 0.01f;
    s.env.release = pRelease->load();
    s.env.exponential = pCurve->load() >= 0.5f;
    s.polyphony = params::polyphonyChoices[juce::jlimit (0, 3, (int) pPoly->load())];
    s.transpose = (int) pTranspose->load();
    s.velocitySensitivity = pVelSens->load() * 0.01f;
    s.reverse = currentSampleReverseParams();
    voices.setSettings (s);
    fineSemis.setTargetValue (pFine->load() * 0.01f);
    masterGain.setTargetValue (juce::jmax (0.0001f, juce::Decibels::decibelsToGain (pVolume->load(), -60.0f)));
}

void SwellKeysProcessor::consumePendingInstrument() noexcept
{
    auto* p = pending.load (std::memory_order_acquire);
    if (p == nullptr) return;
    if (p == emptyMarker())
    {
        if (pending.compare_exchange_strong (p, nullptr, std::memory_order_acq_rel))
            currentSlot = -1;   // the previous instrument's notes finish, new notes are silent
        return;
    }
    int freeSlot = -1;
    for (int i = 0; i < (int) slots.size(); ++i) if (slots[(size_t) i].instrument == nullptr) { freeSlot = i; break; }
    if (freeSlot < 0)
    {
        // Every slot is still in use (8 instruments switched within one release time): fade the oldest out.
        // killSlot is idempotent, so calling it on every block until the slot frees up is harmless.
        for (int i = 0; i < (int) slots.size(); ++i) if (i != currentSlot) { voices.killSlot (i); break; }
        return;
    }
    if (pending.compare_exchange_strong (p, nullptr, std::memory_order_acq_rel))
    {
        slots[(size_t) freeSlot].instrument = p;
        currentSlot = freeSlot;   // notes already playing keep their own instrument until they end
    }
}

void SwellKeysProcessor::retireUnusedSlots() noexcept
{
    for (int i = 0; i < (int) slots.size(); ++i)
    {
        auto& s = slots[(size_t) i];
        if (i == currentSlot || s.instrument == nullptr) continue;
        if (! voices.isSlotInUse (i) && client->retire (s.instrument))
            s.instrument = nullptr;
    }
}

void SwellKeysProcessor::handleMidi (const juce::MidiMessage& m) noexcept
{
    const Instrument* inst = currentSlot >= 0 ? slots[(size_t) currentSlot].instrument : nullptr;
    if (m.isNoteOn())
    {
        voices.noteOn (inst, currentSlot, m.getNoteNumber(), m.getVelocity());
        lastPlayedKey = juce::jlimit (0, 127, m.getNoteNumber() + voices.getSettings().transpose);
    }
    else if (m.isNoteOff())
        voices.noteOff (m.getNoteNumber());
    else if (m.isSustainPedalOn() || m.isSustainPedalOff())
        voices.setSustainPedal (m.isSustainPedalOn());
    else if (m.isPitchWheel())
    {
        bendTarget = (float) (m.getPitchWheelValue() - 8192) / 8192.0f * pBendRange->load();
        bendSemis.setTargetValue (bendTarget);
    }
    else if (m.isAllNotesOff())
        voices.allNotesOff();
    else if (m.isAllSoundOff())
        voices.allSoundOff();
    else if (m.isResetAllControllers())
    {
        voices.setSustainPedal (false);
        bendTarget = 0.0f;
        bendSemis.setTargetValue (0.0f);
    }
}

void SwellKeysProcessor::renderSegment (juce::AudioBuffer<float>& buffer, int start, int num) noexcept
{
    while (num > 0)
    {
        const int n = juce::jmin (num, scratchSize);
        const float semisStart = bendSemis.getCurrentValue() + fineSemis.getCurrentValue();
        bendSemis.skip (n);
        fineSemis.skip (n);
        const float semisEnd = bendSemis.getCurrentValue() + fineSemis.getCurrentValue();

        float* l = scratch.get();
        float* r = scratch.get() + scratchSize;
        juce::FloatVectorOperations::clear (l, n);
        juce::FloatVectorOperations::clear (r, n);
        voices.render (l, r, n, semisStart, semisEnd);

        if (buffer.getNumChannels() >= 2)
        {
            buffer.copyFrom (0, start, l, n);
            buffer.copyFrom (1, start, r, n);
        }
        else
        {
            buffer.copyFrom (0, start, l, n, 0.5f);
            buffer.addFrom (0, start, r, n, 0.5f);
        }
        start += n;
        num -= n;
    }
}

void SwellKeysProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    buffer.clear();
    if (numSamples <= 0) return;
    if (numSamples > scratchSize && scratch == nullptr) return;   // not prepared

    // UI keyboard <-> host MIDI.
    keyboardState.processNextMidiBuffer (midi, 0, numSamples, true);
    readTransport();   // tempo, time signature, PPQ of this block (Sample Reverse sync, Tempo Reverse grid, delay sync)

    // Offline bounce right after a project opens: wait (up to 15 s) until the instrument requested last has been
    // delivered, instead of rendering silence or an instrument requested earlier.
    if (isNonRealtime())
        for (int waited = 0; waited < 3000 && (client->loading.load() || ! library->hasScanned()); ++waited)
            juce::Thread::sleep (5);

    // Offline, Reverse Reverb on: wait (up to 2 s) until the worker has built the IR for this block's parameters, so a
    // bounce does not start on an older IR (e.g. state restored after prepareToPlay). Installing it is then wait-free.
    if (isNonRealtime())
    {
        const auto fxNow = currentFxSettings (transport.bpm);
        if (fxNow.reverseReverbOn)
        {
            effects.setNonRealtime (true);   // the worker polls every 5 ms with no debounce
            effects.requestReverseReverb (fxNow.reverseReverb);
            for (int waited = 0; waited < 400 && ! effects.reverseReverbEngine().isLatestImpulseBuilt(); ++waited)
                juce::Thread::sleep (5);
        }
    }

    consumePendingInstrument();
    voices.setNonRealtime (isNonRealtime());   // offline: streamed voices wait for late disk data instead of fading out

    const bool unlocked = licence->isUnlocked();
    if (! unlocked)
    {
        if (wasUnlocked) { voices.resetImmediately(); effects.reset(); outputLimiter.reset(); }
        reverbRunning = false;
        delayRunning = false;
        tempoReverseRunning = false;
        reverseReverbRunning = false;
        wasUnlocked = false;
        activeVoices = 0;
        peakL = 0; peakR = 0;
        return;   // no valid licence: silence
    }
    wasUnlocked = true;

    updateSettings();

    // Note-on offsets of this block (MIDI merged with the on-screen keyboard), for Tempo Reverse's note-anchored mode.
    int numNoteOns = 0;
    for (const auto meta : midi)
        if (numNoteOns < (int) noteOnOffsets.size() && meta.numBytes >= 3 && (meta.data[0] & 0xf0) == 0x90 && meta.data[2] != 0)
            noteOnOffsets[(size_t) numNoteOns++] = juce::jlimit (0, numSamples - 1, meta.samplePosition);

    int pos = 0;
    for (const auto meta : midi)
    {
        const int t = juce::jlimit (0, numSamples, meta.samplePosition);
        if (t > pos) { renderSegment (buffer, pos, t - pos); pos = t; }
        handleMidi (meta.getMessage());
    }
    if (pos < numSamples) renderSegment (buffer, pos, numSamples - pos);

    // Effects: voices -> Tempo Reverse -> Delay -> Reverse Reverb -> Reverb, before the master volume. The tempo comes
    // from the host (readTransport, this thread only).
    {
        const auto fxSettings = currentFxSettings (transport.bpm);
        fx::FxContext ctx;
        ctx.transport = transport;
        ctx.noteOnOffsets = noteOnOffsets.data();
        ctx.numNoteOns = numNoteOns;
        ctx.alignLatencySamples = gridAlignLatency.load();
        ctx.nonRealtime = isNonRealtime();
        effects.setNonRealtime (ctx.nonRealtime);
        effects.process (buffer.getWritePointer (0), buffer.getNumChannels() >= 2 ? buffer.getWritePointer (1) : nullptr, numSamples, fxSettings, ctx);
        reverbRunning = effects.isReverbRunning();
        delayRunning = effects.isDelayRunning();
        tempoReverseRunning = effects.isTempoReverseRunning();
        reverseReverbRunning = effects.isReverseReverbRunning();
    }

    // Master volume (smoothed).
    if (masterGain.isSmoothing())
        for (int c = 0; c < buffer.getNumChannels(); ++c)
        {
            auto copy = masterGain;
            auto* d = buffer.getWritePointer (c);
            for (int i = 0; i < numSamples; ++i) d[i] *= copy.getNextValue();
        }
    else
        buffer.applyGain (masterGain.getTargetValue());
    masterGain.skip (numSamples);

    // Look-ahead peak limiter, last (always runs: its latency is reported to the host). Bit-exact delay below its
    // ceiling (-1 dBFS sample peak, true-peak-aware detection); the instrument levels keep single notes below it and
    // loud velocity-127 gestures a few dB above it at most.
    {
        const int limited = outputLimiter.process (buffer.getWritePointer (0), buffer.getNumChannels() >= 2 ? buffer.getWritePointer (1) : nullptr,
                                                   numSamples, limiterEnabled.load (std::memory_order_relaxed));
        if (limited > 0)
        {
            limitedSamples.fetch_add (limited, std::memory_order_relaxed);
            const float g = outputLimiter.takeMinGain();
            fx::lowerAtomicTo (limiterMinGain, g);   // compare-exchange: never lost against takeLimiterMaxReductionDb's exchange
        }
    }

    // Safety: a non-finite sample would poison the host's mix bus (checked per sample: min/max based
    // magnitude functions can skip NaN).
    float pl = 0.0f, pr = 0.0f;
    bool finite = true;
    for (int c = 0; c < buffer.getNumChannels(); ++c)
    {
        const auto* d = buffer.getReadPointer (c);
        float pk = 0.0f;
        for (int i = 0; i < numSamples; ++i) { finite &= std::isfinite (d[i]); pk = juce::jmax (pk, std::abs (d[i])); }
        (c == 0 ? pl : pr) = pk;
    }
    if (buffer.getNumChannels() < 2) pr = pl;
    if (! finite)
    {
        buffer.clear();
        voices.resetImmediately();
        effects.reset();
        outputLimiter.reset();
        peakL = 0; peakR = 0;
    }
    else
    {
        peakL = juce::jmax (peakL.load(), pl);
        peakR = juce::jmax (peakR.load(), pr);
    }

    retireUnusedSlots();
    activeVoices = voices.activeVoiceCount();
    sustainDown = voices.isSustainDown();
    bendDisplay = bendTarget;
}

void SwellKeysProcessor::readTransport() noexcept
{
    fx::TransportInfo t;
    if (auto* ph = getPlayHead())
        if (auto position = ph->getPosition())
        {
            if (auto b = position->getBpm(); b.hasValue() && *b > 0.0 && std::isfinite (*b)) { t.bpm = *b; t.hostBpm = true; }
            t.playing = position->getIsPlaying();
            if (auto ppq = position->getPpqPosition(); ppq.hasValue() && std::isfinite (*ppq)) { t.ppqAtBlockStart = *ppq; t.hasPpq = true; }
            if (auto bar = position->getPpqPositionOfLastBarStart(); bar.hasValue() && std::isfinite (*bar)) { t.barStartPpq = *bar; t.hasBarStart = true; }
            if (auto bars = position->getBarCount(); bars.hasValue()) { t.barCount = *bars; t.hasBarCount = true; }
            if (auto sig = position->getTimeSignature(); sig.hasValue())
            {
                int num = sig->numerator, den = sig->denominator;
                reverse::sanitiseTimeSig (num, den);
                t.timeSigNum = num;
                t.timeSigDen = den;
                t.hasTimeSig = true;
            }
        }
    transport = t;
    hostBpm = t.bpm;          // 120 BPM when the host gives none (as before phase 5)
    hostHasTempo = t.hostBpm;
    hostPlaying = t.playing;
    timeSigNum = t.timeSigNum;
    timeSigDen = t.timeSigDen;
    if (t.hostBpm)
    {
        // The last real host tempo (Grid Align latency, saved with the state for the next prepareToPlay).
        knownBpm = t.bpm;
        knownNum = t.timeSigNum;
        knownDen = t.timeSigDen;
        knownTempo = true;
    }
}

//==============================================================================
void SwellKeysProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("stateFormatVersion", kStateFormatVersion, nullptr);
    state.setProperty ("pluginVersion", SWELL_KEYS_VERSION, nullptr);
    state.setProperty ("instrumentId", getSelectedInstrumentId(), nullptr);
    if (knownTempo.load())
    {
        // The project's tempo, for the Grid Align latency reported before the first block after a reload.
        state.setProperty ("hostBpm", knownBpm.load(), nullptr);
        state.setProperty ("hostTimeSigNum", knownNum.load(), nullptr);
        state.setProperty ("hostTimeSigDen", knownDen.load(), nullptr);
    }
    {
        const juce::ScopedLock sl (uiLock);
        state.setProperty ("presetKey", presetKey, nullptr);
        state.setProperty ("presetName", presetName, nullptr);
        state.setProperty ("presetFile", presetFilePath, nullptr);
        state.setProperty ("presetSnapshot", valuesToJson (presetValues), nullptr);
    }
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void SwellKeysProcessor::setStateInformation (const void* data, int size)
{
    // May run on any thread: the preset manager (message thread only) is not used here.
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    auto state = juce::ValueTree::fromXml (*xml);
    stateRestored = true;   // from now on the first-run default never applies to this instance
    const int version = (int) state.getProperty ("stateFormatVersion", 1);
    const auto id = state.getProperty ("instrumentId").toString();
    if (state.hasProperty ("hostBpm") && ! hostHasTempo.load())
    {
        // The tempo the project was saved at, until the host gives one (Grid Align latency at prepareToPlay).
        const double b = state.getProperty ("hostBpm");
        int n = state.getProperty ("hostTimeSigNum", 4), d = state.getProperty ("hostTimeSigDen", 4);
        reverse::sanitiseTimeSig (n, d);
        if (std::isfinite (b) && b > 0.0)
        {
            knownBpm = b;
            knownNum = n;
            knownDen = d;
            knownTempo = true;
        }
    }
    // A project saved before an effect existed has no value for its power switch: that effect restores OFF, so an
    // existing mix keeps its sound (the default is "on", which the parameter would otherwise take). Its other
    // parameters take their defaults, inaudible while it is off. A state that stores the switch keeps its value.
    juce::StringArray switchedOff;
    for (auto* sw : { params::id::revOn, params::id::dlyOn })
        if (! state.getChildWithProperty ("id", juce::String (sw)).isValid())
        {
            juce::ValueTree v ("PARAM");
            v.setProperty ("id", juce::String (sw), nullptr);
            v.setProperty ("value", 0.0f, nullptr);
            state.appendChild (v, nullptr);
            switchedOff.add (sw);
        }
    // A parameter whose default changed since the first releases (params::legacyDefaults): every project stores it (all
    // parameters are in every saved state), so this only guards a state that lacks it - it keeps the sound it had then,
    // not the new default.
    for (auto& lg : params::legacyDefaults)
        if (! state.getChildWithProperty ("id", juce::String (lg.id)).isValid())
        {
            juce::ValueTree v ("PARAM");
            v.setProperty ("id", juce::String (lg.id), nullptr);
            v.setProperty ("value", lg.value, nullptr);
            state.appendChild (v, nullptr);
        }
    // Every other parameter absent from the state (added by a later release, e.g. the reverse parameters) takes its
    // default: the APVTS would otherwise keep this instance's current value, so an old project loaded where reverse was
    // switched on would come back reversed.
    for (auto* prm : getParameters())
        if (auto* p = dynamic_cast<juce::RangedAudioParameter*> (prm))
            if (! state.getChildWithProperty ("id", p->paramID).isValid())
            {
                juce::ValueTree v ("PARAM");
                v.setProperty ("id", p->paramID, nullptr);
                v.setProperty ("value", p->convertFrom0to1 (p->getDefaultValue()), nullptr);
                state.appendChild (v, nullptr);
            }
    // The parameters are the project's: never replaced by the preset's values.
    apvts.replaceState (state);

    juce::String key, name, file;
    ParamValues values;
    bool nameFromId = false;
    if (version >= 2 && state.hasProperty ("presetKey"))   // a future version: what it shares with version 2
    {
        key = state.getProperty ("presetKey").toString();
        name = state.getProperty ("presetName").toString();
        file = state.getProperty ("presetFile").toString();
        values = valuesFromJson (state.getProperty ("presetSnapshot").toString());
        if (id.isNotEmpty() && key == "inst:" + id && name == id)
        {
            // Migrated from version 1 and saved again before the first scan: the name is still the raw id.
            if (const auto* e = library->model()->find (id)) name = e->displayName;
            else nameFromId = ! library->hasScanned();
        }
    }
    else if (id.isNotEmpty())
    {
        // Version 1 (phase 2) only stored the instrument: its instrument preset, compared with the defaults.
        key = "inst:" + id;
        if (const auto* e = library->model()->find (id)) name = e->displayName;
        else { name = id; nameFromId = ! library->hasScanned(); }
        values = defaultValues();
        for (auto& lg : params::legacyDefaults) values[lg.id] = lg.value;   // that preset's defaults then (Exponential curve)
    }
    // The preset's values as it applied them then: the effects did not exist, so they were off (keeps "not edited"
    // for an untouched old project, and Reset Preset does not switch them on behind the mix).
    if (! values.empty())
    {
        // A snapshot always lists every parameter of the build that saved it: one that lacks a parameter whose default
        // changed was taken when the old default applied.
        for (auto& lg : params::legacyDefaults)
            if (values.count (lg.id) == 0) values[lg.id] = lg.value;
        for (auto& sw : switchedOff)
            if (version < 2 || values.count (sw) == 0) values[sw] = 0.0f;
        // A snapshot taken before the effects existed, in a state that does store them (the project was saved again
        // by a build that had the effects, with their older defaults): the snapshot has no effect values, and the
        // parameters' current defaults are not what that preset applied. The switches were off then; the other
        // effect settings are the project's own (inaudible while off), so Reset Preset leaves them as they are.
        for (auto* fxId : params::effectIds)
        {
            const juce::String fid (fxId);
            if (values.count (fid) > 0) continue;
            if (fid == params::id::revOn || fid == params::id::dlyOn) values[fid] = 0.0f;
            else if (auto* p = apvts.getParameter (fid)) values[fid] = p->convertFrom0to1 (p->getValue());
        }
    }
    {
        const juce::ScopedLock sl (uiLock);
        presetKey = key;
        presetName = name;
        presetValues = values;
        presetNameFromId = nameFromId;
        presetFilePath = file;
        presetKeyGeneration = kUnknownGeneration;   // resolved on the message thread (refreshCurrentPreset)
        presetError.clear();
    }
    selectInstrument (id);   // an empty id too: the restored state has no instrument, the previous one stops
}

//==============================================================================
juce::AudioProcessorEditor* SwellKeysProcessor::createEditor()
{
    return swell::LicenceGuard::attach (new SwellKeysEditor (*this));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SwellKeysProcessor(); }
