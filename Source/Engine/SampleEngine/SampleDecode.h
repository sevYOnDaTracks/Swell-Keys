#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

namespace swellkeys
{
// The single place where file audio is converted to what SampleData stores. Used by the RAM decode
// (InstrumentLoader) and by the disk streamer, so a streamed sample plays exactly the values a resident one would.
namespace decode
{
    // Channels kept from a file: mono stays mono, extra channels beyond the first two are ignored.
    inline int channelsFor (const juce::AudioFormatReader& r) noexcept { return (int) juce::jmin (2u, r.numChannels); }
    // 16-bit (and narrower) integer sources stay 16-bit (half the memory of float, lossless); others become float.
    inline bool storesInt16 (const juce::AudioFormatReader& r) noexcept { return (! r.usesFloatingPointData) && r.bitsPerSample <= 16; }

    // Reads frames [pos, pos + n) into dest[c][0..n) as int16. 'scratch' must hold 2 * n ints.
    bool readInt16 (juce::AudioFormatReader&, int numChannels, juce::int64 pos, int n, int* scratch, juce::int16* const* dest);
    // Reads frames [pos, pos + n) into dest[c][0..n) as sanitised floats (non-finite -> 0, limited to +-4).
    // 'scratch' is resized as needed (never call on the audio thread).
    bool readFloat (juce::AudioFormatReader&, int numChannels, juce::int64 pos, int n, juce::AudioBuffer<float>& scratch, float* const* dest);
}
}
