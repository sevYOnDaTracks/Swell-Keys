# Swell Keys, Phase 5: REVERSE design contract

> **Withdrawn (December 11, 2026, owner decision after testing the phase 5 build): "enlève reverse reverb et le reverse
> aussi, laisse juste ça comme ça, on va pas complexifier le truc".** Sample Reverse, the Tempo Reverse FX, the Reverse
> Reverb, the Reverse page, the page tabs and the banner's playback control were removed from the code, with their
> tests and the `--reverse` render. Kept, because the owner likes the new ergonomics: the compact horizontal FX rack
> (§6.2) with the Delay and Reverb modules and their detail editors, the two modules sharing the rack's whole width.
> The parameter ids `rvs*`, `rfx*`, `rrv*` and version hint 3 are retired and never reused; states that contain them
> load with those values ignored. This document is kept for history only: it no longer describes the product.

Status: binding for the scaffold and for packages A, B, C and D.
Base: `main` at `cfdce9f` **plus the output level work that is still uncommitted in the working tree** (`Tests/LevelTests.cpp`, the `runLevelTests` declaration and call, the CMake entry). That work must be committed or merged before the scaffold branch is cut. The scaffold must not drop or rewrite it. (See §9: the scaffold branch was cut from `cfdce9f` without it.)
Language: code, comments and UI strings in English (as today). This document is in English (the scaffold task asked for English; the contract had said French).
Rules from earlier phases still apply:
- no fake feature (a control exists only if it really works);
- no disk access, allocation or blocking lock on the audio thread;
- library files are never written;
- nothing hard-coded about instruments or categories;
- the owner's Delay/Reverb defaults (both ON at a light setting) are untouched;
- CPU numbers are measured and reported, never promised.

---

## 0. Decisions at a glance

| Topic | Decision |
|---|---|
| Sample Reverse | Inside `Voice`. Modes Forward / Reverse / Ping-Pong. One reverse read head plus an optional forward head (Mix). Reverse heads read **RAM only**. Settings are latched at note-on, except Mix (smoothed live). Release-trigger samples always play forward. |
| Reverse window | Runs from `startFrame` (the existing leading-onset skip) to `usefulEndFrame`. `usefulEndFrame` is a new trailing analysis: last frame ≥ −60 dB relative to the peak, plus 10 ms. Start/End % pick a window inside it. Reverse Length (free or tempo-synced) is measured back from the attack point. |
| Streamed instruments | The processor asks for a *reverse-resident* version of the instrument: the resident block grows to `startFrame + 8 s`, scaled down under a 1 GiB budget. Until it arrives, reverse voices clamp to what is already resident. The audio thread never waits or blocks. `DiskStreamer` is unchanged. |
| Index cache | Additive key `"uend"` per sample analysis. The index `formatVersion` stays 1, so the shipped 0.2 build does not throw away the user's manual root corrections. The loader computes a missing `uend`. |
| Tempo Reverse FX | Buffered: segment *k* plays segment *k−1* backwards. Grid locked to the DAW bars when Sync is on and the transport plays; otherwise free-running, or anchored on the note when Continuous is off. Segments at most 16 s, BPM limited to 30–300. **Latency 0 by default** (the reversed audio is honestly one segment late). An optional **Grid Align** really reports latency = one segment (at most 4 s) and delays the dry path to match. |
| Reverse Reverb | A real reverse reverb: zero-latency `juce::dsp::Convolution` (NonUniform, head 1024) with a generated, stereo-decorrelated, rising noise IR. The IR is built on its own worker thread and swapped by JUCE's crossfade. Post-swell: it rises after each note, then cuts. **No pre-swell mode** (it would need the future). |
| Chain order | voices (Sample Reverse) → Tempo Reverse → Delay → Reverse Reverb → Reverb → master volume. |
| Latency | 0, except Tempo Reverse with Grid Align on. Set from the message thread only. |
| Parameters | Prefixes `rvs` (sample), `rfx` (tempo FX), `rrv` (reverse reverb). Version hint 3. Everything OFF / Forward by default. Mix 50 % for both reverse effects. Sample Reverse Mix 100 % (explained in §5). |
| UI | The main page's effects area becomes a **compact horizontal rack**: Reverse │ Delay │ Reverse Reverb │ Reverb, in signal order. Page tabs **Instrument │ Reverse**. The Reverse page covers the centre and right columns. A Forward/Reverse/Ping-Pong control sits in the instrument banner. |
| Ownership | Scaffold, then A (sample engine), B (Tempo Reverse), C (Reverse Reverb), D (UI) in parallel worktrees, each on distinct files. |

---

## 1. Sample Reverse (voice engine), package A

### 1.1 Definitions (all positions in sample frames of the source file)

- `windowLo = sample.startFrame`. This is the analysed leading onset (or 0 when `trimLeadingSilence` is off). The leading silence is therefore never played in reverse either.
- `usefulEnd = sample.usefulEndFrame` when it is greater than `startFrame + 64`. Otherwise use `sample.endFrame`.
- `residentLimit`:
  - RAM samples: `endFrame`;
  - streamed samples: `numFrames - 3` (the last Hermite tap must stay resident).
- `windowHi = min(usefulEnd, residentLimit)`.
- `L = windowHi - windowLo`.
- `segLo = windowLo + start% · L` (Start Position). This is the "attack point": the reverse ends here.
- `segTop = windowLo + end% · L` (End Position). If `end% < start% + 5`, use `start% + 5` (no parameter coupling; the Reverse page marks it red).
- `lenFrames`:
  - Free: `lengthSeconds · hostRate · inc0`;
  - Sync: `beatsFor(division) · 60 / bpm · hostRate · inc0`;
  - here `inc0` is the playback increment at note-on (`sample.sampleRate / hostRate · 2^((playedKey − root − tune/100 + fine + bend)/12)`). The reverse therefore lasts exactly *length* in host time, so a synced swell lands on the beat (when the note is played one length before it).
  - `Full` (length parameter at its maximum) means `segTop − segLo`.
- `segHi = min(segTop, segLo + lenFrames)`.
- If `segHi − segLo < 64` frames, the segment is invalid and the voice plays Forward. This is documented, not an error.
- Native sample loops (`hasLoop`) are ignored by the reverse head. The forward head keeps using them.

**Pure function, shared with the UI** (scaffold declares it, A implements it). The Reverse page draws exactly what the voice will read.

```cpp
// Source/Engine/ReverseEngine/SampleReverse.h
namespace swellkeys::reverse {
struct SampleReverseParams {           // filled by the processor every block, latched by the voice at note-on
    Mode mode = Mode::forward;
    float startPct = 0.0f, endPct = 100.0f;
    bool sync = false;
    float lengthSeconds = kDefaultLengthSeconds;   // >= kLengthFullSeconds - 0.05 means Full
    int division = kSampleDivisionDefault;         // index into kSampleDivisions (used when sync)
    float fadeInMs = 10.0f, fadeOutMs = 10.0f;
    bool loop = false;
    float crossfadeMs = 30.0f;
    float mix = 1.0f;                               // 0 = forward only .. 1 = reverse only (live, smoothed)
    double bpm = 120.0; int timeSigNum = 4, timeSigDen = 4;
};
struct Segment {
    bool valid = false;
    juce::int64 windowLo = 0, windowHi = 0;   // reversible window
    double segLo = 0.0, segHi = 0.0;          // what the reverse head reads (segHi -> segLo)
    bool clampedByResidency = false;           // streamed sample: window shortened to the resident part
};
double playbackIncrement (const SampleData&, const Zone&, int playedKey, float semis, double hostRate) noexcept;
Segment computeSegment (const SampleData&, const SampleReverseParams&, double inc0, double hostRate) noexcept;
}
```

### 1.2 Modes

- **Forward**: today's engine, bit-identical. No new code runs (one mode test per note-on only).
- **Reverse**: the head starts at `segHi` and moves backwards with increment −inc. It applies Fade In (host ms, from note-on) and Fade Out (host ms, ending exactly when the head reaches `segLo`; the ramp length is computed from the frames left divided by the current inc). Internally, at least 2 ms of fade in and 2 ms of fade out are always applied (click-free even with 0 ms).
  - Loop off: the head ends at `segLo`.
  - Loop on: when the head reaches `segLo + xfadeFrames`, a second head starts at `segHi` and the two crossfade with equal power over `crossfadeMs`. This repeats while the voice lives. Fade In applies only to the very first pass; Fade Out is not applied, the ADSR release ends the voice.
- **Ping-Pong**: the head goes backwards from `segHi` to `segLo` (the swell into the attack). At the turn it reflects (`pos = segLo + (segLo − (pos − inc))`, direction flips). This is continuous in value, no crossfade is needed. It then plays forward to `segHi`.
  - Loop off: it stops at `segHi`, with Fade Out ending there. Total length is 2 × segment.
  - Loop on: it bounces `segLo ↔ segHi` (reflection at both ends) until the release ends it.
  - Crossfade is unused (greyed in the UI).
  - Why backwards first: the player hears "swell into the hit, then the hit decaying out" over the same window. A forward-first bounce would end on a reversed swell into silence. Sampler-style loop ping-pong needs loop points that this library mostly does not have.
