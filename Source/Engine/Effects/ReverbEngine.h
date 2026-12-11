#pragma once
#include <algorithm>
#include <array>
#include <vector>

// Reverb of Swell Keys.
//
// Adapted from the reverb engine of Swell Vintage Reverb (Swell Audio, Swell-Vintage-Reverb/Source/ReverbEngine.h,
// same company): the same building blocks - pre-delay line, early reflection tap patterns, input all-pass diffusers,
// a Householder feedback delay network with three-band decay (low / mid / high RT), a separately levelled very low
// frequency tail and roll-off filters.
// Changes for an instrument:
//  - five algorithms (Room, Hall, Plate, Chamber, Ambient), each a full configuration of the engine (line lengths and
//    spread, size range, diffusion and number of diffusers, modulation, early reflection family and level, decay
//    character, low-frequency level, tone), instead of 50 hardware-style programs;
//  - continuous Size and Pre-delay (fractional reads that glide: no click while they move; the pre-delay read head
//    moves at most half a sample per sample, so even a 0 <-> 250 ms jump never plays the input backwards and keeps
//    its pitch within 0.5x .. 1.5x while it glides);
//  - HQ: 16 delay lines instead of 8 and two more diffusers (denser, smoother tail);
//  - stereo width; no allocation outside prepare(), no locks.
namespace swellkeys::fx
{
inline constexpr int kReverbAlgorithmCount = 5;
const char* reverbAlgorithmName (int index) noexcept;   // Room, Hall, Plate, Chamber, Ambient

struct ReverbSettings
{
    int algorithm = 1;            // 0 Room, 1 Hall, 2 Plate, 3 Chamber, 4 Ambient
    float lengthSeconds = 2.2f;   // RT60 of the mid band
    float tone = 0.65f;           // 0 dark .. 1 bright (roll-off of the wet signal)
    float predelayMs = 20.0f;     // 0 .. kMaxPredelayMs
    float size = 0.6f;            // 0 .. 1 inside the algorithm's size range
    float damping = 0.5f;         // 0 .. 1: high frequencies die faster (0.5 = the algorithm's own character)
    float width = 1.0f;           // 0 (mono) .. 1.5
    bool hq = false;
};

class ReverbEngine
{
public:
    static constexpr int kMaxLines = 16;
    static constexpr int kMaxDiffusers = 8;
    static constexpr float kMaxPredelayMs = 250.0f;

    void prepare (double sampleRate);   // allocates every buffer (the only allocation), then reset()
    void reset() noexcept;              // silence: clears every line and filter, snaps the glides
    // After a sleep (the network has been fed silence for longer than its longest path): snaps the glides, and
    // rebuilds the configuration only if the algorithm or HQ changed meanwhile.
    void wake() noexcept;
    // Leaving the chain's idle state (silent input for longer than the input history, silent tail): the pending
    // algorithm / HQ switch is applied at once and the glides snap (wake()), so the next note's attack is not fed
    // into the old network and then cleared by a switch that waited for a fade.
    void resumeFromIdle() noexcept { wake(); }
    // Any time (audio thread). Algorithm or HQ changes switch with a short fade (the tail restarts).
    void setSettings (const ReverbSettings&) noexcept;
    // Wet signal only. 'in' and 'out' must not overlap. Any n.
    void process (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept;

    // Longest decay of the low band for these settings (tail estimate).
    static float decayCeilingSeconds (const ReverbSettings&) noexcept;
    // Pre-delay currently applied (glides towards the setting).
    float currentPredelayMs() const noexcept { return (float) (preSm * 1000.0 / (double) sr); }
    static constexpr double kMaxPredelayRate = 0.5;   // samples per sample

private:
    struct OnePole
    {
        float s = 0.0f, G = 0.0f;
        void set (float hz, float sr) noexcept;
        float lp (float x) noexcept { const float v = (x - s) * G, y = v + s; s = y + v; return y; }
        void reset() noexcept { s = 0.0f; }
    };
    struct Line
    {
        std::vector<float> b; int w = 0, mask = 0;
        void init (int maxLen);
        void clear() noexcept;
        void push (float x) noexcept { b[(size_t) w] = x; w = (w + 1) & mask; }
        float ago (int d) const noexcept { return b[(size_t) ((w - 1 - d) & mask)]; }
        float agof (float d) const noexcept
        {
            const int i = (int) d; const float f = d - (float) i, a = ago (i), c = ago (i + 1);
            return a + (c - a) * f;
        }
    };
    struct Allpass
    {
        Line l; int len = 1; float g = 0.6f;
        float process (float x) noexcept { const float d = l.ago (len - 1), v = x - g * d; l.push (v); return d + g * v; }
    };
    struct Tap { float d = 1.0f; float g = 0.0f; bool cross = false; };

    void applyAlgorithm() noexcept;     // rebuilds the configuration (clears the state)
    void buildTaps() noexcept;
    void updateGains() noexcept;
    double predelayTargetSamples() const noexcept
    {
        return (double) std::clamp (target.predelayMs, 0.0f, kMaxPredelayMs) * 0.001 * (double) sr;
    }

    float sr = 48000.0f;
    ReverbSettings target, active;      // 'active' = the configuration currently running (algorithm, HQ)
    bool prepared = false, switching = false, gainsDirty = true;
    float fade = 1.0f, fadeStep = 0.001f;
    // Pre-delay in samples, glided in double (in float, 250 ms at 192 kHz would stall a few samples short of its target).
    double preSm = 0.0, glidePre = 0.001;
    float sizeSm = 1.0f, glideSize = 0.001f, sizeAtGains = -1.0f;
    float widthSm = 1.0f;
    int numLines = 8, numDiffusers = 4;

    Line inL, inR;
    std::array<Line, kMaxLines> fdn;
    std::array<Allpass, kMaxDiffusers> difL, difR;
    std::array<Tap, 16> tapsL, tapsR;
    std::array<float, kMaxLines> baseLen {}, gainMid {}, lowRatio {}, highRatio {};
    std::array<float, kMaxLines> lfoC {}, lfoS {}, lfoCos {}, lfoSin {};
    std::array<OnePole, kMaxLines> lowLP, highLP;
    OnePole vlfL, vlfR, revL1, revL2, revR1, revR2, refL1, refL2, refR1, refR2;
    float modDepth = 0.0f, erLevel = 0.0f, erFeed = 0.0f, injGain = 0.35f, outScale = 0.3f, lateScale = 0.3f, householder = 0.25f;
    float vlfGain = 1.0f, lowFreq = 400.0f, lowMul = 1.0f, highFreq = 4000.0f, highMul = 0.7f, rollRev = 8000.0f;
    float maxLineSamples = 1.0f, maxInSamples = 1.0f;
};
}
