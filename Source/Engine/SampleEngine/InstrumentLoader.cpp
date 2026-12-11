#include "InstrumentLoader.h"
#include "SampleAnalysis.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>

namespace swellkeys
{
namespace
{
bool decode (juce::AudioFormatManager& fm, const juce::File& file, SampleData& out, std::vector<std::vector<float>>& analysisCopy)
{
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0) return false;
    const int numCh = (int) juce::jmin (2u, reader->numChannels);
    const auto frames = reader->lengthInSamples;
    if (frames > (juce::int64) 48000 * 60 * 10) return false;   // > 10 minutes: not a keyboard sample, refuse to load in RAM

    out.numChannels = numCh;
    out.numFrames = frames;
    out.sampleRate = reader->sampleRate;
    out.isInt16 = (! reader->usesFloatingPointData) && reader->bitsPerSample <= 16;
    const auto total = (size_t) out.stride() * (size_t) numCh;
    if (out.isInt16) out.i16.calloc (total); else out.f32.calloc (total);

    analysisCopy.assign ((size_t) numCh, std::vector<float> ((size_t) frames));
    constexpr int chunk = 65536;
    juce::AudioBuffer<float> fbuf (numCh, chunk);
    juce::HeapBlock<int> ibuf ((size_t) chunk * 2);
    for (juce::int64 pos = 0; pos < frames; pos += chunk)
    {
        const int n = (int) juce::jmin<juce::int64> (chunk, frames - pos);
        if (out.isInt16)
        {
            int* dest[2] = { ibuf.get(), ibuf.get() + chunk };
            if (! reader->read (dest, numCh, pos, n, false)) return false;
            for (int c = 0; c < numCh; ++c)
            {
                auto* d = out.i16.get() + (size_t) c * (size_t) out.stride() + SampleData::kPadBefore + (size_t) pos;
                for (int i = 0; i < n; ++i)
                {
                    const auto v = (juce::int16) (dest[c][i] >> 16);   // JUCE returns left-justified 32-bit ints
                    d[i] = v;
                    analysisCopy[(size_t) c][(size_t) (pos + i)] = (float) v * (1.0f / 32768.0f);
                }
            }
        }
        else
        {
            if (! reader->read (&fbuf, 0, n, pos, true, numCh > 1)) return false;
            for (int c = 0; c < numCh; ++c)
            {
                auto* d = out.f32.get() + (size_t) c * (size_t) out.stride() + SampleData::kPadBefore + (size_t) pos;
                const auto* s = fbuf.getReadPointer (c);
                for (int i = 0; i < n; ++i)
                {
                    const float v = std::isfinite (s[i]) ? juce::jlimit (-4.0f, 4.0f, s[i]) : 0.0f;   // sanitise corrupt floats
                    d[i] = v;
                    analysisCopy[(size_t) c][(size_t) (pos + i)] = v;
                }
            }
        }
    }
    out.startFrame = 0;
    out.endFrame = frames;
    return true;
}
}

