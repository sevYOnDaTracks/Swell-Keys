#pragma once
#include <cmath>
#include <algorithm>

namespace swellkeys
{
// Per-voice ADSR. Two curve families:
//  - Linear: straight ramps (electronic / organ-like gating).
//  - Exponential: analog-style attack (fast rise that settles), decay and release that fall evenly in dB
//    (natural for acoustic instruments). The release reaches -80 dB at the set time, then the voice ends.
// All time values in seconds. Allocation-free; call setSampleRate() before use.
class Envelope
{
public:
    enum class Stage { idle, attack, decay, sustain, release, kill };
    struct Params { float attack = 0.0f, decay = 1.0f, sustain = 1.0f, release = 0.4f; bool exponential = true; };

    static constexpr float kMinAttack = 0.0003f;   // 0.3 ms: removes the click of a hard start, transient preserved
    static constexpr float kFloor = 0.0001f;       // -80 dB: end of release

    void setSampleRate (double sr) noexcept { sampleRate = (float) sr; }

    void noteOn (const Params& p) noexcept
    {
        params = p;
        exponential = p.exponential;
        sustainLevel = std::clamp (p.sustain, 0.0f, 1.0f);
        const float a = std::max (p.attack, kMinAttack) * sampleRate;
        level = 0.0f;
        stage = Stage::attack;
        if (exponential)
        {
            // Overshoot target 1.3: concave rise that reaches 1.0 exactly after 'attack'.
            constexpr float over = 0.3f;
            attackCoef = std::exp (-std::log ((1.0f + over) / over) / a);
            attackBase = (1.0f + over) * (1.0f - attackCoef);
        }
        else
            attackStep = 1.0f / a;
        setupDecay();
    }

    // Starts the release from the current level ('seconds' to -80 dB, or to 0 for linear).
    void noteOff (float seconds) noexcept
    {
        if (stage == Stage::idle || stage == Stage::kill) return;
        startRelease (seconds, exponential);
    }

    // Forced release used for retriggered notes (always exponential: smooth and short).
    void softRelease (float seconds) noexcept
    {
        if (stage == Stage::idle || stage == Stage::kill) return;
        startRelease (seconds, true);
    }

    // Very short linear fade used by voice stealing / all-sound-off. Never clicks, never lingers.
    void kill (float seconds) noexcept
    {
        if (stage == Stage::idle) return;
        stage = Stage::kill;
        killStep = level / std::max (1.0f, seconds * sampleRate);
    }

    void reset() noexcept { stage = Stage::idle; level = 0.0f; }

    inline float next() noexcept
    {
        switch (stage)
        {
            case Stage::attack:
                if (exponential) level = attackBase + level * attackCoef; else level += attackStep;
                if (level >= 1.0f) { level = 1.0f; stage = sustainLevel >= 0.9999f ? Stage::sustain : Stage::decay; }
                break;
            case Stage::decay:
                if (exponential) level = decayBase + level * decayCoef; else level -= decayStep;
                if (level <= sustainLevel) { level = sustainLevel; stage = Stage::sustain; }
                break;
            case Stage::sustain:
                level = sustainLevel;
                if (sustainLevel <= kFloor) { level = 0.0f; stage = Stage::idle; }
                break;
            case Stage::release:
                if (releaseExp) level *= releaseCoef; else level -= releaseStep;
                if (level <= kFloor) { level = 0.0f; stage = Stage::idle; }
                break;
            case Stage::kill:
                level -= killStep;
                if (level <= 0.0f) { level = 0.0f; stage = Stage::idle; }
                break;
            case Stage::idle: default:
                level = 0.0f;
                break;
        }
        return level;
    }

    bool isActive() const noexcept { return stage != Stage::idle; }
    bool isReleasing() const noexcept { return stage == Stage::release || stage == Stage::kill; }
    Stage getStage() const noexcept { return stage; }
    float getLevel() const noexcept { return level; }

private:
    void setupDecay() noexcept
    {
        const float d = std::max (params.decay, 0.001f) * sampleRate;
        if (exponential)
        {
            // Falls toward slightly below the sustain level so the stage ends in finite time.
            constexpr float ratio = 0.0001f;
            decayCoef = std::exp (-std::log ((1.0f + ratio) / ratio) / d);
            decayBase = (sustainLevel - ratio) * (1.0f - decayCoef);
        }
        else
            decayStep = (1.0f - sustainLevel) / d;
    }

    void startRelease (float seconds, bool expCurve) noexcept
    {
        const float r = std::max (seconds, 0.001f) * sampleRate;
        releaseExp = expCurve;
        if (expCurve) releaseCoef = std::exp (std::log (kFloor) / r);
        else releaseStep = std::max (level, kFloor) / r;
        stage = Stage::release;
    }

    Params params;
    float sampleRate = 44100.0f, level = 0.0f, sustainLevel = 1.0f;
    float attackCoef = 0, attackBase = 0, attackStep = 0, decayCoef = 0, decayBase = 0, decayStep = 0;
    float releaseCoef = 0, releaseStep = 0, killStep = 0;
    bool exponential = true, releaseExp = true;
    Stage stage = Stage::idle;
};
}