- **Mix** (Reverse and Ping-Pong only). Each voice has two read heads:
  - the reverse/ping-pong head (as above);
  - a **forward head** that plays the normal forward path from `startFrame`. This includes the native loop and **streaming** for streamed samples: the forward head is the only head that may use the voice's `DiskStreamer` channel.
  - Gains are equal-power: `gRev = sin(mix·π/2)`, `gFwd = cos(mix·π/2)`. The live parameter is smoothed per voice (20 ms one-pole).
  - At `mix = 1` the forward head is not rendered at all; at `mix = 0` the reverse head is not rendered (output equals Forward mode).
  - A head that finishes stops contributing. The voice ends when every head that contributes has finished, or when the envelope ends.
  - **Cost:** one Hermite read per head per sample.
    - Mix 100 %: about the same cost as forward.
    - 0 < Mix < 100: about 2×.
    - During a loop crossfade: one extra head.
    - The polyphony count does not change (heads live inside one voice).
- If the voice is not given a stream channel (as today), the forward head plays the resident part and fades out, as today.

### 1.3 Interactions

- **ADSR** is applied on top of the head mix, exactly as now (attack, decay, sustain, release, retrigger, steal fades).
- **Velocity**: same gain and same layer selection.
- **Round robin**: same rotation (the zone is chosen before the mode is applied).
- **Polyphony, chords, stealing**: unchanged. A reverse voice is a normal voice.
- **Pitch**: transpose and fine tune change `inc`. Pitch bend changes `inc` live (the head speed). The synced landing is computed with the pitch at note-on; a bend during the swell moves the landing (documented).
- **Sustain pedal**: unchanged states (held → sustained → released).
- **Release-trigger zones**: always Forward, whatever the mode.
- **Mode switched while notes play**: running voices keep the mode and every parameter they latched at note-on. Only new notes use the new settings. No crossfade is needed, nothing jumps.
- **Parameter changes during a note**: Start, End, Length, Sync, Division, Fades, Loop and Crossfade are latched. Mix is live and smoothed. BPM is latched at note-on.

### 1.4 Trailing analysis (useful end)

- `SampleAnalysis::usefulEndFrame` (new, `juce::int64`, 0 means unknown). It is the last frame where `max|ch| ≥ max(peak · 10^(−60/20), 10^(−90/20))`, plus 10 ms post-roll, at most `numFrames`. It is computed in `analyseSample` (A). The existing `tailEndFrame` (−80 dBFS absolute) is kept as it is.
- Index cache: `LibraryIndex::analysisToVar` / `analysisFromVar` write and read `"uend"` (scaffold). The index `formatVersion` **stays 1**: the key is purely additive, older builds ignore it, and the user's manual roots survive in both directions. An analysis read without `"uend"` has `usefulEndFrame = 0` (unknown). (This deliberately replaces a file-version bump: a bump would make the shipped 0.2 build reject the file and lose manual corrections.)
- Loader (A):
  - RAM samples are always analysed fresh, so `uend` is always known.
  - For streamed samples with a cached analysis lacking `uend`, `computeUsefulEndFromTail(reader, cachedPeakDb)` reads the file **backwards from its end** in 65536-frame chunks until a frame above the threshold is found. It runs on the loader's background thread. The completed analysis is then added to `LoadResult::analyses` so the index stores it.
- `SampleData::usefulEndFrame` (new, scaffold) is set by the loader. A value of 0 means "use `endFrame`".

### 1.5 Streamed instruments (preloading the samples Reverse playback needs)

Reverse heads read RAM only. They never touch the ring and never wait, not even offline.

- `LoadOptions::reverseResidentSeconds` (new, scaffold; default 0). When it is above 0 and a sample is streamed, the loader (A) keeps frames `[0, startFrame + max(preloadFrames, reverseResidentSeconds · sampleRate))` resident. This is the existing contiguous resident block, made longer; `firstStreamedFrame` follows, so the forward head streams exactly as today.
  - Memory guard: if the extra bytes over all streamed samples exceed `kReverseResidentBudgetBytes = 1 GiB`, the seconds are scaled down to fit, with a minimum of 1.5 s.
  - The value actually used goes into `Instrument::reverseResidentSeconds` (new, scaffold; 0 means not reverse-resident).
- Processor (scaffold), on a 10 Hz message-thread timer (`ReverseService`):
  - **if** `rvsMode != Forward` **and** the loaded instrument has streamed samples **and** `reverseResidentSeconds == 0`,
  - **then** set `client->reverseResident = true` and call `library->request(*client, selectedId)`.
  - `LibraryService` (scaffold) caches that version under the key `id + "#reverse"`, but only when the instrument would stream at all (`wouldStream(entry, options)`); otherwise the plain key is used and no duplicate is made.
  - Switching back to Forward keeps the resident version until the next instrument change. A new instrument request carries `reverseResident = (rvsMode != Forward)`.
  - The swap uses the existing slot mechanism: running notes keep their old instrument.
- Until the reverse-resident version arrives, `computeSegment` clamps the window to the resident part (`clampedByResidency = true`, about 1.36 s at the default preload). The Reverse page says so.
- Real library fact: 2.2 GB decoded, about 65 MB per instrument; automatic mode streams nothing today. This path is exercised in tests with `StreamingMode::always`.

### 1.6 API changes (scaffold adds the fields, A implements the behaviour)

- `VoiceManager::Settings::reverse` (`reverse::SampleReverseParams`), filled by the processor in `updateSettings()`.
- `Voice::Start::reverse`, copied by `startVoice`; release triggers get `mode = forward`.
- A owns everything inside `Voice`/`VoiceManager`: heads, smoothing, getters for tests, how the live mix reaches voices (for example a member of the shared `StreamContext` updated in `setSettings`).

---

## 2. Tempo Reverse FX, package B

### 2.1 Behaviour

- **Core**: the engine records the input continuously into a ring. During segment *k* (`[b_k, b_k + S_k)`) the wet signal is the previous segment played backwards: `wet(b_k + j) = x(b_k − 1 − j)` for `j < S_{k−1}`.
  - If the current segment is shorter than the previous one (tempo up), playback is cut with the crossfade.
  - If it is longer, the wet is silent after the previous segment's length, with a fade.
  - This cannot reverse the future: the reversed audio is one segment late.
- **Segment length S**:
  - musical division: `beatsFor(div, num, den) · 60 / bpm`, where bars = `num · 4 / den` quarter notes and the BPM is clamped to 30–300 (120 when the host gives none);
  - Free: `rfxFreeMs`;
  - clamped to `[10 ms, kMaxSegmentSeconds = 16 s]` (4 bars below 60 BPM are clamped; shown in the UI readout).
- **Grid**:
  - **G1**, Sync on, transport playing, PPQ available, division ≠ Free. Boundaries fall where `floor((ppq − anchor) / segBeats)` changes, computed per sample (`ppq_i = ppqStart + i · bpm / (60 · sr)`). The boundary sample is the first sample at or after the boundary PPQ.
    - Divisions up to 1 bar: the anchor is `ppqPositionOfLastBarStart` (else 0).
    - 2 and 4 bars: segments start on bars where `barIndex % 2 (or 4) == 0`, with `barIndex = getBarCount()` when available, else `round(lastBarStart / barBeats)`.
  - **G2**, otherwise (Sync off, Free, transport stopped or no PPQ):
    - Continuous on: free-running boundaries every S samples, counted from the wake-up or the last jump.
    - Continuous off: anchored on the trigger (see below).
- **Transport jumps and loops**: a jump is detected when the block-start PPQ differs from the prediction by more than 1/64 beat. The engine then:
  - fades out the current wet over the crossfade;
  - **discards the history**, so stale audio from before the jump is never played;
  - starts a new segment at that sample (the first segment after a jump has no wet).
  - Smaller drift is absorbed by re-deriving the grid from the host PPQ every block.
- **Tempo changes**: the new S applies from the next boundary in G2. In G1 the boundaries simply follow the PPQ.
- **Continuous**:
  - On: every segment is reversed back to back.
  - Off (default): only segments that contain a **note-on** are reversed. In G1, a segment containing a note-on is armed and played reversed during the next segment only; the following segments are dry. In G2, a note-on starts a capture of S samples **at the note-on sample**, played reversed for the next S samples. A note-on during that playback starts a new capture (capture and playback overlap in the ring). Note-on offsets come from the processor (`FxContext`), on-screen keyboard included.
