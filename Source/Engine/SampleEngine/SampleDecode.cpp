#include "SampleDecode.h"
#include <cmath>

namespace swellkeys::decode
{
bool readInt16 (juce::AudioFormatReader& reader, int numCh, juce::int64 pos, int n, int* scratch, juce::int16* const* dest)
{
    int* ints[2] = { scratch, scratch + n };
    if (! reader.read (ints, numCh, pos, n, false)) return false;
    for (int c = 0; c < numCh; ++c)
        for (int i = 0; i < n; ++i)
            dest[c][i] = (juce::int16) (ints[c][i] >> 16);   // JUCE returns left-justified 32-bit ints
    return true;
}

bool readFloat (juce::AudioFormatReader& reader, int numCh, juce::int64 pos, int n, juce::AudioBuffer<float>& scratch, float* const* dest)
{
    // The buffer must have exactly numCh channels: read() decides which file channels to use from it.
    scratch.setSize (numCh, n, false, false, true);
    if (! reader.read (&scratch, 0, n, pos, true, numCh > 1)) return false;
    for (int c = 0; c < numCh; ++c)
    {
        const auto* s = scratch.getReadPointer (c);
        for (int i = 0; i < n; ++i)
            dest[c][i] = std::isfinite (s[i]) ? juce::jlimit (-4.0f, 4.0f, s[i]) : 0.0f;   // sanitise corrupt floats
    }
    return true;
}
}
