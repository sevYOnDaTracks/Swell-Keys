#include "InstrumentLoader.h"
#include "SampleAnalysis.h"
#include "SampleDecode.h"
#include "../VoiceManager/Envelope.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>
#include <map>

namespace swellkeys
{
namespace
{
constexpr juce::int64 kMaxFrames = (juce::int64) 48000 * 60 * 10;   // > 10 minutes: not a keyboard sample, refused
constexpr juce::int64 kStreamMarginFrames = 4096;                   // streaming less than this after the preload is not worth a channel

// Decodes frames [0, framesToKeep) of the reader into 'out' (framesToKeep <= file length). When 'analysisCopy' is
// given it receives the same frames as float for the analysis.
bool decodeFrames (juce::AudioFormatReader& reader, SampleData& out, juce::int64 framesToKeep, std::vector<std::vector<float>>* analysisCopy)
{
    const int numCh = decode::channelsFor (reader);
    out.numChannels = numCh;
    out.numFrames = framesToKeep;
    out.sampleRate = reader.sampleRate;
    out.isInt16 = decode::storesInt16 (reader);
    const auto total = (size_t) out.stride() * (size_t) numCh;
    if (out.isInt16) out.i16.calloc (total); else out.f32.calloc (total);
    if (analysisCopy != nullptr) analysisCopy->assign ((size_t) numCh, std::vector<float> ((size_t) framesToKeep));

    constexpr int chunk = 65536;
    juce::AudioBuffer<float> fbuf (numCh, chunk);
    juce::HeapBlock<int> ibuf ((size_t) chunk * 2);
    for (juce::int64 pos = 0; pos < framesToKeep; pos += chunk)
    {
        const int n = (int) juce::jmin<juce::int64> (chunk, framesToKeep - pos);
        if (out.isInt16)
        {
            juce::int16* d[2];
            for (int c = 0; c < numCh; ++c) d[c] = out.i16.get() + (size_t) c * (size_t) out.stride() + SampleData::kPadBefore + (size_t) pos;
            if (! decode::readInt16 (reader, numCh, pos, n, ibuf.get(), d)) return false;
            if (analysisCopy != nullptr)
                for (int c = 0; c < numCh; ++c)
                    for (int i = 0; i < n; ++i) (*analysisCopy)[(size_t) c][(size_t) (pos + i)] = (float) d[c][i] * (1.0f / 32768.0f);
        }
        else
        {
            float* d[2];
            for (int c = 0; c < numCh; ++c) d[c] = out.f32.get() + (size_t) c * (size_t) out.stride() + SampleData::kPadBefore + (size_t) pos;
            if (! decode::readFloat (reader, numCh, pos, n, fbuf, d)) return false;
            if (analysisCopy != nullptr)
                for (int c = 0; c < numCh; ++c) std::copy (d[c], d[c] + n, (*analysisCopy)[(size_t) c].begin() + pos);
        }
    }
    out.startFrame = 0;
    out.endFrame = framesToKeep;
    return true;
}

// Keeps only frames [0, keep) of a fully decoded sample (same values, smaller block).
void shrinkTo (SampleData& d, juce::int64 keep)
{
    SampleData small;
    small.isInt16 = d.isInt16;
    small.numChannels = d.numChannels;
    small.numFrames = keep;
    const auto total = (size_t) small.stride() * (size_t) d.numChannels;
    if (d.isInt16) small.i16.calloc (total); else small.f32.calloc (total);
    for (int c = 0; c < d.numChannels; ++c)
    {
        const auto from = (size_t) c * (size_t) d.stride() + SampleData::kPadBefore;
        const auto to = (size_t) c * (size_t) small.stride() + SampleData::kPadBefore;
        if (d.isInt16) std::copy (d.i16.get() + from, d.i16.get() + from + (size_t) keep, small.i16.get() + to);
        else           std::copy (d.f32.get() + from, d.f32.get() + from + (size_t) keep, small.f32.get() + to);
    }
    d.i16 = std::move (small.i16);
    d.f32 = std::move (small.f32);
    d.numFrames = keep;
}

bool loopIsUsable (const SampleFileInfo& info, juce::int64 startFrame, juce::int64 totalFrames)
{
    return info.hasLoop && info.loopType == 0 /* only forward loops are supported yet */ && info.loopEnd <= totalFrames
        && info.loopStart >= startFrame && info.loopEnd - info.loopStart >= 16;
}

juce::int64 playbackStart (const LoadOptions& opt, const SampleAnalysis& a, juce::int64 totalFrames)
{
    return opt.trimLeadingSilence ? juce::jlimit<juce::int64> (0, juce::jmax<juce::int64> (0, totalFrames - 16), a.onsetFrame) : 0;
}
}

namespace
{
bool streamsInstrument (const InstrumentEntry& entry, const LoadOptions& opt)
{
    return opt.streaming == StreamingMode::always
        || (opt.streaming == StreamingMode::automatic && estimateDecodedBytes (entry) > opt.streamAboveBytes);
}

juce::int64 basePreload (const LoadOptions& opt) { return juce::jmax (256, opt.preloadFrames); }

// Frames kept in RAM after the playback start of a streamed sample.
juce::int64 residentAfterStart (const LoadOptions& opt, double seconds, double sampleRate)
{
    const auto preload = basePreload (opt);
    return seconds > 0.0 ? juce::jmax (preload, (juce::int64) std::ceil (seconds * sampleRate)) : preload;
}
}

juce::int64 reverseResidentExtraBytes (const InstrumentEntry& entry, const LoadOptions& opt, double seconds)
{
    if (! streamsInstrument (entry, opt) || seconds <= 0.0) return 0;
    const auto preload = basePreload (opt);
    juce::int64 extra = 0;
    for (auto& s : entry.samples)
    {
        const auto& info = s.info;
        if (s.rootNote < 0 || info.numFrames <= 0 || info.sampleRate <= 0) continue;
        const auto total = info.numFrames;
        // Unknown onset: 0 (an upper bound of the extra frames).
        const auto start = s.analysis.done ? playbackStart (opt, s.analysis, total) : (juce::int64) 0;
        if (loopIsUsable (info, start, total) || total <= start + preload + kStreamMarginFrames) continue;   // in RAM anyway
        const auto keep = juce::jmin (total - start, residentAfterStart (opt, seconds, info.sampleRate));
        const int bytesPerFrame = juce::jlimit (1, 2, info.numChannels) * ((info.isFloat || info.bitsPerSample > 16) ? 4 : 2);
        extra += juce::jmax<juce::int64> (0, keep - preload) * bytesPerFrame;
    }
    return extra;
}

double reverseResidentSecondsFor (const InstrumentEntry& entry, const LoadOptions& opt)
{
    const double wanted = std::isfinite (opt.reverseResidentSeconds) ? opt.reverseResidentSeconds : 0.0;
    if (wanted <= 0.0) return 0.0;
    const auto budget = juce::jmax<juce::int64> (0, opt.reverseResidentBudgetBytes);
    if (wanted <= kMinReverseResidentSeconds || reverseResidentExtraBytes (entry, opt, wanted) <= budget) return wanted;
    // Memory guard: the largest length (to 1 ms) whose extra RAM fits the budget, never below 1.5 s.
    double lo = kMinReverseResidentSeconds, hi = wanted;
    if (reverseResidentExtraBytes (entry, opt, lo) > budget) return lo;
    while (hi - lo > 0.001)
    {
        const double mid = 0.5 * (lo + hi);
        if (reverseResidentExtraBytes (entry, opt, mid) <= budget) lo = mid; else hi = mid;
    }
    return lo;
}

namespace
{
// Adds one voice to outL / outR from output frame 'from' on: linear interpolation from 'startPos', 'ramp' = the start
// of the default envelope (then full level). Reads l / r up to index 'last' + 1.
template <typename T>
void addVoice (const T* l, const T* r, float scale, double startPos, double inc, juce::int64 last, bool looping,
               juce::int64 loopStart, juce::int64 loopEnd, int from, const std::vector<float>& ramp, float* outL, float* outR, int length) noexcept
{
    double pos = startPos;
    for (int t = from; t < length; ++t, pos += inc)
    {
        if (looping && pos >= (double) loopEnd)
            pos = (double) loopStart + std::fmod (pos - (double) loopStart, (double) (loopEnd - loopStart));
        const auto idx = (juce::int64) pos;
        if (idx >= last) break;
        const auto age = (size_t) (t - from);
        const float g = age < ramp.size() ? scale * ramp[age] : scale;
        const float frac = (float) (pos - (double) idx);
        const float l0 = (float) l[idx], r0 = (float) r[idx];
        outL[t] += g * (l0 + frac * ((float) l[idx + 1] - l0));
        outR[t] += g * (r0 + frac * ((float) r[idx + 1] - r0));
    }
}

// Frames [startFrame, startFrame + frames) of a streamed sample as float: the resident part from RAM, the rest decoded
// from its file with the same conversion as the streamer (SampleDecode.h). A file that cannot be read (or changed
// since the load) leaves zeros after the resident part.
void readStreamed (const SampleData& s, juce::int64 frames, std::vector<float>& l, std::vector<float>& r)
{
    frames = juce::jmax<juce::int64> (0, juce::jmin (frames, s.endFrame - s.startFrame));
    l.assign ((size_t) frames + 2, 0.0f);
    r.assign ((size_t) frames + 2, 0.0f);
    const float scale = s.isInt16 ? 1.0f / 32768.0f : 1.0f;
    juce::int64 f = 0;
    for (; f < frames && s.startFrame + f < s.numFrames; ++f)
    {
        const auto j = s.startFrame + f;
        l[(size_t) f] = s.isInt16 ? scale * (float) s.channel16 (0)[j] : s.channel32 (0)[j];
        r[(size_t) f] = s.isInt16 ? scale * (float) s.channel16 (1)[j] : s.channel32 (1)[j];
    }
    if (f >= frames || s.stream == nullptr) return;
    const auto& src = *s.stream;
    if (src.file.getSize() != src.fileSize || src.file.getLastModificationTime().toMilliseconds() != src.modTime) return;
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (src.file));
    if (reader == nullptr || decode::channelsFor (*reader) != s.numChannels || decode::storesInt16 (*reader) != s.isInt16) return;
    const int n = (int) (frames - f);
    const auto pos = s.startFrame + f;
    if (s.isInt16)
    {
        std::vector<juce::int16> a ((size_t) n), b ((size_t) n);
        std::vector<int> scratch ((size_t) n * 2);
        juce::int16* d[2] = { a.data(), s.numChannels > 1 ? b.data() : a.data() };
        if (! decode::readInt16 (*reader, s.numChannels, pos, n, scratch.data(), d)) return;
        for (int i = 0; i < n; ++i) { l[(size_t) (f + i)] = scale * (float) d[0][i]; r[(size_t) (f + i)] = scale * (float) d[1][i]; }
    }
    else
    {
        juce::AudioBuffer<float> scratch;
        std::vector<float> a ((size_t) n), b ((size_t) n);
        float* d[2] = { a.data(), s.numChannels > 1 ? b.data() : a.data() };
        if (! decode::readFloat (*reader, s.numChannels, pos, n, scratch, d)) return;
        for (int i = 0; i < n; ++i) { l[(size_t) (f + i)] = d[0][i]; r[(size_t) (f + i)] = d[1][i]; }
    }
}
}

