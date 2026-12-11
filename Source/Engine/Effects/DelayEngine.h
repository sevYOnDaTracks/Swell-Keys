#pragma once
#include <array>
#include <vector>

// Delay of Swell Keys.
//
// Adapted from the delay engine of Swell Vintage Delay (Swell Audio, Swell-Vintage-Delay/Source/DelayEngine.h, same
// company): power-of-two lines read with 4-point Hermite interpolation, low / high cut biquads inside the feedback
// loop, Mono / Stereo / Ping-Pong routing, mid / side width and a soft clipper that keeps the loop bounded.
// Changes for an instrument: a clean delay (no wow, flutter, saturation, ducking or space: hidden colour would fight
// the instrument's own character), feedback capped at 95 %, the time glides at a limited speed (no crackle, no
// extreme pitch sweeps), filter cutoffs and feedback are smoothed, a mode change fades the echoes out and in, and no
// allocation outside prepare().
namespace swellkeys::fx
{
enum class DelayMode { mono = 0, stereo = 1, pingPong = 2 };

// Note values offered when Sync is on, in quarter notes (beats). Same list as Swell Vintage Delay.
struct Division { const char* name; float beats; };
inline constexpr std::array<Division, 18> kDivisions = {{
    { "1/64", 1.f / 16 }, { "1/32T", 1.f / 12 }, { "1/32", 1.f / 8 }, { "1/16T", 1.f / 6 }, { "1/32D", 3.f / 16 }, { "1/16", 1.f / 4 },
    { "1/8T", 1.f / 3 },  { "1/16D", 3.f / 8 },  { "1/8", 1.f / 2 },  { "1/4T", 2.f / 3 },  { "1/8D", 3.f / 4 },   { "1/4", 1.f },
    { "1/2T", 4.f / 3 },  { "1/4D", 3.f / 2 },   { "1/2", 2.f },      { "1/1T", 8.f / 3 },  { "1/2D", 3.f },       { "1/1", 4.f },
}};
inline constexpr float kMaxDelaySeconds = 4.0f;
inline constexpr float kMaxFeedback = 0.95f;

// Delay time in seconds for the time / sync settings (unknown or absurd tempo -> 120 BPM), capped at 4 s.
float delaySecondsFor (bool sync, int division, float timeMs, double bpm) noexcept;

struct DelaySettings
{
    float timeSeconds = 0.375f;
    float feedback = 0.3f;     // 0 .. kMaxFeedback
    float lowCut = 150.0f;     // Hz, inside the loop
    float highCut = 6000.0f;   // Hz, inside the loop
    int mode = (int) DelayMode::pingPong;
    float width = 1.0f;        // 0 (mono echoes) .. 1
};

class DelayEngine
{
public:
    void prepare (double sampleRate);   // allocates the lines (the only allocation), then reset()
    void reset() noexcept;              // silence; the next settings are applied at once (no glide)
    // After a sleep: like reset(), but clears only the part of the lines the read head can still reach (the time
    // glide is slower than real time, so the head never goes back before where it starts): cheap at any delay size.
    void wake() noexcept;
    void setSettings (const DelaySettings&) noexcept;
    // Wet signal only. 'in' and 'out' must not overlap. Any n.
    void process (const float* inL, const float* inR, float* wetL, float* wetR, int n) noexcept;
    // Leaving the chain's idle state (silent input, silent echoes). Nothing to do: the lines keep their state and a
    // pending time or mode change glides / fades as usual without losing input (unlike a reverb algorithm switch).
    void resumeFromIdle() noexcept {}
    float currentDelaySeconds() const noexcept { return (float) (dSm / (double) sr); }

private:
    struct Biquad
    {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void set (bool highPass, float f, float sr) noexcept;
        float process (float x) noexcept { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
        void reset() noexcept { z1 = z2 = 0; }
    };
    struct Line
    {
        std::vector<float> buf; int w = 0, mask = 0;
        void prepare (int samples);
        void clear() noexcept;
        void clearRecent (int samples) noexcept;
        void push (float x) noexcept { buf[(size_t) w] = x; w = (w + 1) & mask; }
        float read (double d) const noexcept;
    };
    void updateFilters (int n) noexcept;

    DelaySettings p;
    float sr = 48000.0f;
    Line lineL, lineR;
    Biquad hpL, hpR, lpL, lpR;
    // The read position glides in double: in float, at 4 s and 192 kHz (768000 samples, one step = 0.0625), the
    // exponential glide's step rounds to nothing hundreds of samples before the target and the time would stall there.
    double dSm = 0.0, timeGlide = 0.001, maxRate = 0.75;
    float fbSm = 0.0f, lowSm = 150.0f, highSm = 6000.0f, widthSm = 1.0f;
    float paramGlide = 0.001f, modeFade = 1.0f, modeStep = 0.001f;
    int mode = (int) DelayMode::pingPong;
    bool primed = true, prepared = false;
};
}