- **Fade In** (default On): raised-cosine wet fade over the first 30 % of each reversed segment (at least 5 ms). It softens the reversed swell's start.
- **Fade Out** (default Off): raised-cosine fade over the last 15 % (at least 5 ms).
- **Crossfade** (`rfxXfade`, 1–50 ms, default 8): equal-power crossfade at every boundary and jump. The outgoing reversed playback reads on past its segment start, using the ring margin.
- **Mix**: the chain's law (`dryGain`/`wetGain`: dry stays at 1 up to 50 %). Default 50 %, smoothed.
- **Feedback**: **not implemented, not shown.** Feeding reversed audio into the next capture re-reverses it, which makes forward/backward smears and no controllable musical result.
- **Grid Align** (`rfxAlign`, default Off; Reverse page only), the real latency compensation:
  - When on and `S ≤ kMaxAlignSeconds = 4 s`, the processor reports latency `L = round(S · sr)`. The engine delays the **dry** path by L (read from the same ring). The host shifts the plug-in by L, so each grid segment's reversed audio lands on that same segment.
  - It is meant for playback of recorded MIDI. Live playing is L late, which the tooltip says.
  - If `S > 4 s` it is inactive and the UI says "Grid Align needs a segment of 4 s or less".
  - The processor sets the latency from the message thread (10 Hz timer and `prepareToPlay`) as `latencySamplesFor(settings, bpm, num, den, sr)`. That is 0 unless `rfxOn && rfxAlign && S ≤ 4 s`. S is one segment **at the grid's tempo** (the host's real tempo, 1–3000 BPM, `gridSegmentSeconds`), so the latency matches the PPQ grid at any tempo; with Grid Align on, the free-running segments use that same length (`effectiveSegmentSeconds`).
  - The tempo used is the last real host tempo. It is saved with the state (`hostBpm`, `hostTimeSigNum`, `hostTimeSigDen`) so that the first `prepareToPlay` of a reopened project reports the project's latency, not 120 BPM 4/4. A state without it reports 120 BPM until the first block brings a real tempo, which then applies at once.
  - Settings changes (on, Align, division, Free length) apply at once. Tempo-only changes apply at once while the transport is stopped; while it plays only past 1 % and after 3 timer ticks (300 ms), or once the tempo has held still for 1 s (then exactly, once); during an offline render they are latched for the whole render. A tempo ramp therefore makes a few latency changes, not ten per second (each one can make the host reactivate the plug-in), and the reversed segments may land up to about 1.5 % of a segment off during a ramp.
  - The audio thread passes the latency *currently reported* (an atomic) to the engine, which uses it as the dry delay. When the reported value changes, the dry delay crossfades over 20 ms; the tooltip and docs say "change Align or tempo while stopped".

### 2.2 Buffers and real-time rules

- In `prepare(sr)`, one stereo float ring of `2 · ceil(16 s · sr) + 2 · ceil(50 ms · sr) + 8192` frames is allocated: about 12.3 MB at 48 kHz, 24.6 MB at 96 kHz, 49 MB at 192 kHz per instance. Report these figures.
- The dry delay of Grid Align reads from this ring, so no other buffer is needed.
- No allocation, lock or system call outside `prepare`. NaN-safe (a non-finite input is replaced by 0 in the ring).
- On/off and sleep are handled **inside the engine** (in-place stage, so that Grid Align can own the dry path):
  - a 20 ms gate crossfade on toggle;
  - **asleep** (buffer untouched, bit-exact) once off, the gate has settled, and 2·S + crossfade has passed with no wet output and no reported latency;
  - **idle** (skipped, history kept) while on with digital-silence input and silent wet for 2·S.
  - On wake, the history is cleared (never play audio from before the sleep).

### 2.3 Engine interface (scaffold declares a stub, B implements it)

```cpp
// Source/Engine/Effects/TempoReverseEngine.h
namespace swellkeys::fx {
struct TransportInfo {
    bool playing = false, hasPpq = false, hasBarStart = false, hasBarCount = false, hasTimeSig = false;
    double ppqAtBlockStart = 0.0, barStartPpq = 0.0, bpm = 120.0; bool hostBpm = false;
    juce::int64 barCount = 0; int timeSigNum = 4, timeSigDen = 4;
};
struct FxContext {                       // per host block, built by the processor
    TransportInfo transport;
    const int* noteOnOffsets = nullptr; int numNoteOns = 0;   // sample offsets of note-ons in this block (<= 64)
    int alignLatencySamples = 0;          // latency currently reported to the host
    bool nonRealtime = false;
};
struct TempoReverseSettings {
    bool on = false; int division = reverse::kFxDivisionDefault; bool sync = true; float freeMs = 500.0f;
    bool continuous = false, fadeIn = true, fadeOut = false; float crossfadeMs = 8.0f; float mix = 0.5f; bool align = false;
};
class TempoReverseEngine {
public:
    static constexpr double kMaxSegmentSeconds = 16.0, kMaxAlignSeconds = 4.0;
    void prepare (double sampleRate);
    void reset() noexcept;
    void beginBlock (const FxContext&, int numSamples) noexcept;            // once per host block, before process()
    void process (float* l, float* r, int n, const TempoReverseSettings&) noexcept;   // in place; successive sub-blocks of that block
    bool isRunning() const noexcept;                                         // false = asleep: process() leaves the buffer untouched
    float segmentPhase() const noexcept;                                     // 0..1 position in the current segment (UI), any thread
    static double segmentSeconds (const TempoReverseSettings&, double bpm, int num, int den) noexcept;   // clamped
    static int latencySamplesFor (const TempoReverseSettings&, double bpm, int num, int den, double sr) noexcept;
};
}
```

---

## 3. Reverse Reverb, package C

### 3.1 Decision

- A real reverse reverb by **convolution** with a generated IR: `juce::dsp::Convolution` constructed with `NonUniform{1024}` and a **shared** `juce::dsp::ConvolutionMessageQueue` (`SharedResourcePointer`).
- This gives zero latency (C must assert `getLatency() == 0`). The head runs at the 32-sample sub-block, the tail in 1024 partitions; `prepare` uses `maximumBlockSize = EffectsChain::kSubBlock`.
- An impulse in gives a swell that **rises after the note and then cuts off**.
- Why not a pre-swell: a swell *before* the note needs the future (latency of a whole IR, seconds). It is not offered. The tooltip points to Sample Reverse for a swell into the note.

### 3.2 IR (generated by C, at the host sample rate, no resampling)

- Length `T = lengthSeconds` (0.2–8 s; Sync is resolved by the processor: `beats · 60 / bpm`, clamped to 0.2–8).
- Pre-delay: leading zeros (0–500 ms). Total IR length is at most 8.5 s.
- Two independent white-noise sequences (fixed seeds, reproducible) for L and R, decorrelated.
- Envelope `e(t)`, rising from −60 dB at t = 0 to 0 dB at t = T (an exponential rise, i.e. a reversed decay), multiplied by the end fade:
  - Fade 0 %: a 2 ms cut;
  - Fade 100 %: a raised-cosine fade over the last 30 % of T.
- Spectral evolution: a time-varying one-pole low-pass (applied offline on the noise) with `fc(t) = toneHz · (0.25 + 0.75 · (t/T)²)`, where `toneHz` maps Tone 0..100 % exponentially from 2 kHz to 16 kHz. The swell starts dark and brightens, like a reversed natural decay. A fixed 120 Hz high-pass removes mud.
- Normalisation: scale so that, with white-noise input at Mix 100 %, the wet RMS sits about 6 dB under the dry RMS (test window −9..−3 dB).
- `static float envelopeAt(const ReverseReverbSettings&, float tSeconds)` returns exactly the gain envelope used. The UI draws it.

### 3.3 Threading

- `setSettings` runs on the audio thread. It compares the IR parameters (length, pre-delay, tone, fade) with those of the last requested IR, within tolerances: length and pre-delay 1 %, tone and fade 0.5 %. If they differ, it publishes the new settings through atomics plus a generation counter.
- A **worker `juce::Thread` owned by the engine** wakes every 25 ms. When the generation changed and at least 120 ms passed since the last build (debounce), it builds the IR into a fresh `AudioBuffer` and calls `conv.loadImpulseResponse(std::move(buffer), sr, Stereo::yes, Trim::no, Normalise::no)`. JUCE then builds the engine on its queue thread and crossfades it in on the audio thread over 50 ms.
- No message thread is needed, so offline and test builds work.
- `prepare` builds and loads the first IR **synchronously before** `conv.prepare()`, so the IR is ready immediately (`isImpulseReady()`).
- Known limitation, documented: in an offline bounce, an automated Length/Tone/Fade/Pre-delay change takes effect after the wall-clock rebuild (about 100 ms). Mix automation is immediate.
- Destruction: stop the worker (join) before the convolution.
- Mix, on/off, sleep: the generic `EffectsChain::runStage` (wet-only engine):
  - `wake()` = `conv.reset()`;
  - `resumeFromIdle()` does nothing;
  - hold before sleep = `(predelay + T + 0.25 s) · sr`, because the start of the swell is quiet for a long time;
  - tail = `predelay + T + 0.1 s`.

### 3.4 Interface (scaffold declares a stub that outputs silence, C implements it)

```cpp
// Source/Engine/Effects/ReverseReverbEngine.h
namespace swellkeys::fx {
struct ReverseReverbSettings { float lengthSeconds = 2.0f, predelayMs = 0.0f, tone = 0.6f, fade = 0.2f; };
class ReverseReverbEngine {
public:
    static constexpr float kMinLengthSeconds = 0.2f, kMaxLengthSeconds = 8.0f, kMaxPredelayMs = 500.0f;
    ReverseReverbEngine(); ~ReverseReverbEngine();
    void prepare (double sampleRate, int maxBlock);
    void reset() noexcept; void wake() noexcept; void resumeFromIdle() noexcept;
    void setSettings (const ReverseReverbSettings&) noexcept;
    void process (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept;   // wet only
    void setNonRealtime (bool) noexcept;
    bool isImpulseReady() const noexcept;
    static float envelopeAt (const ReverseReverbSettings&, float tSeconds) noexcept;
    static double tailSeconds (const ReverseReverbSettings&) noexcept;
};
}
```

---

## 4. Signal chain, on/off/sleep, tail (scaffold, permanent owner of EffectsChain)

```
voices (Sample Reverse heads) → TempoReverse (in place, own gate/sleep) → Delay (runStage)
       → Reverse Reverb (runStage) → Reverb (runStage) → master volume → safety
```