std::vector<LoudGesture> loudPlayingGestures()
{
    // Gestures: two-hand chords (open left hand + close right hand, major and minor) on every root of the two lower
    // octaves; ten adjacent keys (palm / forearm cluster) anywhere in the middle register; pedalled arpeggios over
    // four octaves, a note every 40 ms. Each is followed long enough (1.25 s) for slow attacks and sustained sounds
    // whose partials drift into phase to reach their peak.
    constexpr double rate = LoudGesture::kRate;
    const int hold = (int) (1.25 * rate), arpStep = (int) (0.04 * rate);
    std::vector<LoudGesture> gestures;
    const int shapes[2][10] = { { 0, 7, 12, 16, 19, 24, 28, 31, 36, 40 }, { 0, 7, 12, 15, 19, 24, 27, 31, 36, 39 } };
    for (auto& shape : shapes)
        for (int base = 28; base <= 48; ++base)
        {
            LoudGesture g { {}, hold };
            for (int iv : shape) g.notes.push_back ({ base + iv, 0 });
            gestures.push_back (std::move (g));
        }
    for (int base = 48; base <= 75; ++base)
    {
        LoudGesture g { {}, hold };
        for (int k = 0; k < 10; ++k) g.notes.push_back ({ base + k, 0 });
        gestures.push_back (std::move (g));
    }
    for (int base = 28; base <= 48; base += 4)
    {
        LoudGesture g { {}, 15 * arpStep + hold };
        const int tones[] = { 0, 4, 7 };
        for (int i = 0; i < 16; ++i) g.notes.push_back ({ base + 12 * (i / 3) + tones[i % 3], i * arpStep });
        gestures.push_back (std::move (g));
    }
    return gestures;
}