void finaliseInstrument (Instrument& inst, const std::vector<int>& roots, const std::vector<int>& vels, const std::vector<int>& rrs,
                         const std::vector<bool>& release, const std::vector<float>& tunes, const std::vector<SampleAnalysis>& analyses,
                         const LoadOptions& opt)
{
    inst.zones.clear();
    std::vector<int> layerVel;
    for (size_t i = 0; i < inst.samples.size(); ++i)
    {
        if (roots[i] < 0) continue;
        Zone z;
        z.sampleIndex = (int) i;
        z.rootNote = roots[i];
        z.tuneCents = tunes[i];
        z.roundRobin = juce::jmax (0, rrs[i]);
        z.isRelease = release[i];
        inst.zones.push_back (z);
        layerVel.push_back (vels[i]);
    }
    KeyMap::assignRanges (inst.zones, layerVel, opt.maxStretchSemitones);
    inst.keyMap.build (inst.zones);

    inst.lowestRoot = 127; inst.highestRoot = 0;
    for (auto& z : inst.zones) if (! z.isRelease) { inst.lowestRoot = juce::jmin (inst.lowestRoot, z.rootNote); inst.highestRoot = juce::jmax (inst.highestRoot, z.rootNote); }

    // Loudness matching: median attack RMS of the notes in the middle of the keyboard (C3..C6, C4 = 60),
    // brought to the target, limited so the loudest note keeps headroom.
    inst.levelGain = 1.0f; inst.levelGainDb = 0.0f;
    if (opt.loudnessMatch)
    {
        std::vector<float> mid, all;
        float maxPeak = -150.0f;
        for (size_t i = 0; i < inst.samples.size() && i < analyses.size(); ++i)
        {
            if (roots[i] < 0 || release[i] || ! analyses[i].done) continue;
            all.push_back (analyses[i].attackRmsDb);
            if (roots[i] >= 48 && roots[i] <= 84) mid.push_back (analyses[i].attackRmsDb);
            maxPeak = juce::jmax (maxPeak, analyses[i].peakDb);
        }
        auto& v = mid.size() >= 3 ? mid : all;
        if (! v.empty())
        {
            std::nth_element (v.begin(), v.begin() + (long) v.size() / 2, v.end());
            const float median = v[v.size() / 2];
            float g = juce::jlimit (-opt.maxGainDb, opt.maxGainDb, opt.targetAttackRmsDb - median);
            g = juce::jmin (g, opt.maxPeakAfterGainDb - maxPeak);
            inst.levelGainDb = g;
            inst.levelGain = juce::Decibels::decibelsToGain (g);
        }
    }
}

LoadResult loadInstrument (const InstrumentEntry& entry, const juce::File& root, const LoadOptions& opt,
                           std::function<bool()> cancel, std::atomic<float>* progress)
{
    LoadResult result;
    auto inst = Instrument::Ptr (new Instrument());
    inst->id = entry.id;
    inst->displayName = entry.displayName;
    inst->categoryDisplay = entry.categoryDisplay;

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    std::vector<int> roots, vels, rrs;
    std::vector<bool> rel;
    std::vector<float> tunes;
    std::vector<SampleAnalysis> analyses;
    std::vector<std::vector<float>> copy;
    const auto n = entry.samples.size();
    for (size_t i = 0; i < n; ++i)
    {
        if (cancel && cancel()) { result.error = "cancelled"; return result; }
        const auto& s = entry.samples[i];
        if (progress != nullptr) progress->store ((float) i / (float) juce::jmax<size_t> (1, n));
        const auto file = root.getChildFile (s.relativePath);
        SampleData data;
        data.relativePath = s.relativePath;
        if (s.rootNote < 0 || ! file.existsAsFile() || ! decode (fm, file, data, copy))
        {
            inst->missingFiles.add (s.relativePath);
            continue;
        }
        std::vector<const float*> chans;
        for (auto& c : copy) chans.push_back (c.data());
        auto a = analyseSample (chans.data(), (int) chans.size(), data.numFrames, data.sampleRate, s.rootNote);
        result.analyses.emplace_back (s.relativePath, a);

        if (opt.trimLeadingSilence) data.startFrame = juce::jlimit<juce::int64> (0, juce::jmax<juce::int64> (0, data.numFrames - 16), a.onsetFrame);
        data.endFrame = data.numFrames;
        if (s.info.hasLoop && s.info.loopType == 0 /* only forward loops are supported yet */ && s.info.loopEnd <= data.numFrames && s.info.loopStart >= data.startFrame && s.info.loopEnd - s.info.loopStart >= 16)
        {
            data.hasLoop = true; data.loopStart = s.info.loopStart; data.loopEnd = s.info.loopEnd;
        }
        inst->samples.push_back (std::move (data));
        roots.push_back (s.rootNote);
        vels.push_back (s.velocity);
        rrs.push_back (s.roundRobin);
        rel.push_back (s.isRelease);
        tunes.push_back ((float) s.info.fineTuneCents);   // recorded pitch above the root, in cents
        analyses.push_back (a);
    }
    if (inst->samples.empty())
    {
        result.error = entry.samples.empty() ? "no playable samples" : "no sample could be read (library moved or disk missing?)";
        return result;
    }
    finaliseInstrument (*inst, roots, vels, rrs, rel, tunes, analyses, opt);
    if (progress != nullptr) progress->store (1.0f);
    result.instrument = inst;
    return result;
}
}