Why this order:
- Tempo Reverse reverses the instrument itself (as section 11 of the brief places it). The echoes and spaces that follow then apply to the reversed material, instead of smearing reversed reverb tails.
- Both reverbs sit last. Delay → Reverb stays as the owner approved it.
- The rack shows the same order.

`EffectsChain` changes (scaffold):
- `FxSettings` gains `TempoReverseSettings tempoReverse; bool reverseReverbOn = false; float reverseReverbMix = 0.5f; ReverseReverbSettings reverseReverb;`.
- New signature `void process(float* l, float* r, int n, const FxSettings&, const FxContext& = {})`. Existing tests keep compiling.
- `tempoReverse.beginBlock(ctx, n)` is called once per `process()`.
- The bit-exact early exit becomes: every effect is off **and** no stage is running **and** `!tempoReverse.isRunning()`.
- New getters:
  - `isTempoReverseRunning()`, `isReverseReverbRunning()`;
  - `const TempoReverseEngine& tempoReverseEngine() const`, `const ReverseReverbEngine& reverseReverbEngine() const`;
  - `setNonRealtime(bool)`;
  - `static constexpr std::array<const char*, 4> kStageOrder { "tempoReverse", "delay", "reverseReverb", "reverb" }`.
- `prepare` prepares all four engines (`reverseReverb.prepare(sr, kSubBlock)`); `reset` resets all four.
- Tail (`getTailLengthSeconds`) adds:
  - `2 · segmentSeconds + latency` when Tempo Reverse is on;
  - `ReverseReverbEngine::tailSeconds` when Reverse Reverb is on.

With the defaults (reverse things off) the output, the latency (0) and the tail are unchanged.

---

## 5. Parameters (scaffold)

- `kVersionHintReverse = 3`, and `kVersionHint = 3`. Factory: `rid = [](s){ return ParameterID{ s, kVersionHintReverse }; }`.
- New arrays `params::reverseIds[]` (every new id, for tests and UI reset). `params::effectIds` keeps only rev/dly (the existing migration semantics stay).
- Choice lists come from `Source/Engine/ReverseEngine/ReverseTypes.h` (scaffold, complete, read-only for packages):
  - `enum class Mode { forward, reverse, pingPong }` with names "Forward", "Reverse", "Ping-Pong";
  - `struct NoteLength { const char* name; float count; bool bars; }`;
  - `kFxDivisions` = {1/32, 1/16, 1/8, 1/4, 1/2, 1 Bar, 2 Bars, 4 Bars, Free}, Free = index 8, default 3 (1/4);
  - `kSampleDivisions` = {1/16, 1/8, 1/4, 1/2, 1 Bar, 2 Bars, 4 Bars}, default 3 (1/2);
  - `kReverbDivisions` = {1/8, 1/4, 1/2, 1 Bar, 2 Bars}, default 2 (1/2);
  - `beatsFor(const NoteLength&, num, den)` (bars = `num · 4 / den` quarter notes);
  - `secondsFor(..., bpm, num, den)` (BPM sanitised to 30–300, 120 if invalid);
  - `kMinBpm`, `kMaxBpm`, `kLengthFullSeconds = 20`, `kDefaultLengthSeconds = 3`.
- Index orders are stable forever (automation stores them).

| ID | Name (host) | Type / range | Skew / step | Unit / display | Default |
|---|---|---|---|---|---|
| `rvsMode` | Sample Reverse Mode | choice Forward / Reverse / Ping-Pong | | | Forward |
| `rvsStart` | Sample Reverse Start | 0–95 | lin, 0.1 | % | 0 |
| `rvsEnd` | Sample Reverse End | 5–100 | lin, 0.1 | % | 100 |
| `rvsLength` | Sample Reverse Length | 0.05–20 s | centre 2 s | `secondsText`, "Full" at ≥ 19.95 | 3.0 s |
| `rvsSync` | Sample Reverse Sync | bool | | | Off |
| `rvsDivision` | Sample Reverse Division | choice `kSampleDivisions` | | | 1/2 |
| `rvsFadeIn` | Sample Reverse Fade In | 0–2000 ms | centre 150 | ms | 10 |
| `rvsFadeOut` | Sample Reverse Fade Out | 0–2000 ms | centre 150 | ms | 10 |
| `rvsLoop` | Sample Reverse Loop | bool | | | Off |
| `rvsXfade` | Sample Reverse Crossfade | 0–500 ms | centre 60 | ms | 30 |
| `rvsMix` | Sample Reverse Mix | 0–100 | lin, 0.1 | % (reverse share) | 100 |
| `rfxOn` | Reverse FX On | bool | | | Off |
| `rfxDivision` | Reverse FX Division | choice `kFxDivisions` | | | 1/4 |
| `rfxSync` | Reverse FX Sync | bool | | | On |
| `rfxFreeMs` | Reverse FX Free Length | 10–16000 ms | centre 500 | ms / s | 500 |
| `rfxContinuous` | Reverse FX Continuous | bool | | | Off |
| `rfxFadeIn` | Reverse FX Fade In | bool | | | On |
| `rfxFadeOut` | Reverse FX Fade Out | bool | | | Off |
| `rfxXfade` | Reverse FX Crossfade | 1–50 ms | centre 10 | ms | 8 |
| `rfxMix` | Reverse FX Mix | 0–100 | lin, 0.1 | % | 50 |
| `rfxAlign` | Reverse FX Grid Align | bool | | | Off |
| `rrvOn` | Reverse Reverb On | bool | | | Off |
| `rrvMix` | Reverse Reverb Mix | 0–100 | lin, 0.1 | % | 50 |
| `rrvLength` | Reverse Reverb Length | 0.2–8 s | centre 2 s | s | 2.0 |
| `rrvSync` | Reverse Reverb Sync | bool | | | Off |
| `rrvDivision` | Reverse Reverb Division | choice `kReverbDivisions` | | | 1/2 |
| `rrvPredelay` | Reverse Reverb Pre-delay | 0–500 ms | centre 80 | ms | 0 |
| `rrvTone` | Reverse Reverb Tone | 0–100 | lin | % | 60 |
| `rrvFade` | Reverse Reverb Fade | 0–100 | lin | % | 20 |

**Defaults, following brief §12:**
- Mode Forward, Division 1/4, Continuous Off, Fade In On.
- Mix 50 % for both reverse *effects*.
- Every reverse feature is off.
- Deviation, on purpose: Sample Reverse Mix is 100 %. Sample Reverse is a playback *mode*, not an effect, and choosing "Reverse" must sound reversed, not a forward/reverse blend. It is one constant in `params::defaults` if the owner prefers 50 %.
- `rvsLength` defaults to 3 s rather than Full: with Full, a 15–20 s piano note would stay near-silent for seconds before the swell becomes audible. Full stays one turn away, and short plucks and percussion reverse whole.
- The `rev*` / `dly*` defaults are unchanged.

**Storage:**
- Presets: `saveUserPreset` already writes every parameter, so the new ids are stored automatically. A preset without them gets the defaults (off). `formatVersion` of `.skpreset` is unchanged.
- Project state: APVTS stores them automatically. **Scaffold fix in `setStateInformation`:** JUCE's APVTS keeps the *current* value of a parameter absent from the restored tree (`updateParameterConnectionsToChildTrees`). So for every parameter absent from the state, the scaffold appends a `PARAM` child with its **default** value. The existing special case (absent `revOn`/`dlyOn` → off) is kept. This way an old project loaded into an instance where reverse was on comes back with reverse off.
- Snapshot: ids absent from a `presetSnapshot` already resolve to the default (`presetTarget`), so an old project stays "not edited".
- `kStateFormatVersion` stays 2.

Smoothing:
- `rfxMix` and `rrvMix` use the chain smoothers.
- `rvsMix` is smoothed per voice.
- Phase 7's SWELL "Reverse Mix" destination can target these continuous, smoothed parameters. The exact target is decided in phase 7.

---

## 6. UI, package D

### 6.1 Main page geometry (design space 1440 × 810)

Header 0–76, keyboard 590–780 and status 780–810 are unchanged. The middle runs y 86–580; the browser is x 20–320.

- **Content region** x 336–1420 (1084 wide).
  - **Page tabs row** y 86–118: pill tabs `INSTRUMENT` and `REVERSE` (120 × 28, left aligned). The active tab is filled with champagne at 16 % plus a champagne underline. Exactly these two pages; Sound Design, FX, MIDI and Settings are not shown until they exist. The current page is not persisted: each new editor opens on Instrument.
  - Page body y 126–580 (454 high).
- **Instrument page**:
  - centre column x 336–1074 (738):
    - **banner** y 126–326 (200 high; illustration logic unchanged);
    - 10 px gap;
    - **rack** y 336–580 (244 high);
  - right panel x 1090–1420, y 126–580 (ADSR etc. Margins tightened from `reduced(18, 52)` to `reduced(18, 34)` so the same rows fit).
- **Quick Reverse access in the banner**:
  - at the top right, 14 px inset: a dark glass pill (ink at 55 %);
  - inside it a small caps label `PLAYBACK` and a segmented control `Forward | Reverse | Ping-Pong` (3 × 76 × 28) bound to `rvsMode`;
  - then a 24 px icon button "Open the Reverse page".
  - When the mode is not Forward, a `REVERSE` badge appears near the title.
  - While the processor prepares a reverse-resident version, the pill shows "Preparing reverse…".

### 6.2 The FX rack (the owner's reference, in Swell Keys' palette)