float estimateLoudPlayingPeakDb (const Instrument& inst) { return estimateGesturePeakDb (inst, loudPlayingGestures()); }

float estimateGesturePeakDb (const Instrument& inst, const std::vector<LoudGesture>& gestures)
{
    // Short renders of what a pianist plays loud, at velocity 127, straight from the decoded samples: the key map,
    // layered zones and round robins choose the samples exactly as the voices do; the default envelope (its 0.3 ms
    // minimum attack, then flat at full level), linear interpolation at 48 kHz (the engine uses Hermite interpolation
    // at the host rate: Tests/LevelTests.cpp checks the rendered peaks against this estimate at 48 kHz and between
    // 44.1, 48 and 96 kHz). Streamed samples are read past their resident part from their files, so RAM, streamed and
    // cached loads agree whatever the preload setting.
    constexpr double rate = LoudGesture::kRate;

    // Round robins: every step of the rotation (all keys on the same step), up to four.
    int cand[KeyMap::kMaxCandidates];
    int rotations = 1;
    for (int k = 0; k < 128; ++k)
    {
        const int n = inst.keyMap.find (inst.zones, k, 127, false, cand);
        for (int i = 0; i < n; ++i)
            if (inst.zones[(size_t) cand[i]].roundRobin > 0) rotations = juce::jmax (rotations, juce::jmin (4, n));
    }

    // The voices of every gesture: zone, playback increment, start frame in the gesture.
    struct Voice { int zone; int gesture; int at; double inc; };
    std::vector<Voice> voices;
    for (int rotation = 0; rotation < rotations; ++rotation)
        for (int gi = 0; gi < (int) gestures.size(); ++gi)
            for (auto& note : gestures[(size_t) gi].notes)
            {
                if (! juce::isPositiveAndBelow (note.key, 128) || note.at < 0) continue;
                const int n = inst.keyMap.find (inst.zones, note.key, 127, false, cand);
                bool rr = false;
                for (int i = 0; i < n; ++i) rr |= inst.zones[(size_t) cand[i]].roundRobin > 0;
                for (int i = 0; i < n; ++i)
                {
                    if (rr && i != rotation % n) continue;   // round robin: one candidate sounds, otherwise all (layers)
                    const auto& z = inst.zones[(size_t) cand[i]];
                    if (! juce::isPositiveAndBelow (z.sampleIndex, (int) inst.samples.size())) continue;
                    const auto& s = inst.samples[(size_t) z.sampleIndex];
                    if (s.numFrames < 2 || s.numChannels <= 0 || s.sampleRate <= 0) continue;
                    const double inc = s.sampleRate / rate * std::exp2 (((double) (note.key - z.rootNote) - (double) z.tuneCents * 0.01) / 12.0);
                    voices.push_back ({ cand[i], gi + rotation * (int) gestures.size(), note.at, inc });
                }
            }

    // Streamed samples: the frames the gestures need, read once.
    std::map<int, std::pair<std::vector<float>, std::vector<float>>> streamed;
    {
        std::map<int, juce::int64> need;
        for (auto& v : voices)
        {
            const int si = inst.zones[(size_t) v.zone].sampleIndex;
            if (! inst.samples[(size_t) si].isStreamed()) continue;
            const auto frames = (juce::int64) std::ceil ((gestures[(size_t) v.gesture % gestures.size()].length - v.at) * v.inc) + 2;
            need[si] = juce::jmax (need[si], frames);
        }
        for (auto& [si, frames] : need)
        {
            auto& buf = streamed[si];
            readStreamed (inst.samples[(size_t) si], frames, buf.first, buf.second);
        }
    }

    std::vector<float> ramp;   // the default envelope's attack (Envelope::kMinAttack), as the voices play it
    {
        Envelope env;
        env.setSampleRate (rate);
        env.noteOn ({});
        for (float v = env.next(); v < 1.0f && ramp.size() < 4096; v = env.next()) ramp.push_back (v);
    }

    std::vector<float> outL, outR;
    float peak = 0.0f;
    size_t vi = 0;
    for (int g = 0; g < rotations * (int) gestures.size(); ++g)
    {
        const int length = gestures[(size_t) g % gestures.size()].length;
        outL.assign ((size_t) length, 0.0f);
        outR.assign ((size_t) length, 0.0f);
        for (; vi < voices.size() && voices[vi].gesture == g; ++vi)
        {
            const auto& v = voices[vi];
            const auto& s = inst.samples[(size_t) inst.zones[(size_t) v.zone].sampleIndex];
            if (s.isStreamed())
            {
                const auto& buf = streamed[inst.zones[(size_t) v.zone].sampleIndex];   // never loops
                addVoice (buf.first.data(), buf.second.data(), 1.0f, 0.0, v.inc, (juce::int64) buf.first.size() - 2, false, 0, 0,
                          v.at, ramp, outL.data(), outR.data(), length);
            }
            else
            {
                const bool looping = s.hasLoop && s.loopEnd - s.loopStart >= 2;
                const auto last = juce::jmin (s.numFrames, s.endFrame) - 1;
                if (s.isInt16) addVoice (s.channel16 (0), s.channel16 (1), 1.0f / 32768.0f, (double) s.startFrame, v.inc, last, looping, s.loopStart, s.loopEnd,
                                         v.at, ramp, outL.data(), outR.data(), length);
                else           addVoice (s.channel32 (0), s.channel32 (1), 1.0f, (double) s.startFrame, v.inc, last, looping, s.loopStart, s.loopEnd,
                                         v.at, ramp, outL.data(), outR.data(), length);
            }
        }
        for (int t = 0; t < length; ++t) peak = juce::jmax (peak, std::abs (outL[(size_t) t]), std::abs (outR[(size_t) t]));
    }
    return juce::Decibels::gainToDecibels (peak, -150.0f);
}

