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

    client = std::make_shared<LibraryService::Client>();
    client->deliver = [this] (Instrument::Ptr inst, const juce::String& id, const juce::String& error) { deliver (inst, id, error); };
    library->registerClient (client);
    library->addChangeListener (this);
    // The default instrument is chosen later, on the message thread: a host restoring a project calls
    // setStateInformation right after construction, and that saved instrument must win.
    if (library->hasScanned()) triggerAsyncUpdate();
}

SwellKeysProcessor::~SwellKeysProcessor()
{
    cancelPendingUpdate();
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
    if (auto* old = pending.exchange (inst != nullptr ? inst.get() : emptyMarker()); old != nullptr && old != emptyMarker())
        old->decReferenceCount();   // never reached the audio thread: safe to release here
    const juce::ScopedLock sl (uiLock);
    if (inst != nullptr) { loadedId = id; loadedForDisplay = inst; loadError.clear(); }
    else loadError = error;
}

void SwellKeysProcessor::changeListenerCallback (juce::ChangeBroadcaster*) { handleAsyncUpdate(); }

void SwellKeysProcessor::handleAsyncUpdate()
{
    // Library (re)scanned. First run without a saved state: start on the first instrument of the browser.
    juce::String id;
    { const juce::ScopedLock sl (uiLock); id = selectedId; }
    auto m = library->model();
    if (id.isEmpty() && ! m->instruments.empty())
    {
        const auto order = m->browseOrder();
        if (! order.empty()) selectInstrument (m->instruments[(size_t) order.front()].id);
    }
}

void SwellKeysProcessor::selectInstrument (const juce::String& id)
{
    { const juce::ScopedLock sl (uiLock); selectedId = id; }
    library->request (*client, id);
}

void SwellKeysProcessor::selectRelative (int delta)
{
    auto m = library->model();
    const auto order = m->browseOrder();
    if (order.empty()) return;
    const auto current = getSelectedInstrumentId();
    int pos = -1;
    for (size_t i = 0; i < order.size(); ++i) if (m->instruments[(size_t) order[i]].id == current) pos = (int) i;
    const int n = (int) order.size();
    const int next = pos < 0 ? 0 : ((pos + delta) % n + n) % n;
    selectInstrument (m->instruments[(size_t) order[(size_t) next]].id);
}

juce::String SwellKeysProcessor::getSelectedInstrumentId() const { const juce::ScopedLock sl (uiLock); return selectedId; }
juce::String SwellKeysProcessor::getLoadedInstrumentId() const   { const juce::ScopedLock sl (uiLock); return loadedId; }
juce::String SwellKeysProcessor::getLoadError() const            { const juce::ScopedLock sl (uiLock); return loadError; }
Instrument::Ptr SwellKeysProcessor::getLoadedInstrument() const  { const juce::ScopedLock sl (uiLock); return loadedForDisplay; }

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
    keyboardState.reset();
}

void SwellKeysProcessor::releaseResources()
{
    voices.resetImmediately();
}

bool SwellKeysProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono()) return false;
    return layouts.getMainInputChannelSet().isDisabled() || layouts.inputBuses.isEmpty();
}

double SwellKeysProcessor::getTailLengthSeconds() const
{
    return (double) pRelease->load() + 0.05;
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

    const bool unlocked = licence->isUnlocked();
    if (! unlocked)
    {
        if (wasUnlocked) voices.resetImmediately();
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
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void SwellKeysProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    auto state = juce::ValueTree::fromXml (*xml);
    // Migration hook: states from future format versions are read as far as possible; older ones have
    // no migration yet (version 1 is the first).
    const auto id = state.getProperty ("instrumentId").toString();
    apvts.replaceState (state);
    if (id.isNotEmpty()) selectInstrument (id);
}

//==============================================================================
juce::AudioProcessorEditor* SwellKeysProcessor::createEditor()
{
    return swell::LicenceGuard::attach (new SwellKeysEditor (*this));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SwellKeysProcessor(); }