- One horizontal strip of dark rounded cards (radius 12, `colours::panel` fill, `colours::border` outline, lit top edge like the banner), 8 px gaps, **in chain order**.
- Only working modules appear. Tone Shift, Vibrato and Filter are **not** shown.
- Module anatomy:
  - header 36 px: power icon (existing `PowerButton`), spaced-caps name (12.5 px bold), optional badge or pill on the right, then an expand chevron;
  - body: controls with a label under each (the existing `Knob` drawing in compact style, plus new vertical sliders and toggle switches);
  - a module that is off is dimmed to alpha 0.45 but stays usable (as today);
  - a small dot in the header glows while the effect's tail still rings;
  - right-click on the header → "Reset module" (its parameters back to their defaults, with host gestures).

| Module (width) | Header | Body (essential controls) | Expand target |
|---|---|---|---|
| **Reverse**, Tempo Reverse FX (220) | power, `REVERSE`, readout "1/4 · 500 ms" (+ `ALIGN` badge) | 3×2 **division grid** `1/16 1/8 1/4 / 1/2 1 Bar Free` (selected cell champagne); **toggle switches** Continuous, Fade In; **vertical slider** Mix | Reverse page, section B highlighted |
| **Delay** (160) | power, `DELAY`, `SYNC` pill (`dlySync`) | vertical Mix; knobs Time (division when synced, ms otherwise, with the real-ms readout) and Feedback; echo-dot visual (spacing from time, count from feedback) | Detail editor (all delay params) |
| **Reverse Reverb** (166) | power, `REVERSE REVERB` | vertical Mix; swell-curve visual (`envelopeAt`); knobs Length (Division when synced) and Tone | Reverse page, section C highlighted |
| **Reverb** (168) | power, `REVERB`, **`HQ` badge** (pill bound to `revHQ`) | vertical Mix; concentric-rings visual (ring count from Length, spread from Size); knobs Length and Tone | Detail editor (algorithm, size, pre-delay, damping, width…) |

- Widths add up to 714 + 3 × 8 = 738.
- If `rfxDivision` is 1/32, 2 Bars or 4 Bars (set from the Reverse page or by automation), no grid cell is lit and the header readout shows the division.
- **Detail editor**: clicking the name or chevron of Delay or Reverb opens an overlay over the centre column (banner + rack, 738 × 454) with every parameter of that module at a comfortable size. Close with × or Esc (the overlay covers the module names). The existing `EffectsPanel` layouts may be repurposed for it.
- **Phase 6 growth**: `FxRack::addModule(std::unique_ptr<FxModule>, int chainPosition)` (modules sorted by chain position) and `FxModule::preferredWidth()`. When the total width exceeds the rack:
  - the strip scrolls horizontally (trackpad, wheel, drag on empty space);
  - 24 px chevron buttons appear at both ends over an edge fade;
  - a dot indicator appears under the strip;
  - a chevron click snaps to the next module.
  - None of this is shown while everything fits. A test-only dummy module proves it works.

### 6.3 Reverse page (content region x 336–1420, y 126–580: 1084 × 454; the right panel is covered)

- **Waveform card** (1084 × 150):
  - **What is drawn**: the current instrument's sample for the **display key** (`proc.getDisplayKey()` = last played key after transpose; if none, the middle of the instrument's root range). Zone choice: `keyMap.find(..., velocity 100)`, first candidate.
    - Min/max peaks per pixel column, computed on the message thread from `getLoadedInstrument()` (immutable, ref-counted).
    - Cached per (instrument, sample index, width); never recomputed in `paint`.
  - **Overlays drawn from the real engine math** (`reverse::computeSegment` with `proc.currentSampleReverseParams()` and `playbackIncrement` at semis 0):
    - leading-trim and trailing-trim zones dimmed;
    - Start and End markers, with drag handles bound to `rvsStart`/`rvsEnd` (with gestures);
    - the read segment highlighted, with a direction arrow (← for Reverse, ←→ for Ping-Pong);
    - fade-in ramp at `segHi`, fade-out at the end;
    - loop crossfade zone.
  - **Streamed samples**: the non-resident part is hatched with the text "Streamed: reverse uses the first X s" (`clampedByResidency`).
  - **Header text**: note name, file name, duration. On the right: **tempo readout** "120.0 BPM · 4/4 · host", or "120 BPM (no host tempo)".
- **Three section cards** (height 294; widths 404 / 344 / 312, 12 px gaps). Each has its own glyph and accent tint from the Keys metal family (added to `SwellKeysLook` by D): champagne `d6b77d` for Sample, copper `c98f6b` for Tempo, platinum `b9c2c9` for Reverse Reverb.
  - **A, SAMPLE REVERSE**, subtitle "In the voices · no latency":
    - mode segmented control;
    - knobs Start, End, Length (or Division when Sync), Mix;
    - knobs Fade In, Fade Out, Crossfade (greyed except Reverse + Loop);
    - toggles Sync, Loop;
    - Start, End, Length and Mix are greyed in Forward mode.
  - **B, TEMPO REVERSE**:
    - power;
    - 3×3 division grid (all 9 divisions);
    - toggles Continuous, Fade In, Fade Out, Sync, Grid Align;
    - knobs Mix, Crossfade, Free Length (enabled for Free);
    - a live segment-phase bar (`getTempoReversePhase()`);
    - latency line: "Latency 0 ms: reversed audio is one segment late", or "Latency 500 ms reported (Grid Align)".
  - **C, REVERSE REVERB**:
    - power;
    - the swell-envelope display (`envelopeAt`, 50 px);
    - knobs Mix, Length (or Division), Pre-delay, Tone, Fade;
    - toggle Sync.
- Constraints: minimum font 12 px, hit targets at least 22 px, labels under their controls, nothing clipped, everything vector (sharp from 0.6× to 1.5×).
- **Honest tooltips** (required text):
  - Reverse module: "Reverses the previous segment: what you play comes back reversed one segment later (no latency added). Grid Align (Reverse page) makes the host compensate so it lands on its own segment, at the cost of one segment of latency."
  - Reverse Reverb: "A real reverse reverb: a swell rises after each note and stops. A swell before the note would need the future: use Sample Reverse for a swell into the note."

### 6.4 Editor API (scaffold declares it with stubs that keep today's look; D implements it)

```cpp
enum class Page { instrument, reverse };
void showPage (Page); Page getPage() const noexcept;
swellkeys::ui::FxRack& getFxRack() noexcept;                 // replaces getEffectsPanel()
swellkeys::ui::ReversePage& getReversePage() noexcept;
juce::Rectangle<int> getEffectsArea() const noexcept;        // = rack area (kept name)
void openModuleEditor (const juce::String& moduleId);        // "delay" | "reverb"; tests
```

---

## 7. File ownership

### 7.1 Scaffold (one commit, before the packages)

It must compile, pass the whole existing suite, and change no behaviour.

- **Parameters**: `Source/Parameters/Parameters.h/.cpp`. All of §5.
- **New, complete**: `Source/Engine/ReverseEngine/ReverseTypes.h`.
- **New stubs, handed to their packages after the scaffold**:
  - `Source/Engine/ReverseEngine/SampleReverse.h/.cpp`: declarations of §1.1; `computeSegment` returns `{valid=false}`; `playbackIncrement` is fully implemented (trivial);
  - `Source/Engine/Effects/TempoReverseEngine.h/.cpp`: no-op process, `isRunning` false, statics return 0;
  - `Source/Engine/Effects/ReverseReverbEngine.h/.cpp`: process clears the wet output, `isImpulseReady` true, `envelopeAt` returns 0, `tailSeconds` returns 0.
- **EffectsChain** (`Source/Engine/Effects/EffectsChain.h/.cpp`): §4 complete. Scaffold-owned for good.
- **Engine data model**:
  - `Instrument.h`: `SampleData::usefulEndFrame`, `Instrument::reverseResidentSeconds`;
  - `InstrumentLoader.h`: `LoadOptions::reverseResidentSeconds`, `kReverseResidentBudgetBytes`;
  - `VoiceManager.h`: `Settings::reverse`;
  - `Voice.h`: `Start::reverse`, copied in `startVoice`.
- **Library** (scaffold-owned for good):
  - `LibraryModel.h`: `SampleAnalysis::usefulEndFrame`;
  - `LibraryIndex.cpp`: the `"uend"` key;
  - `LibraryService.h/.cpp`: `Client::reverseResident`, the `#reverse` cache key, `wouldStream`, `opt.reverseResidentSeconds = 8`.
- **Processor** (`Source/PluginProcessor.h/.cpp`):
  - raw parameter pointers; filling `VoiceManager::Settings::reverse` (BPM and time signature from the last block);
  - filling the new `FxSettings` fields (Sync resolved to seconds for `rrv`);
  - `FxContext`: transport via `getPosition()` (PPQ, last bar start, time signature, bar count, playing), plus up to 64 note-on offsets collected from the merged MIDI buffer;
  - `effects.setNonRealtime(isNonRealtime())`;
  - the `ReverseService` timer at 10 Hz on the message thread: Grid Align latency (`setLatencySamples` only when the value changes; also done in `prepareToPlay`) and the reverse-residency request;
  - the `setStateInformation` default fix;
  - tail additions;
  - UI accessors: `getDisplayKey()`, `hasHostTempo()`, `getTimeSigNumerator()`, `getTimeSigDenominator()`, `getTempoReversePhase()`, `isTempoReverseRunning()`, `isReverseReverbRunning()`, `isReverseReverbReady()`, `getReportedLatencySamples()`, `currentSampleReverseParams()`, `isReverseResidencyPending()`.
