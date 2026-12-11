#pragma once
#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>   // juce::Decibels
#include <cmath>

namespace swellkeys::fx
{
// Last stage of the output: a safety peak limiter for extreme cases only (20 notes fortissimo with the master volume
// at +6 dB). The instrument levels are calibrated so that the loud gestures the loader estimates (chords, ten-key
// clusters, pedalled arpeggios) stay below -2 dBFS (InstrumentLoader); wider or faster gestures can go higher but
// stay below the ceiling in the tests. In normal playing this stage never acts and is bit-exact (it does not even
// multiply).
//
// Zero latency (an instrument must not delay the keyboard): the gain falls at once to keep every sample at or below
// the ceiling, then comes back to unity with a smooth exponential release; both channels share the gain (the stereo
// image does not move). Without look-ahead, the samples that rise above the ceiling before the gain has settled are
// held at the ceiling (a few samples of a transient). Finite sample peaks never exceed the ceiling (checked on the
// rounded product); a non-finite sample is not limited (the processor clears such blocks); inter-sample peaks are
// not measured (no oversampling), which is why the ceiling keeps 0.3 dB below full scale.
// Audio thread: no allocation, no lock.
class OutputLimiter
{
public:
    static constexpr float kCeilingDb = -0.3f;
    static constexpr float kReleaseSeconds = 0.15f;   // time constant of the return to unity

    void prepare (double sampleRate) noexcept
    {
        releaseCoef = (float) std::exp (-1.0 / (kReleaseSeconds * juce::jmax (1.0, sampleRate)));
        reset();
    }
    void reset() noexcept { reduction = 0.0f; }

    // Processes in place ('right' may be null: mono). Returns the number of samples whose gain was below unity.
    int process (float* left, float* right, int numSamples) noexcept
    {
        int i = 0;
        int limited = 0;
        while (i < numSamples)
        {
            if (reduction <= 0.0f)
            {
                // Idle: nothing is touched until a sample goes above the ceiling.
                while (i < numSamples && level (left, right, i) <= ceiling) ++i;
                if (i == numSamples) break;
            }
            // The gain is kept as its distance to unity: multiplying that distance by the release coefficient keeps
            // full precision, so the gain really gets back to 1 (1 - x * coef would stall a few ulps below it).
            float r = reduction * releaseCoef;                      // release towards unity
            if (r < 1.0e-5f) r = 0.0f;                              // back at unity (-0.0001 dB): bit-exact again
            const float a = level (left, right, i);
            float g = 1.0f - r;
            if (std::isfinite (a) && a * g > ceiling)
            {
                // Instant attack: this sample at the ceiling. The gain is taken from the ceiling itself, then stepped
                // down until the rounded product really is at or below it (ceiling / a, or 1 - r, can round up by an
                // ulp or two). Float multiplication is monotonic, so the other channel (at most 'a') is covered too.
                g = ceiling / a;
                while (a * g > ceiling) g = std::nextafter (g, 0.0f);
                r = 1.0f - g;
            }
            reduction = r;
            if (g < 1.0f)
            {
                left[i] *= g;
                if (right != nullptr) right[i] *= g;
                ++limited;
            }
            ++i;
        }
        return limited;
    }

    float getGain() const noexcept { return 1.0f - reduction; }

private:
    static float level (const float* l, const float* r, int i) noexcept
    {
        return r != nullptr ? juce::jmax (std::abs (l[i]), std::abs (r[i])) : std::abs (l[i]);
    }

    const float ceiling = juce::Decibels::decibelsToGain (kCeilingDb);
    float releaseCoef = 0.9999f;
    float reduction = 0.0f;   // 1 - gain
};
}