juce::int64 estimateDecodedBytes (const InstrumentEntry& entry)
{
    juce::int64 b = 0;
    for (auto& s : entry.samples)
        b += s.info.numFrames * juce::jlimit (1, 2, s.info.numChannels) * ((s.info.isFloat || s.info.bitsPerSample > 16) ? 4 : 2);
    return b;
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
    // brought to the target, limited so the loudest note and loud playing (see below) keep headroom.
    inst.levelGain = 1.0f; inst.levelGainDb = 0.0f;
    inst.loudnessDb = inst.loudPlayingPeakDb = -150.0f;
    inst.headroomCutDb = 0.0f;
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
            // Loud playing: chords, clusters and pedalled arpeggios add synchronous attacks (high crest factor
            // instruments: mallets, plucks), far above the single loudest note. Their estimated peak is capped a few
            // dB above the output limiter's ceiling: the limiter takes those dB off the attacks.
            const float loudPeak = estimateLoudPlayingPeakDb (inst);
            if (loudPeak > -150.0f && g > opt.maxLoudPlayingPeakDb - loudPeak)
            {
                inst.headroomCutDb = g - (opt.maxLoudPlayingPeakDb - loudPeak);
                g = opt.maxLoudPlayingPeakDb - loudPeak;
            }
            inst.levelGainDb = g;
            inst.levelGain = juce::Decibels::decibelsToGain (g);
            inst.loudnessDb = median + g;
            inst.loudPlayingPeakDb = loudPeak + g;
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

    // Streaming is decided per instrument (automatic: by its decoded size), then per sample (long enough, not looped).
    const bool streamInstrument = streamsInstrument (entry, opt);
    // Sample Reverse: a reverse-resident load keeps more of each streamed sample in RAM (reverse heads read RAM only).
    const double reverseSeconds = reverseResidentSecondsFor (entry, opt);
    inst->reverseResidentSeconds = reverseSeconds;
    auto residentFrames = [&] (double sampleRate) { return residentAfterStart (opt, reverseSeconds, sampleRate); };
    auto streamable = [&] (const SampleFileInfo& info, juce::int64 start, juce::int64 total, double sampleRate)
    {
        return streamInstrument && ! loopIsUsable (info, start, total) && total > start + residentFrames (sampleRate) + kStreamMarginFrames;
    };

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
        std::unique_ptr<juce::AudioFormatReader> reader;
        if (s.rootNote >= 0 && file.existsAsFile()) reader.reset (fm.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0 || reader->lengthInSamples > kMaxFrames)
        {
            inst->missingFiles.add (s.relativePath);
            continue;
        }
        const auto total = reader->lengthInSamples;

        SampleAnalysis a;
        bool fresh = true, ok = false, completed = false;
        juce::int64 start = 0;
        const double rate = reader->sampleRate;
        if (streamInstrument && s.analysis.done && streamable (s.info, playbackStart (opt, s.analysis, total), total, rate))
        {
            // Analysis cached by the index: only the resident part is read from the disk.
            a = s.analysis;
            fresh = false;
            start = playbackStart (opt, a, total);
            ok = decodeFrames (*reader, data, start + residentFrames (rate), nullptr);
            if (ok && a.usefulEndFrame <= 0)
            {
                // Index written before phase 5: the useful end is read from the end of the file (the tail only).
                a.usefulEndFrame = computeUsefulEndFromTail (*reader, a.peakDb);
                completed = a.usefulEndFrame > 0;
            }
        }
        else
        {
            ok = decodeFrames (*reader, data, total, &copy);
            if (ok)
            {
                std::vector<const float*> chans;
                for (auto& c : copy) chans.push_back (c.data());
                a = analyseSample (chans.data(), (int) chans.size(), total, data.sampleRate, s.rootNote);
                start = playbackStart (opt, a, total);
                if (streamable (s.info, start, total, rate)) shrinkTo (data, start + residentFrames (rate));
            }
        }
        copy.clear();
        if (! ok)
        {
            inst->missingFiles.add (s.relativePath);
            continue;
        }
        if (fresh || completed) result.analyses.emplace_back (s.relativePath, a);

        data.startFrame = start;
        data.endFrame = total;
        data.usefulEndFrame = juce::jlimit<juce::int64> (0, total, a.usefulEndFrame);
        if (data.numFrames < total)
        {
            auto src = StreamSource::Ptr (new StreamSource());
            src->file = file;
            src->fileSize = file.getSize();
            src->modTime = file.getLastModificationTime().toMilliseconds();
            src->totalFrames = total;
            src->firstStreamedFrame = data.numFrames;
            src->numChannels = data.numChannels;
            src->isInt16 = data.isInt16;
            src->sampleRate = data.sampleRate;
            data.stream = src;
        }
        else if (loopIsUsable (s.info, start, total))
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
    if (inst->streamedSampleCount() > 0)
    {
        inst->streamer.emplace();
        (*inst->streamer)->ensureReady();   // first streamed instrument of the process: allocates the channels (not on the audio thread)
    }
    if (progress != nullptr) progress->store (1.0f);
    result.instrument = inst;
    return result;
}
}