- **UI stubs** (owned by D afterwards):
  - `Source/UI/Rack/FxRack.h/.cpp`: the stub wraps the existing `EffectsPanel`, same bounds;
  - `Source/UI/Rack/FxModule.h/.cpp`;
  - `Source/UI/Rack/RackModules.h/.cpp`;
  - `Source/UI/Rack/ModuleEditor.h/.cpp`;
  - `Source/UI/Components/Controls.h/.cpp` (VerticalSlider, ToggleSwitch, SegmentedControl, ChoiceGrid);
  - `Source/UI/Components/PageTabs.h/.cpp`;
  - `Source/UI/Reverse/ReversePage.h/.cpp`;
  - `Source/UI/Reverse/WaveformView.h/.cpp`;
  - `PluginEditor.h/.cpp`: `effectsPanel` replaced by `fxRack`, plus the §6.4 API with stubs.
- **Tests**:
  - `TestCommon.h` declares `runReverseTests`, `runReverseSampleTests`, `runReverseFxTests`, `runReverseReverbTests`, `runReversePageTests` (each `(const juce::File& libraryRoot, bool quick)`);
  - new `Tests/ReverseTests.cpp` (integration, scaffold-owned);
  - new empty-function files `Tests/ReverseSampleTests.cpp`, `Tests/ReverseFxTests.cpp`, `Tests/ReverseReverbTests.cpp`, `Tests/ReversePageTests.cpp`;
  - `EngineTests.cpp` main: calls all five after `runLevelTests`, adds a `--reverse-only` flag, and screenshot captures `main-rack.png`, `reverse-page.png`, `reverse-page-pingpong.png`, `rack-detail-delay.png` through the editor API; every `getEffectsPanel()` becomes `getFxRack()`;
  - `IllustrationTests.cpp`: the layout check is rewritten to use `getFxRack()`, recursing into visible descendants (siblings do not overlap, each sits inside its parent), with thresholds `banner > 118`, `rack ≥ 200` high. It then belongs to D.
- **CMakeLists.txt**: every new `.cpp` above, the four package test files and `ReverseTests.cpp`.
- **Docs**: `Documentation/PHASE5_DESIGN.md`, this contract's decisions. Owned by the scaffold and the integrator only.

### 7.2 Packages (after the scaffold; nobody touches another package's files)

| Package | Owns | Must not touch |
|---|---|---|
| **A, Sample Reverse** | `Source/Engine/ReverseEngine/SampleReverse.*`, `Source/Engine/VoiceManager/*` (Voice, VoiceManager, Envelope), `Source/Engine/SampleEngine/*` (Instrument, InstrumentLoader, SampleAnalysis, SampleDecode), `Tests/ReverseSampleTests.cpp` | `DiskStreamer` (no change needed), Library, `EffectsChain`, processor, CMake, UI |
| **B, Tempo Reverse FX** | `Source/Engine/Effects/TempoReverseEngine.*`, `Tests/ReverseFxTests.cpp` | `EffectsChain`, everything else |
| **C, Reverse Reverb** | `Source/Engine/Effects/ReverseReverbEngine.*`, `Tests/ReverseReverbTests.cpp` | `EffectsChain`, everything else |
| **D, UI** | `Source/PluginEditor.*`, `Source/UI/**` (including Theme, `EffectsPanel`, Illustrations), `Tests/ReversePageTests.cpp`, `Tests/IllustrationTests.cpp` | engines, processor, parameters, CMake (no new files: extra classes go inside the stub files listed) |

- **Interface changes**: a package that needs a shared change does not make it. It writes the request in its final report, and the integrator applies it after the merge.
- **Dependencies during development**: test helpers (for example `makeSineInstrument`, `FixedPlayHead`, `renderProc`) are copied into an anonymous namespace in the package's own file. D develops against the stubs: tests check bindings and layout, and the overlay math is re-checked after the merge.
- **Merge order**: A, B, C, then D. Then the integrator runs the full suite, the ASan quick run, pluginval VST3 and AU, auval, the host test and the screenshots, and adds reverse renders to `Tools/Render.cpp` for listening.
- Commits use the same git identity as the previous phases.

---

## 8. Test plan (measurable; report every number)

Conventions:
- 48 kHz host and 512-sample blocks unless stated.
- Synthetic material comes from the copied helpers.
- "No click" means the largest sample-to-sample step on a 440 Hz sine at 0.5 is below 0.05, measured over the event.
- CPU is the median of 50 blocks, reported in µs per 512 samples, Release build.

### ReverseTests.cpp (scaffold)

- **R1** Every id in `reverseIds` exists, is unique, has version hint 3, and no new id shares a 3-letter prefix with `rev`/`dly`. Defaults: Forward, all reverse effects off, `rfxDivision` = 1/4, Continuous off, Fade In on, `rfxMix` = `rrvMix` = 50.
- **R2** An old project (state without `rvs`/`rfx`/`rrv`), restored into an instance whose reverse parameters were changed, comes back at the defaults. `revOn`/`dlyOn` behave as before (absent → off).
- **R3** A user preset round trip keeps the new ids. A preset without them loads the defaults and `isPresetModified()` is false.
- **R4** `kStageOrder` is {tempoReverse, delay, reverseReverb, reverb}. With every effect off, `EffectsChain::process` leaves random buffers byte-identical (memcmp, 10 s, block sizes 32/77/512/1024).
- **R5** With defaults: `getLatencySamples() == 0` and the tail equals the pre-phase-5 formula. All existing FxTests and LevelTests pass unchanged.
- **R6** With `StreamingMode::always` and `rvsMode` = Reverse, the processor delivers an instrument with `reverseResidentSeconds > 0` within 10 s (pumping messages). Running notes are unaffected.

### A, ReverseSampleTests.cpp

- **A1** Reverse, Full, note = root, attack 0, sustain 1, fades 0. Output equals `sample[segHi − n]` within 1e-6 for n outside the 2 ms internal fades. Do it for a mono ramp and stereo noise, int16 and float.
- **A2** Same at +12 and −7 semitones: equals a reference Hermite read at the reversed positions within 1e-4.
- **A3** A tone of 1 s followed by 2 s of noise at −100 dB: the first output sample above −60 dBFS arrives within 15 ms of note-on (`usefulEnd` is used). `usefulEndFrame` sits within 10 ms (+10 ms post-roll) of the true end.
- **A4** 200 ms leading silence: the reverse ends at the onset. The voice is free within one block after `segLo`; no output after that.
- **A5** Ping-Pong once: output = reversed then forward copy of `[segLo, segHi]` (1e-6, inc = 1). At the turn, the largest step is at most 1.5 × the sample's largest local step there. Total length 2 × segment ±1 sample.
- **A6** Reverse + Loop with a 30 ms crossfade on noise: RMS over each seam within ±1.5 dB of the neighbouring 30 ms; no click on a sine.
- **A7** Mix: at 0, output equals Forward mode (1e-7). At 1, it equals pure Reverse. At 0.5 on uncorrelated noise, the energy is within ±0.5 dB of `cos² · Efwd + sin² · Erev`. Mix moved during a note: no step above 0.01 per sample on a sine.
- **A8** Sync 1/2 at 120 BPM (1.0 s): the head reaches `segLo` (transient peak) at note-on + 1.000 s ±1 ms, for root, +7 and −5 semitones.
- **A9** Release-trigger zone in Reverse mode: the release output equals the Forward render (1e-6).
- **A10** A 4-note chord equals the sum of the single-note renders (1e-5); `activeVoiceCount() == 4`.
- **A11** Pedal: note-off with the pedal down keeps the reverse voice (state sustained); pedal up releases it.
- **A12** Mode switched mid-note: the running voice equals an unswitched render (1e-6); new notes use the new mode; no NaN, no click.
- **A13** Start/End/Length changed mid-note: the running voice is unchanged (latched).
- **A14** Streamed instrument (`always`, preload 8192):
  - without residency: `clampedByResidency`, and the output equals the RAM instrument over the clamped window (1e-6), with zero underruns;
  - with `reverseResidentSeconds = 8`: full window for samples up to 8 s;
  - offline and real-time renders identical; `DiskStreamer::underruns() == 0`;
  - with Mix 50 %, the forward head streams and equals the RAM render offline (1e-6);
  - memory guard: an artificial budget scales the seconds down (≥ 1.5 s).
- **A15** An index analysis without `"uend"`: the loader computes it from the file end (the reader only reads the tail; count the chunks) and returns it in `analyses`. `LibraryIndex` round trip of `uend`.
- **A16** CPU with 128 voices: reverse at Mix 100 is at most 1.3× forward; Mix 50 is at most 2.3×. Report both.
- **A17** Attack 200 ms in Reverse: output/reversed-reference ratio follows the ADSR curve (±0.5 dB).
- **A18** `computeSegment` agrees with the voice's actual first read position (`segHi`) and end (`segLo`) to within 1 frame.

### B, ReverseFxTests.cpp (engine direct, plus processor with a PPQ-capable fake playhead)

