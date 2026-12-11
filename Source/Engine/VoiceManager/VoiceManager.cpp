#include "VoiceManager.h"

namespace swellkeys
{
VoiceManager::VoiceManager()
{
    streamContext.streamer = &streamer.getObject();
    streamContext.owner = this;
    for (auto& v : voices) v.setStreamContext (&streamContext);
}

VoiceManager::~VoiceManager()
{
    for (auto& v : voices) v.hardStop();
}

int VoiceManager::streamingChannelsHeld() const noexcept
{
    return streamer->channelsHeldBy (this);
}

void VoiceManager::prepare (double sampleRate)
{
    for (auto& v : voices) { v.hardStop(); v.prepare (sampleRate); }
    currentSemis = 0.0f;
    keyDown.fill (false);
    sustainDown = false;
    clearNoteInfo();
}

void VoiceManager::clearNoteInfo() noexcept
{
    for (auto& n : noteInfo) n = {};
}

float VoiceManager::velocityToGain (int velocity, float sensitivity) noexcept
{
    // Square law (about 40 dB of range at full sensitivity): matches how a keyboard player expects
    // loudness to follow touch. 127 is always 0 dB.
    const float v = (float) juce::jlimit (1, 127, velocity) / 127.0f;
    const float s = juce::jlimit (0.0f, 1.0f, sensitivity);
    const float x = (1.0f - s) + s * v;
    return x * x;
}

Voice* VoiceManager::allocate() noexcept
{
    // 1. Enforce the polyphony limit by stealing among voices that still count (repeatedly: the limit
    //    may just have been lowered below the number of sounding voices).
    int counted = 0;
    for (auto& v : voices) if (! v.isFree() && v.getState() != Voice::State::killing) ++counted;
    for (; counted >= juce::jmax (1, settings.polyphony); --counted)
    {
        // Priority: released voices (quietest first), then pedal-sustained (oldest), then held (oldest).
        Voice* victim = nullptr;
        float bestScore = 0;
        for (auto& v : voices)
        {
            if (v.isFree() || v.getState() == Voice::State::killing) continue;
            // released: 3..4 (quieter = better victim) > pedal-sustained: 2..3 > held: 1..2 (older = better victim)
            const float ageTerm = 1.0f - 1.0f / (1.0f + (float) (ageCounter - v.getAge()));
            float score = 1.0f + ageTerm;
            switch (v.getState())
            {
                case Voice::State::released:  score = 4.0f - juce::jmin (1.0f, v.getLevel()); break;
                case Voice::State::sustained: score = 2.0f + ageTerm; break;
                case Voice::State::held:
                case Voice::State::free:
                case Voice::State::killing:   score = 1.0f + ageTerm; break;
            }
            if (victim == nullptr || score > bestScore) { victim = &v; bestScore = score; }
        }
        if (victim == nullptr) break;
        victim->kill (settings.stealFade);
    }
    // 2. A free voice from the pool.
    for (auto& v : voices) if (v.isFree()) return &v;
    // 3. Pool exhausted (only fading voices left): reuse the quietest one immediately.
    Voice* quietest = nullptr;
    for (auto& v : voices) if (quietest == nullptr || v.getLevel() < quietest->getLevel()) quietest = &v;
    if (quietest != nullptr) quietest->hardStop();
    return quietest;
}

void VoiceManager::startVoice (const Instrument* inst, int slot, int zone, int note, int playedKey, int velocity, bool releaseTrigger) noexcept
{
    auto* v = allocate();
    if (v == nullptr) return;
    Voice::Start s;
    s.instrument = inst;
    s.slot = slot;
    s.zone = zone;
    s.noteNumber = note;
    s.playedKey = playedKey;
    s.velocity01 = (float) juce::jlimit (1, 127, velocity) / 127.0f;
    s.velocityGain = velocityToGain (velocity, settings.velocitySensitivity) * inst->levelGain
                     * (releaseTrigger ? settings.releaseTriggerGain : 1.0f);
    s.env = settings.env;
    if (releaseTrigger) { s.env.attack = 0.0f; s.env.sustain = 1.0f; }
    s.age = ++ageCounter;
    s.isReleaseTrigger = releaseTrigger;
    s.reverse = settings.reverse;
    if (releaseTrigger) s.reverse.mode = reverse::Mode::forward;   // release-trigger samples always play forward
    s.semis = currentSemis;
    v->start (s);
    // A release-trigger sample plays to its end (one-shot); it is no longer tied to the key or the pedal.
    if (releaseTrigger) v->setState (Voice::State::released);
}

void VoiceManager::noteOn (const Instrument* inst, int slot, int note, int velocity) noexcept
{
    if (! juce::isPositiveAndBelow (note, 128)) return;
    keyDown[(size_t) note] = true;
    noteVelocity[(size_t) note] = (juce::uint8) juce::jlimit (1, 127, velocity);
    noteInfo[(size_t) note] = {};
    if (inst == nullptr) return;

    // Repeated note: the previous strike of this key fades quickly instead of piling up.
    for (auto& v : voices)
        if (! v.isFree() && v.getNoteNumber() == note && ! v.isReleaseTrigger() && v.getState() != Voice::State::killing)
            v.retrigger (juce::jmin (settings.retriggerFade, juce::jmax (0.02f, settings.env.release)));

    const int key = juce::jlimit (0, 127, note + settings.transpose);
    noteInfo[(size_t) note] = { inst, slot, key, false };
    int candidates[KeyMap::kMaxCandidates];
    const int n = inst->keyMap.find (inst->zones, key, velocity, false, candidates);
    if (n <= 0) return;   // outside the playable range of this instrument

    // Round robin: candidates with rr > 0 rotate per key; otherwise every candidate plays (layered zones).
    bool anyRR = false;
    for (int i = 0; i < n; ++i) anyRR |= inst->zones[(size_t) candidates[i]].roundRobin > 0;
    if (anyRR)
    {
        const int pick = rrCounter[(size_t) key]++ % n;
        startVoice (inst, slot, candidates[pick], note, key, velocity, false);
    }
    else
        for (int i = 0; i < n; ++i) startVoice (inst, slot, candidates[i], note, key, velocity, false);
}

void VoiceManager::noteOff (int note) noexcept
{
    if (! juce::isPositiveAndBelow (note, 128)) return;
    keyDown[(size_t) note] = false;
    for (auto& v : voices)
    {
        if (v.isFree() || v.getNoteNumber() != note || v.getState() != Voice::State::held) continue;
        if (sustainDown) v.setState (Voice::State::sustained);
        else v.release (settings.env.release);
    }
    auto& info = noteInfo[(size_t) note];
    if (info.instrument == nullptr || ! info.instrument->keyMap.hasReleaseZones()) { info = {}; return; }
    if (sustainDown) info.releasePending = true;   // the dampers fall when the pedal comes up
    else fireReleaseTriggers (note);
}

void VoiceManager::fireReleaseTriggers (int note) noexcept
{
    auto& info = noteInfo[(size_t) note];
    if (info.instrument != nullptr)
    {
        int candidates[KeyMap::kMaxCandidates];
        const int n = info.instrument->keyMap.find (info.instrument->zones, info.playedKey, noteVelocity[(size_t) note], true, candidates);
        for (int i = 0; i < n; ++i)
            startVoice (info.instrument, info.slot, candidates[i], note, info.playedKey, noteVelocity[(size_t) note], true);
    }
    info = {};
}

void VoiceManager::setSustainPedal (bool down) noexcept
{
    if (down == sustainDown) return;
    sustainDown = down;
    if (! down)
    {
        for (auto& v : voices)
            if (v.getState() == Voice::State::sustained) v.release (settings.env.release);
        for (int note = 0; note < 128; ++note)
            if (noteInfo[(size_t) note].releasePending && ! keyDown[(size_t) note]) fireReleaseTriggers (note);
    }
}

void VoiceManager::allNotesOff() noexcept
{
    keyDown.fill (false);
    sustainDown = false;
    clearNoteInfo();
    for (auto& v : voices)
        if (v.getState() == Voice::State::held || v.getState() == Voice::State::sustained) v.release (settings.env.release);
}

void VoiceManager::allSoundOff() noexcept
{
    keyDown.fill (false);
    sustainDown = false;
    clearNoteInfo();
    for (auto& v : voices) v.kill (0.01f);
}

void VoiceManager::killSlot (int slot) noexcept
{
    for (auto& v : voices) if (! v.isFree() && v.getSlot() == slot) v.kill (0.01f);
    for (auto& n : noteInfo) if (n.slot == slot) n = {};   // no release trigger from an instrument being dropped
}

void VoiceManager::resetImmediately() noexcept
{
    for (auto& v : voices) v.hardStop();
    keyDown.fill (false);
    sustainDown = false;
    clearNoteInfo();
}

void VoiceManager::render (float* l, float* r, int n, float semisStart, float semisEnd) noexcept
{
    for (auto& v : voices)
        if (! v.isFree()) v.render (l, r, n, semisStart, semisEnd);
    currentSemis = semisEnd;
}

int VoiceManager::activeVoiceCount() const noexcept
{
    int c = 0;
    for (auto& v : voices) if (! v.isFree()) ++c;
    return c;
}

int VoiceManager::countForSlot (int slot) const noexcept
{
    int c = 0;
    for (auto& v : voices) if (! v.isFree() && v.getSlot() == slot) ++c;
    return c;
}
}

namespace swellkeys
{
bool VoiceManager::isSlotInUse (int slot) const noexcept
{
    if (countForSlot (slot) > 0) return true;
    for (auto& n : noteInfo) if (n.slot == slot && n.instrument != nullptr) return true;
    return streamer->isSlotBusy (this, slot);
}
}
