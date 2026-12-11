#include "WavMetadata.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <map>

namespace swellkeys
{
namespace
{
juce::uint32 le32 (const juce::uint8* p) { return (juce::uint32) p[0] | ((juce::uint32) p[1] << 8) | ((juce::uint32) p[2] << 16) | ((juce::uint32) p[3] << 24); }
juce::uint16 le16 (const juce::uint8* p) { return (juce::uint16) (p[0] | (p[1] << 8)); }
juce::uint32 be32 (const juce::uint8* p) { return ((juce::uint32) p[0] << 24) | ((juce::uint32) p[1] << 16) | ((juce::uint32) p[2] << 8) | (juce::uint32) p[3]; }
juce::uint16 be16 (const juce::uint8* p) { return (juce::uint16) ((p[0] << 8) | p[1]); }

double ieee80 (const juce::uint8* b)   // AIFF sample rate
{
    const int expon = ((b[0] & 0x7f) << 8) | b[1];
    const juce::uint64 mant = ((juce::uint64) be32 (b + 2) << 32) | be32 (b + 6);
    if (expon == 0 && mant == 0) return 0;
    const double f = std::ldexp ((double) mant, expon - 16383 - 63);
    return (b[0] & 0x80) ? -f : f;
}

SampleFileInfo readWav (juce::FileInputStream& in)
{
    SampleFileInfo info;
    info.container = "WAV";
    juce::uint8 hdr[12];
    if (in.read (hdr, 12) != 12 || (memcmp (hdr, "RIFF", 4) != 0 && memcmp (hdr, "RF64", 4) != 0) || memcmp (hdr + 8, "WAVE", 4) != 0)
    { info.error = "not a RIFF/WAVE file"; return info; }
    const bool rf64 = memcmp (hdr, "RF64", 4) == 0;
    juce::int64 ds64Data = -1;
    bool haveFmt = false, haveData = false;
    juce::int64 dataBytes = 0;
    int blockAlign = 0;

    while (! in.isExhausted())
    {
        juce::uint8 ch[8];
        if (in.read (ch, 8) != 8) break;
        juce::int64 size = le32 (ch + 4);
        const juce::String id ((const char*) ch, 4);
        // RF64: the data chunk's 32-bit size is a placeholder, the real size is in ds64. Chunks after
        // data (smpl, inst...) are still read.
        if (id == "data" && rf64 && ds64Data >= 0) size = ds64Data;
        const auto next = in.getPosition() + size + (size & 1);
        if (id == "ds64" && size >= 28)
        {
            juce::uint8 b[28] {};
            if (in.read (b, 28) == 28)
                ds64Data = (juce::int64) le32 (b + 8) | ((juce::int64) le32 (b + 12) << 32);
        }
        else if (id == "fmt " && size >= 16)
        {
            juce::uint8 b[40] {};
            const auto want = (int) juce::jmin<juce::int64> (size, 40);
            if (in.read (b, want) != want) break;
            int format = le16 (b);
            info.numChannels = le16 (b + 2);
            info.sampleRate = le32 (b + 4);
            blockAlign = le16 (b + 12);
            info.bitsPerSample = le16 (b + 14);
            if (format == 0xFFFE && size >= 40) format = le16 (b + 24);   // WAVE_FORMAT_EXTENSIBLE sub-format
            info.isFloat = (format == 3);
            haveFmt = (format == 1 || format == 3);
            if (! haveFmt) info.error = "unsupported WAV encoding " + juce::String (format);
        }
        else if (id == "data")
        {
            dataBytes = size;
            haveData = true;
        }
        else if (id == "smpl" && size >= 36)
        {
            // Only the header and the first loop are used: a fixed, zeroed buffer whatever the declared size.
            juce::uint8 b[36 + 24] {};
            const auto want = (int) juce::jmin<juce::int64> (size, (juce::int64) sizeof (b));
            if (in.read (b, want) != want) break;
            info.unityNote = (int) le32 (b + 12);
            info.fineTuneCents = (double) le32 (b + 16) / 4294967296.0 * 100.0;   // fraction of a semitone
            const auto loops = le32 (b + 28);
            if (loops > 0 && size >= 36 + 24)
            {
                info.loopType = (int) le32 (b + 36 + 4);
                info.loopStart = le32 (b + 36 + 8);
                info.loopEnd = (juce::int64) le32 (b + 36 + 12) + 1;   // smpl end is inclusive
                info.hasLoop = info.loopEnd > info.loopStart + 1;
            }
        }
        else if (id == "inst" && size >= 7)
        {
            juce::uint8 b[7] {};
            if (in.read (b, 7) != 7) break;
            if (info.unityNote < 0) info.unityNote = b[0];
            if (info.fineTuneCents == 0) info.fineTuneCents = -(double) (juce::int8) b[1];   // inst = correction to apply, we store the recorded offset
            info.lowKey = b[3]; info.highKey = b[4]; info.lowVel = b[5]; info.highVel = b[6];
        }
        if (! in.setPosition (next)) break;
    }
    if (! haveFmt || ! haveData || info.numChannels <= 0 || blockAlign <= 0 || info.sampleRate <= 0)
    {
        if (info.error.isEmpty()) info.error = "missing fmt or data chunk";
        return info;
    }
    info.numFrames = dataBytes / blockAlign;
    info.ok = true;
    return info;
}

SampleFileInfo readAiff (juce::FileInputStream& in)
{
    SampleFileInfo info;
    info.container = "AIFF";
    juce::uint8 hdr[12];
    if (in.read (hdr, 12) != 12 || memcmp (hdr, "FORM", 4) != 0 || (memcmp (hdr + 8, "AIFF", 4) != 0 && memcmp (hdr + 8, "AIFC", 4) != 0))
    { info.error = "not an AIFF file"; return info; }
    bool haveComm = false;
    std::map<int, juce::int64> markers;
    int sustainMode = 0, beginMarker = 0, endMarker = 0;
    while (! in.isExhausted())
    {
        juce::uint8 ch[8];
        if (in.read (ch, 8) != 8) break;
        const juce::int64 size = be32 (ch + 4);
        const auto next = in.getPosition() + size + (size & 1);
        const juce::String id ((const char*) ch, 4);
        if (id == "COMM" && size >= 18)
        {
            juce::uint8 b[22] {};
            const auto want = (int) juce::jmin<juce::int64> (size, 22);
            if (in.read (b, want) != want) break;
            info.numChannels = be16 (b);
            info.numFrames = be32 (b + 2);
            info.bitsPerSample = be16 (b + 6);
            info.sampleRate = ieee80 (b + 8);
            if (size >= 22 && memcmp (hdr + 8, "AIFC", 4) == 0)
                info.isFloat = memcmp (b + 18, "fl32", 4) == 0 || memcmp (b + 18, "FL32", 4) == 0;
            haveComm = true;
        }
        else if (id == "INST" && size >= 20)
        {
            juce::uint8 b[20] {};
            if (in.read (b, 20) != 20) break;
            info.unityNote = b[0];
            info.fineTuneCents = -(double) (juce::int8) b[1];
            info.lowKey = b[2]; info.highKey = b[3]; info.lowVel = b[4]; info.highVel = b[5];
            sustainMode = be16 (b + 8); beginMarker = be16 (b + 10); endMarker = be16 (b + 12);
        }
        else if (id == "MARK" && size >= 2 && size <= 65536)   // a real marker chunk is tiny; refuse absurd sizes
        {
            juce::HeapBlock<juce::uint8> b ((size_t) size, true);
            if (in.read (b, (int) size) != (int) size) break;
            int n = be16 (b), pos = 2;
            while (n-- > 0 && pos + 7 <= size)
            {
                const int markId = be16 (b + pos);
                markers[markId] = be32 (b + pos + 2);
                const int len = b[pos + 6];
                pos += 7 + len + ((len + 1) & 1);   // pstring padded to even total
            }
        }
        if (! in.setPosition (next)) break;
    }
    if (sustainMode != 0 && markers.count (beginMarker) && markers.count (endMarker))
    {
        info.loopStart = markers[beginMarker];
        info.loopEnd = markers[endMarker];
        info.loopType = sustainMode == 2 ? 1 : 0;
        info.hasLoop = info.loopEnd > info.loopStart + 1;
    }
    info.ok = haveComm && info.numChannels > 0 && info.sampleRate > 0;
    if (! info.ok) info.error = "missing COMM chunk";
    return info;
}
}

bool isSupportedAudioFile (const juce::File& f)
{
    if (f.getFileName().startsWith ("._") || f.getFileName().startsWith (".")) return false;   // macOS resource forks on exFAT
    return f.hasFileExtension ("wav;wave;aif;aiff;aifc;flac");
}

SampleFileInfo readSampleFileInfo (const juce::File& file)
{
    juce::FileInputStream in (file);
    if (! in.openedOk()) { SampleFileInfo i; i.error = "cannot open file"; return i; }
    if (file.hasFileExtension ("wav;wave")) return readWav (in);
    if (file.hasFileExtension ("aif;aiff;aifc")) return readAiff (in);
    if (file.hasFileExtension ("flac"))
    {
        // FLAC: JUCE's reader gives format and length; mapping comes from the file name.
        SampleFileInfo info;
        info.container = "FLAC";
        juce::FlacAudioFormat flac;
        std::unique_ptr<juce::AudioFormatReader> r (flac.createReaderFor (new juce::FileInputStream (file), true));
        if (r == nullptr) { info.error = "unreadable FLAC"; return info; }
        info.numChannels = (int) r->numChannels; info.bitsPerSample = (int) r->bitsPerSample;
        info.sampleRate = r->sampleRate; info.numFrames = r->lengthInSamples; info.ok = true;
        return info;
    }
    SampleFileInfo i; i.error = "unsupported format"; return i;
}
}
