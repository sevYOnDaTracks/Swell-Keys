#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "SwellLang.h"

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
    // The output limiter's look-ahead, before the host prepares the plug-in (updated for the real rate in prepareToPlay).
    setLatencySamples (outputLimiter.getLatencySamples());

    client = std::make_shared<LibraryService::Client>();
    client->deliver = [this] (Instrument::Ptr inst, const juce::String& id, const juce::String& error) { deliver (inst, id, error); };
    library->registerClient (client);
    library->addChangeListener (this);
    presets->addChangeListener (this);   // user preset keys may move: the current preset follows its file
    // The default instrument is chosen later, on the message thread: a host restoring a project calls
    // setStateInformation right after construction, and that saved instrument must win.
    if (library->hasScanned()) triggerAsyncUpdate();
}

SwellKeysProcessor::~SwellKeysProcessor()
{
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
    {
        const juce::ScopedLock sl (uiLock);
        selectedId = id;
        loadError.clear();   // the service reports again if this one fails
    }
    library->request (*client, id);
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
        return swell::tr ("Instrument not found: ", "Instrument introuvable : ", "Instrumento no encontrado: ") + id + juce::String (juce::CharPointer_UTF8 (" \xe2\x80\x94 "))
               + swell::tr ("Relocate or import the library that contains it.", "Déplace ou importe la bibliothèque qui le contient.", "Reubica o importa la biblioteca que lo contiene.");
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

void SwellKeysProcessor::dropRetiredParameters (juce::ValueTree& state)
{
    for (int i = state.getNumChildren(); --i >= 0;)
    {
        const auto child = state.getChild (i);
        if (child.hasType ("PARAM") && params::isRetiredId (child.getProperty ("id").toString()))
            state.removeChild (i, nullptr);
    }
}

SwellKeysProcessor::ParamValues SwellKeysProcessor::withoutRetiredValues (const ParamValues& values)
{
    ParamValues out;
    for (auto& [pid, v] : values)
        if (! params::isRetiredId (pid)) out[pid] = v;
    return out;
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
        loadError = swell::tr ("Instrument not found: ", "Instrument introuvable : ", "Instrumento no encontrado: ") + d.instrumentId;   // shown at once (getLoadError adds the advice)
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
    if (instrumentId.isEmpty()) return fail (swell::tr ("No instrument selected.", "Aucun instrument sélectionné.", "Ningún instrumento seleccionado."));
    if (name.trim().isEmpty()) return fail (swell::tr ("A preset name cannot be empty.", "Le nom d'un preset ne peut pas être vide.", "El nombre de un preset no puede estar vacío."));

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
        return fail (presets->lastError().isNotEmpty() ? presets->lastError() : swell::tr ("The preset could not be saved.", "Le preset n'a pas pu être enregistré.", "No se pudo guardar el preset."));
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
    effects.prepare (sampleRate);   // allocates every effect buffer for this rate; tails cleared, both effects asleep
    outputLimiter.prepare (sampleRate);
    setLatencySamples (outputLimiter.getLatencySamples());   // the limiter's look-ahead (1.5 ms at most)
    reverbRunning = false;
    delayRunning = false;
    keyboardState.reset();
}

void SwellKeysProcessor::releaseResources()
{
    voices.resetImmediately();
    effects.reset();
    outputLimiter.reset();
    reverbRunning = false;
    delayRunning = false;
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
    return s;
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
        voices.noteOn (inst, currentSlot, m.getNoteNumber(), m.getVelocity());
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

    // Offline bounce right after a project opens: wait (up to 15 s) until the instrument requested last has been
    // delivered, instead of rendering silence or an instrument requested earlier.
    if (isNonRealtime())
        for (int waited = 0; waited < 3000 && (client->loading.load() || ! library->hasScanned()); ++waited)
            juce::Thread::sleep (5);

    consumePendingInstrument();
    voices.setNonRealtime (isNonRealtime());   // offline: streamed voices wait for late disk data instead of fading out

    const bool unlocked = licence->isUnlocked();
    if (! unlocked)
    {
        if (wasUnlocked) { voices.resetImmediately(); effects.reset(); outputLimiter.reset(); }
        reverbRunning = false;
        delayRunning = false;
        wasUnlocked = false;
        activeVoices = 0;
        peakL = 0; peakR = 0;
        return;   // no valid licence: silence
    }
    wasUnlocked = true;

    updateSettings();

    int pos = 0;
    for (const auto meta : midi)
    {
        const int t = juce::jlimit (0, numSamples, meta.samplePosition);
        if (t > pos) { renderSegment (buffer, pos, t - pos); pos = t; }
        handleMidi (meta.getMessage());
    }
    if (pos < numSamples) renderSegment (buffer, pos, numSamples - pos);

    // Effects: voices -> Delay -> Reverb, before the master volume. The tempo comes from the host (this thread only).
    {
        double bpm = 120.0;
        if (auto* ph = getPlayHead())
            if (auto position = ph->getPosition())
                if (auto b = position->getBpm(); b.hasValue() && *b > 0.0 && std::isfinite (*b))
                    bpm = *b;
        hostBpm = bpm;
        const auto fxSettings = currentFxSettings (bpm);
        effects.process (buffer.getWritePointer (0), buffer.getNumChannels() >= 2 ? buffer.getWritePointer (1) : nullptr, numSamples, fxSettings);
        reverbRunning = effects.isReverbRunning();
        delayRunning = effects.isDelayRunning();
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

//==============================================================================
void SwellKeysProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("stateFormatVersion", kStateFormatVersion, nullptr);
    state.setProperty ("pluginVersion", SWELL_KEYS_VERSION, nullptr);
    state.setProperty ("instrumentId", getSelectedInstrumentId(), nullptr);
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
    // The retired Reverse parameters (rvs*, rfx*, rrv*, version hint 3) and the host tempo stored for their Grid Align
    // latency, written by the phase 5 test build and withdrawn since (Documentation/PHASE5_DESIGN.md), are ignored and
    // dropped, so they are not saved again. Their ids are never reused. Any other parameter this build does not know
    // (one added by a later build) is kept as JUCE keeps it, and saved back, so that build finds its value again.
    dropRetiredParameters (state);
    for (auto* prop : { "hostBpm", "hostTimeSigNum", "hostTimeSigDen" }) state.removeProperty (prop, nullptr);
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
        values = withoutRetiredValues (valuesFromJson (state.getProperty ("presetSnapshot").toString()));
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