- **B1** Off and asleep: buffer untouched (memcmp) over 10 s with toggles. `isRunning()` false within 2·S + crossfade after switching off.
- **B2** Sync 1/4, 120 BPM, PPQ start 0.37, playing. Boundaries land exactly at `ceil((k − 0.37) · 24000)`, within 0 samples (tolerance ±1 only at non-integer sample grids). Check with an index-coded ramp input: `wet(b_k + j) == x(b_k − 1 − j)` exactly (Continuous, Mix 100, no fades, minimum crossfade, outside the crossfade zones).
- **B3** Identical output for host block sizes 32, 77, 512, 1024 and at 44.1, 48, 96 and 192 kHz (1e-6).
- **B4** Grid Align, 1/4 at 120 BPM: reported latency = 24000. `out(t + L)` over grid segment k equals the reversed input of segment k; dry impulse delayed by exactly L. Latency 0 when `rfxOn` or `rfxAlign` is off, or when S > 4 s.
- **B5** Tempo 120 → 90 at a block: boundaries follow the PPQ, new segments last 0.6667 s ±1 sample; no NaN, no click.
- **B6** Transport jump back 4 beats: the wet fades within crossfade + 5 ms; the next segment starts at the jump sample; wet energy is 0 in the first segment after the jump.
- **B7** Stopped transport:
  - Continuous on: free-running boundaries every S samples from wake-up;
  - Continuous off: the reversed output of a note starts exactly S samples after its note-on offset and lasts S.
- **B8** Playing, Continuous off: a note in segment k gives wet only in k+1; k+2 is silent. Continuous on: every segment.
- **B9** Fade In on: RMS of the first 10 % of a reversed noise segment is at least 12 dB under the middle. Fade Out the same on the last 5 %. Crossfade 8 ms: no click across boundaries on a sine. Report the step with a 1 ms crossfade.
- **B10** Mix 50: dry gain 1, wet gain 1 (±0.05 dB).
- **B11** 4 Bars at 30 BPM: segment clamped to 16 s. Report the ring size in MB at each sample rate. No allocation in `process` (checked by code review and the ASan quick run).
- **B12** CPU per instance, Continuous at 48 kHz: report it (target below 1 % of a 512 block).

### C, ReverseReverbTests.cpp

- **C1** `envelopeAt` is 0 before the pre-delay, rises monotonically up to the fade start, peaks at T − fadeLen, and is 0 after the pre-delay + T.
- **C2** Impulse in, Mix 100: wet RMS over 10 windows across T never drops by more than 1 dB from one window to the next. The last 20 % is at least 30 dB above the first 10 %. With Fade 0, the wet is below −90 dBFS from the pre-delay + T + 20 ms on. With Fade 100, the decay lasts at least 25 % of T.
- **C3** Zero latency: `conv.getLatency() == 0`; no wet energy before the pre-delay; onset at the pre-delay ±1 sample.
- **C4** Mono impulse: L/R wet correlation |ρ| < 0.3.
- **C5** Tone 0 vs 100: spectral centroid apart by more than one octave. The centroid in the last 20 % of the swell is above the first 20 %.
- **C6** White noise, Mix 100: wet RMS within −9..−3 dB of the dry.
- **C7** Length changed while noise plays: no NaN, no click; the swap completes within 500 ms of wall time. Worst-case `process` time per 32-sample sub-block during swaps below 1 ms (report it).
- **C8** Through the chain: stage asleep (bit-exact) after off + hold.
- **C9** Sync 1/2 at 120 BPM resolved by the processor: the swell ends at the pre-delay + 1.000 s ±5 ms.
- **C10** At 44.1, 48, 96 and 192 kHz the swell end time is correct. CPU at 2 s/48 kHz and 8 s/192 kHz reported.
- **C11** IR ready right after `prepare` with no message loop. Destroying the engine while the worker builds: no crash (ASan).

### D, ReversePageTests.cpp and the IllustrationTests layout check

- **D1** The rack holds exactly [Reverse, Delay, Reverse Reverb, Reverb], with no unimplemented effect. Each power control is bound in both directions.
- **D2** At 1440×810 (and 0.6×, 1.5×): every control inside its module and the module inside the rack, siblings never overlap, hit targets at least 22 px, label text fits its bounds.
- **D3** Adding a test dummy module turns on the chevrons and dots; scrolling shows the last module whole. Without overflow, no chevrons.
- **D4** Clicking "1/8" sets `rfxDivision` to the 1/8 index. Setting 2 Bars lights no cell and the readout says "2 Bars". The Continuous and Fade In switches are bound.
- **D5** Delay header → detail editor holding all 10 delay parameters; Esc closes it. Reverse header → Reverse page with section B highlighted.
- **D6** Tabs are exactly {Instrument, Reverse}. Switching never moves or hides the browser or the keyboard (bounds unchanged).
- **D7** The banner's segmented control sets `rvsMode` and follows automation.
- **D8** Reverse page: three titled sections. Waveform peaks are cached (counter unchanged over 10 repaints). Overlay x positions equal the `computeSegment` frames mapped to pixels ±1 px (forward window with the stub; re-run after the merge with A).
- **D9** The tempo readout matches the processor's BPM after a block rendered with a fake playhead at 97 BPM ("97.0 BPM").
- **D10** Reverse page paint below 8 ms at 1× (report it). The required tooltip texts are present.
- **D11** Screenshots produced by `--screenshots` (scaffold captures) and checked by eye by the integrator and the owner.

### Definition of done (each package)

- `SwellKeys` (VST3/AU/Standalone) and `SwellKeysTests` build warning-free in Release.
- `SwellKeysTests <library> --reverse-only` and the full quick suite pass.
- The engine packages also pass an ASan quick run.
- The final report lists the measured numbers, any deviation from this contract, and interface requests for the integrator.

---

## 9. Scaffold notes (state after the scaffold commit)

What the scaffold delivered, and where it differs from or adds to the contract above. Packages: read this first.

**Base and merge.**
- The scaffold branch was cut from `main` at `cfdce9f`. The output level work (`Tests/LevelTests.cpp`, `runLevelTests`, the output limiter) was still uncommitted in the main working tree, which the scaffold may not touch, so it is **not** in this branch. Expect textual conflicts when it is merged in: `Source/PluginProcessor.cpp` (processBlock), `Tests/EngineTests.cpp` (main: the level flag and calls next to the reverse ones), `Tests/TestCommon.h` and `CMakeLists.txt` (the test source list). The reverse test calls sit right after `runIllustrationTests`, where `runLevelTests` goes; keep them after it.

**Behaviour unchanged.**
- With every reverse parameter at its default the output, the latency (0) and the tail are those of `cfdce9f`: the reverse stubs do nothing, `computeSegment` returns an invalid segment (every voice plays Forward), the chain's bit-exact bypass includes the two new stages (R4), the tail formula is unchanged (R5).
- The whole existing suite passes unchanged (synthetic 702 → 742 with the 40 new scaffold checks; with the library 812 → 852).

**Small additions to the contract's interfaces** (all additive):
- `ReverseTypes.h`: `kModeCount`, `kModeNames`, `modeFromIndex()`, `modeName()`, `kFallbackBpm`, `sanitiseBpm()`, `sanitiseTimeSig()` (num 1–32, den a power of two 1–32, else 4/4). `beatsFor`/`secondsFor` take `num`/`den` with 4/4 defaults.
- `SampleReverseParams::isFull()`.
- `FxContext::kMaxNoteOns = 64`.
- `EffectsChain::tempoReverseTailSeconds (settings, bpm, num, den, latencySamples, sr)` (= 2 · segmentSeconds + latency) and `EffectsChain::reverseReverbTailSeconds (settings)` (= `ReverseReverbEngine::tailSeconds`), used by `getTailLengthSeconds`.
- `LibraryService::kReverseResidentSeconds = 8` and `static wouldStream (entry, options)` (the instrument-level decision of `loadInstrument`, duplicated there).
- `SwellKeysProcessor::updateReverseServices()` is public (what the 10 Hz timer runs; tests call it directly).
- `FxRack::getEffectsPanel()` (the panel the stub wraps; D may remove it, the tests only use `getFxRack().refresh()`), `FxRack::getNumModules()`, `FxModule::getModuleId()/getTitle()/getChainPosition()`.

**Choices made where the contract left room.**
- The processor reads the play head at the **start** of `processBlock` (before the voices), so new notes latch the tempo of the current block rather than the previous one; the delay gets the same value as before. `hostBpm` keeps its pre-phase-5 meaning (raw host tempo, 120 if none); `currentSampleReverseParams().bpm` is sanitised to 30–300.
- `tempoReverse.beginBlock()` is called on **every** `process()` call, before the bit-exact early exit, so package B tracks the transport (jumps) even while everything is off.
- The Reverse Reverb hold before sleep is computed by `EffectsChain` from the settings: `(predelay + clamp(length, 0.2, 8) + 0.25 s) · sr`.
- `setStateInformation`: the default fix applies to **every** parameter absent from the restored state (not only the reverse ones), after the existing `revOn`/`dlyOn` → off rule.
- Reverse residency: one request per selected instrument (`reverseRequestedFor`), so the timer never loops even while the loader (before A) ignores `reverseResidentSeconds`. `isReverseResidencyPending()` is true from the timer's request until the delivery. A plain instrument request made while the mode is not Forward already carries `reverseResident = true`.
- Note-on offsets are collected from the merged MIDI buffer (host + on-screen keyboard), velocity-0 note-ons excluded, at most 64 per block.

**UI stubs.** `FxRack` wraps the existing `EffectsPanel` at the same bounds, so the main page looks exactly as before. `showPage()` only records the page (the Instrument page stays on screen), `openModuleEditor()` does nothing, `ReversePage`, `PageTabs`, `ModuleEditor`, `WaveformView` and the `Controls` classes are empty components that are never shown. The four new screenshot captures therefore show the current main page until D implements them.

**Pending, to switch on after package A merges.**
- R6 asserts the request path (a separate reverse-resident version is requested and delivered, running notes unaffected, no request loop). Its last assertion, `reverseResidentSeconds > 0` on the delivered version, needs the loader part of package A: it is printed as `[pending]` while `kLoaderHonoursReverseResidency` (top of `Tests/ReverseTests.cpp`) is false. The integrator sets it to true after merging A.

---

## 10. Integration notes (state after merging A, B, C and D)

Merged on the scaffold `e7de801` in the order A (`25f6976`), B (`4b47c21`), C (`1248461`), D (`9d32827`). The packages touched disjoint files: no textual conflict. The output level work of `main` (limiter, `LevelTests`) and the later `main` commits (owner's defaults, Geist typography) are **not** in this branch (see §9): they still have to be merged.

**Integrator changes.**
- `EffectsChain::process` calls `reverseReverb.setSettings` before the bit-exact early exit (package C's request): a Length / Tone / Fade / Pre-delay change made while every effect is off is built and installed at once. The engine only polls its worker and advances a pending swap on silence; the output buffers are not touched (R4 still byte-identical).
- `Tests/ReverseTests.cpp` R7, end to end on the real library (only with a library): fortissimo chord on the first-launch instrument (full run: the first instrument of every category) in Forward / Reverse / Ping-Pong / with Tempo Reverse FX synced to a 120 BPM transport / with the Reverse Reverb / all together, offline and paced in real time; toggles during a held chord; a streamed instrument ('always', memory guard at its 1.5 s floor) in Reverse, Ping-Pong and Mix 50 %, offline = paced real time with zero underruns.
- `WaveformView`: each peak column covers at least 20 ms. With two columns per design pixel, a 4 s sample gave columns shorter than one period of a mid-range note, and the min/max drew a false beating pattern over a steady note (seen on the real Rhodes screenshot).
- `Tests/ReverseReverbTests.cpp` C7b: the wait for the new IR (400 ms of wall clock) failed once on a loaded machine; it now keeps feeding the engine for up to 3 s more, with the same build-count checks.
- `Tools/Render.cpp --reverse`: Reverse, Ping-Pong, Tempo Reverse, Reverse Reverb and all-together renders of each instrument, to listen to.

**Package deviations from this contract (accepted).**
- A: user fades are linear; the internal fade is at least 2 ms and the loop crossfade at most half the segment. `Voice::Start::semis` and `StreamContext::reverseMix` added; `LoadOptions::reverseResidentBudgetBytes` (default 1 GiB) lets tests lower the budget. R6's tones are 10 s (a 6 s tone is entirely resident with 8 s reverse residency). `Instrument::reverseResidentSeconds` is set whenever the option is above 0.
- B: a second 1-byte-per-frame gate buffer (13.9 MB per instance at 48 kHz instead of 12.3 MB) keeps the delayed dry path intact when the effect is switched off with Grid Align on. Sleep and idle use an exact "nothing audible left to play" test instead of fixed 2·S timers (worst case 2·S + crossfade + 20 ms gate). Note-ons are ignored while off; in the stopped, note-anchored mode a note during a capture joins it. A transport start counts as a jump only on the synced grid. Sync off with a musical division free-runs at the current tempo (only Free uses `rfxFreeMs`). In the synced grid the host tempo is limited to 1–3000 BPM (30–300 for free-running lengths without Grid Align; the latency and, with Grid Align, the free-running lengths use the grid's tempo; the tail uses the longer of the two). A grid boundary is only taken forward: a small backward re-anchor of the extrapolated grid position on the host PPQ (below the 1/64-beat jump threshold) is ignored, so it never makes a second, tiny segment.
- C: the convolution is split: the first 2P samples of the IR in `juce::dsp::Convolution` (NonUniform 1024), the rest in its own evenly spread partitioned engine (P ≈ 43 ms), measured 4.2 % of the block at 8 s / 192 kHz instead of JUCE's 2.2 ms spikes. The input history survives an IR change (Length / Tone changes no longer restart the swell). New IRs are loaded into JUCE from the audio thread through a lock-free slot (JUCE requires loads synchronised with `process`). The rise reaches 0 dB at the start of the fade (test C1), not at T.
- D: module widths 188 / 172 / 186 / 168 (sum still 738); the Reverse module's readout is in its body; switches on the Reverse page have their label on the right; chain positions are 10 / 20 / 30 / 40 (phase 6 inserts between them); the old two-effect `EffectsPanel` became the single-effect detail panel.

---

## 11. Merge with `main` (output levels, owner's defaults, Geist, CI)

`main` at `0c3fd06` merged into this branch (a merge commit, no rebase). What `main` brought: the owner's defaults (`63d335b`: Reverb Ambient 25 %, 3.27 s, size 70, HQ; Delay on, Ping-Pong, 1/4, mix 10 %, feedback 20 %; envelope Linear, A 0, D 2 s, S 100 %, R 0.45 s; `params::legacyDefaults` keeps Exponential for states without `envCurve`), the Geist typography and wordmark (`bd412c7`), the look-ahead output limiter and louder levels (`0fb0275`, `0c3fd06`), the GitHub Actions build (`08dc15e`) and the MSVC-safe `ringMask` (`8326bf3`).

**Conflicts and how they were resolved.**
- `PluginProcessor.cpp`:
  - Chain: voices (Sample Reverse) → Tempo Reverse → Delay → Reverse Reverb → Reverb → master volume → `OutputLimiter` (main's limiter stays the very last stage, after the volume).
  - Latency: the host is told **limiter look-ahead + Grid Align segment**. `reportedLatency` became `gridAlignLatency` (the Grid Align part, still what the audio thread reads for the dry delay); `limiterLatency` holds the limiter part. A single `reportLatency()` calls `setLatencySamples (limiterLatency + gridAlignLatency)`, from the constructor, `prepareToPlay` (after the limiter is prepared and the Grid Align part recomputed) and the message-thread `updateReportedLatency`. Neither part can overwrite the other. Getters: `getGridAlignLatencySamples()`, `getOutputLimiterLatencySamples()`, `getReportedLatencySamples()` (the sum).
  - Tail: the reverse terms (Tempo Reverse 2·S + Grid Align latency, Reverse Reverb) plus main's 1.5 ms limiter look-ahead.
  - `setStateInformation`: main's `legacyDefaults` rule first (a state without `envCurve` keeps Exponential), then the branch's rule (every other absent parameter takes its default: reverse off). The effect-switch rule (`revOn`/`dlyOn` absent → off) runs before both, unchanged.
- `Parameters`: merged without textual conflict: main's `defaults` / `legacyDefaults` and the branch's `rvs*` / `rfx*` / `rrv*` (version hint 3, every reverse feature off / Forward).
- `InstrumentLoader.cpp`: both sides' helpers kept (the reverse-residency estimate and main's loud-gesture peak estimate, `readStreamed` reads past the resident part, which reverse residency only makes longer).
- `PluginEditor.cpp`, `EffectsPanel.cpp`: the branch's rack / mode badge / single-effect detail panel, with main's Geist fonts and tracking. `EffectsPanel` stays: it is the Delay / Reverb detail editor opened from the rack (`ModuleEditor`).
- Tests (`EngineTests.cpp`, `TestCommon.h`, `CMakeLists.txt`): `--level-only` and `--reverse-only` both kept; in the full run `runLevelTests` comes before the reverse tests, as §9 planned.
- README / TEST_REPORT: both sides' sections kept.

**Follow-up changes made by the merge.**
- Typography: the rule of main (tracking only on all-caps labels) applied to the rack and the Reverse page through `capsTracking (text, k)` (`SwellKeysLook.h`; main's `drawButtonText` uses it too): mixed-case switch, segment and grid labels ("Loop", "Ping-Pong", "1 Bar"), sentence-case subtitles and readouts are drawn without extra tracking. Every text is Geist.
- Reverse page latency line: "No latency added: reversed audio is one segment late" (was "Latency 0 ms", no longer true with the limiter's 1.5 ms); the Grid Align line still shows the Grid Align part only.
- `Voice::renderReverseImpl`: `ringMask` made `static constexpr` like main's fix in `renderImpl` (MSVC refuses the implicit capture in the `tap` lambda). No other MSVC-only construct was found in the reverse code (scan for local constexpr used in lambdas without a default capture, VLAs, designated initialisers).
- Tests updated where the merge changes the expectation:
  - R1: the owner's defaults (instead of the old light ones) and the envelope defaults must stay unchanged.
  - R2: a state without `envCurve` nor reverse parameters comes back Exponential with reverse off (the two restore rules together).
  - R5: no reverse latency at the defaults, the host is told the limiter's look-ahead; the tail adds the 1.5 ms look-ahead.
  - R7: the "Forward chord already passes -1 dBFS" exception (Classic marimba) is gone: every configuration must stay at or below the limiter's -1 dBFS ceiling.
  - Tempo Reverse through the processor: Grid Align values read from `getGridAlignLatencySamples()`, and a new check of the sum (limiter + Grid Align at 48 and 96 kHz, Align on / off, timer ticks, `prepareToPlay`).
  - D1: a fresh rack shows the owner's defaults (Delay and Reverb on with their values, reverse modules off).
