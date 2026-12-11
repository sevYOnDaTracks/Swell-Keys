#include "ReverseReverbEngine.h"
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>

// Package C of phase 5: Documentation/PHASE5_DESIGN.md §3. See the header for the design and the threading rules.
namespace swellkeys::fx
{
namespace
{
constexpr juce::int64 kHistoryClear = std::numeric_limits<juce::int64>::max() / 4;

// Raised-cosine end fade: 2 ms at Fade 0 %, 30 % of T at Fade 100 %.
double fadeSecondsFor (double lengthSeconds, double fade) noexcept
{
    return 0.002 + juce::jlimit (0.0, 1.0, fade) * juce::jmax (0.0, 0.3 * lengthSeconds - 0.002);
}

double toneHzFor (double tone) noexcept
{
    return (double) ReverseReverbEngine::kMinToneHz
         * std::pow ((double) ReverseReverbEngine::kMaxToneHz / (double) ReverseReverbEngine::kMinToneHz, juce::jlimit (0.0, 1.0, tone));
}

// Gain envelope at 'u' seconds after the pre-delay (0 outside [0, T)).
double envelopeAfterPredelay (double u, double lengthSeconds, double fade) noexcept
{
    if (! (u >= 0.0) || u >= lengthSeconds) return 0.0;
    const double fadeLen = fadeSecondsFor (lengthSeconds, fade);
    const double riseEnd = lengthSeconds - fadeLen;
    if (u < riseEnd) return std::pow (10.0, -3.0 * (1.0 - u / riseEnd));   // -60 dB .. 0 dB, exponential (a reversed decay)
    return 0.5 * (1.0 + std::cos (juce::MathConstants<double>::pi * (u - riseEnd) / fadeLen));
}

bool differs (float a, float b, float relative, float absolute) noexcept
{
    return std::abs (a - b) > juce::jmax (absolute, relative * juce::jmax (std::abs (a), std::abs (b)));
}

// Tail partition: ~43 ms whatever the sample rate (2048 at 44.1/48 kHz, 4096 at 88.2/96, 8192 at 176.4/192).
int partitionFor (double sr) noexcept
{
    int p = 2048;
    while (p < 8192 && (double) p * 48000.0 < 2048.0 * sr * 0.97) p *= 2;
    return p;
}

int orderOf (int n) noexcept
{
    int o = 0;
    while ((1 << o) < n) ++o;
    return o;
}

// Spectra of the IR tail [2P, N): P-sample partitions zero-padded to 2P, non-negative bins, split re / im.
struct TailSpectra
{
    int segments = 0, bins = 0;
    std::array<std::vector<float>, 2> re, im;   // [channel][segment * bins + bin]
};

void buildTailSpectra (TailSpectra& t, const juce::AudioBuffer<float>& ir, int P)
{
    const int N = ir.getNumSamples(), start = 2 * P;
    t.bins = P + 1;
    t.segments = N > start ? (N - start + P - 1) / P : 0;
    juce::dsp::FFT fft (orderOf (2 * P));
    std::vector<float> work ((size_t) (4 * P), 0.0f);
    for (int c = 0; c < 2; ++c)
    {
        t.re[(size_t) c].assign ((size_t) (t.segments * t.bins), 0.0f);
        t.im[(size_t) c].assign ((size_t) (t.segments * t.bins), 0.0f);
        const float* src = ir.getReadPointer (juce::jmin (c, ir.getNumChannels() - 1));
        for (int s = 0; s < t.segments; ++s)
        {
            std::fill (work.begin(), work.end(), 0.0f);
            const int from = start + s * P, count = juce::jmin (P, N - from);
            std::copy (src + from, src + from + count, work.begin());
            fft.performRealOnlyForwardTransform (work.data(), true);
            float* re = t.re[(size_t) c].data() + (size_t) (s * t.bins);
            float* im = t.im[(size_t) c].data() + (size_t) (s * t.bins);
            for (int k = 0; k < t.bins; ++k) { re[k] = work[(size_t) (2 * k)]; im[k] = work[(size_t) (2 * k + 1)]; }
        }
    }
}

void complexMac (float* __restrict accRe, float* __restrict accIm, const float* __restrict xRe, const float* __restrict xIm,
                 const float* __restrict hRe, const float* __restrict hIm, int n) noexcept
{
    for (int k = 0; k < n; ++k)
    {
        accRe[k] += xRe[k] * hRe[k] - xIm[k] * hIm[k];
        accIm[k] += xRe[k] * hIm[k] + xIm[k] * hRe[k];
    }
}
}

//==============================================================================
struct ReverseReverbEngine::Impl
{
    // One generated IR: its head [0, 2P) goes to juce::dsp::Convolution, its tail [2P, N) stays here as spectra.
    struct Packet
    {
        juce::AudioBuffer<float> head;
        TailSpectra tail;
        juce::uint32 generation = 0;
        int headSamples = 0, irSamples = 0;
    };

    class Worker : public juce::Thread
    {
    public:
        explicit Worker (Impl& o) : juce::Thread ("Swell Keys reverse reverb IR"), owner (o) {}
        void run() override { owner.workerLoop (*this); }
    private:
        Impl& owner;
    };

    // Destroyed last: the convolution (and its engine queue) go first.
    juce::SharedResourcePointer<juce::dsp::ConvolutionMessageQueue> queue;
    std::unique_ptr<juce::dsp::Convolution> conv;

    double sr = 48000.0;
    int maxBlock = 32;
    std::vector<float> scratchL, scratchR, silence, discard;

    // Requested IR parameters: written by setSettings (audio thread), read by the worker and prepare().
    std::atomic<float> reqLength { ReverseReverbSettings().lengthSeconds }, reqPredelay { ReverseReverbSettings().predelayMs },
                       reqTone { ReverseReverbSettings().tone }, reqFade { ReverseReverbSettings().fade };
    std::atomic<juce::uint32> requestGen { 0 }, loadedGen { 0 }, builtGenPublished { 0 };
    ReverseReverbSettings lastRequested = sanitised (ReverseReverbSettings());   // audio thread

    // Worker -> audio thread (newest IR) and audio thread -> worker (finished packets, freed off the audio thread).
    std::atomic<Packet*> pending { nullptr }, spent { nullptr };
    static constexpr int kRetireSlots = 8;
    std::array<Packet*, kRetireSlots> retired {};
    int retiredCount = 0;

    std::atomic<int> headSamplesNow { 0 }, expectedHeadSamples { 0 }, irSamplesNow { 0 }, buildCount { 0 }, latency { 0 };
    std::atomic<int> crossfadeLeft { 0 };     // JUCE's head crossfade still to run (samples); audio thread writes
    std::atomic<bool> tailSettled { true };   // no tail switch waiting or crossfading; audio thread writes
    std::atomic<bool> prepared { false }, nonRealtime { false };
    juce::int64 samplesSinceInput = kHistoryClear;
    bool processedSinceSettings = false;
    juce::uint32 builtGen = 0;   // worker (and prepare, while the worker is stopped)
    int lastHeadSamples = 0;     // worker (and prepare)

    // The tail: uniformly partitioned overlap-save convolution of IR [2P, N), its multiply-accumulate spread evenly
    // over the partition period (no CPU burst), its input spectra kept across IR changes (no dip: a new IR applies
    // to the whole history at once, crossfaded over one partition).
    int P = 2048, bins = 2049, maxSegments = 0;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> fftBuf;
    std::array<std::vector<float>, 2> inBlock, fdlRe, fdlIm, accRe, accIm, oldAccRe, oldAccIm, outCur, outNext, outCurOld, outNextOld;
    int fdlHead = 0, q = 0, macDone = 0;
    Packet* cur = nullptr;    // tail in use
    Packet* old = nullptr;    // previous tail, still accumulated during the period after a switch
    Packet* next = nullptr;   // head already handed to JUCE, tail waiting for the next partition boundary
    bool playingCrossfade = false;

    std::unique_ptr<Worker> worker;

    ~Impl()
    {
        stopWorker();
        dropPackets();
        conv.reset();
    }

    ReverseReverbSettings requested() const noexcept
    {
        ReverseReverbSettings s;
        s.lengthSeconds = reqLength.load (std::memory_order_relaxed);
        s.predelayMs = reqPredelay.load (std::memory_order_relaxed);
        s.tone = reqTone.load (std::memory_order_relaxed);
        s.fade = reqFade.load (std::memory_order_relaxed);
        return s;
    }

    void stopWorker()
    {
        if (worker != nullptr)
        {
            worker->signalThreadShouldExit();
            worker->notify();
            worker->stopThread (-1);   // joins (an IR build in progress finishes first)
            worker.reset();
        }
    }

    void dropPackets()
    {
        delete pending.exchange (nullptr);
        delete spent.exchange (nullptr);
        for (auto** p : { &cur, &old, &next }) { delete *p; *p = nullptr; }
        for (int i = 0; i < retiredCount; ++i) delete retired[(size_t) i];
        retiredCount = 0;
    }

    // Worker / prepare: the whole IR, split into the JUCE head and the tail spectra.
    Packet* makePacket (const ReverseReverbSettings& s, juce::uint32 gen)
    {
        auto ir = buildImpulse (s, sr);
        auto* p = new Packet();
        p->generation = gen;
        p->irSamples = ir.getNumSamples();
        int headLen = juce::jmin (p->irSamples, 2 * P);
        // Every new head differs in length from the previous one (one trailing zero sample if needed): the audio
        // thread then knows exactly when JUCE has installed its engine (getCurrentIRSize), even for a Tone change.
        const int stored = headLen == lastHeadSamples ? headLen + 1 : headLen;
        p->head.setSize (2, stored);
        p->head.clear();
        for (int c = 0; c < 2; ++c) p->head.copyFrom (c, 0, ir, c, 0, headLen);
        p->headSamples = stored;
        lastHeadSamples = stored;
        buildTailSpectra (p->tail, ir, P);
        return p;
    }

    void workerLoop (juce::Thread& thread)
    {
        double lastBuildMs = -1.0e9;
        while (! thread.threadShouldExit())
        {
            thread.wait (nonRealtime.load() ? kPollMsOffline : kPollMs);
            if (thread.threadShouldExit()) break;
            delete spent.exchange (nullptr, std::memory_order_acq_rel);

            const auto gen = requestGen.load (std::memory_order_acquire);
            const double now = juce::Time::getMillisecondCounterHiRes();
            if (gen == builtGen || (! nonRealtime.load() && now - lastBuildMs < (double) kDebounceMs)) continue;

            auto* packet = makePacket (sanitised (requested()), gen);
            delete pending.exchange (packet, std::memory_order_acq_rel);   // an IR the audio thread never took is replaced
            builtGen = gen;
            builtGenPublished.store (gen, std::memory_order_release);
            lastBuildMs = juce::Time::getMillisecondCounterHiRes();
            ++buildCount;
        }
    }

    //==========================================================================
    // Audio thread.
    int crossfadeSamples() const noexcept { return (int) std::ceil (0.05 * sr) + 2 * maxBlock; }   // JUCE's 50 ms

    void retire (Packet* p) noexcept
    {
        if (p == nullptr) return;
        jassert (retiredCount < kRetireSlots);
        retired[(size_t) retiredCount++] = p;
    }

    void flushRetired() noexcept
    {
        while (retiredCount > 0)
        {
            Packet* expected = nullptr;
            if (! spent.compare_exchange_strong (expected, retired[(size_t) (retiredCount - 1)], std::memory_order_acq_rel)) return;
            --retiredCount;
        }
    }

    // Takes a finished IR (wait-free, no allocation): its head goes to JUCE now, its tail at the next boundary.
    void collectPending() noexcept
    {
        flushRetired();
        if (next != nullptr || retiredCount > kRetireSlots - 3) return;
        if (pending.load (std::memory_order_relaxed) == nullptr) return;
        auto* p = pending.exchange (nullptr, std::memory_order_acq_rel);
        if (p == nullptr) return;
        conv->loadImpulseResponse (std::move (p->head), sr, juce::dsp::Convolution::Stereo::yes,
                                   juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
        expectedHeadSamples.store (p->headSamples, std::memory_order_relaxed);
        crossfadeLeft.store (crossfadeSamples(), std::memory_order_relaxed);
        tailSettled.store (false, std::memory_order_relaxed);
        next = p;
        loadedGen.store (p->generation, std::memory_order_release);
    }

    bool swapInProgress() const noexcept
    {
        return headSamplesNow.load (std::memory_order_relaxed) != expectedHeadSamples.load (std::memory_order_relaxed)
            || crossfadeLeft.load (std::memory_order_relaxed) > 0 || ! tailSettled.load (std::memory_order_relaxed);
    }

    bool historyClear() const noexcept
    {
        return samplesSinceInput > (juce::int64) irSamplesNow.load (std::memory_order_relaxed) + 4 * P + 2 * kHeadSize + maxBlock;
    }

    void tailReset() noexcept
    {
        for (int c = 0; c < 2; ++c)
            for (auto* v : { &inBlock[(size_t) c], &fdlRe[(size_t) c], &fdlIm[(size_t) c], &accRe[(size_t) c], &accIm[(size_t) c],
                             &oldAccRe[(size_t) c], &oldAccIm[(size_t) c], &outCur[(size_t) c], &outNext[(size_t) c],
                             &outCurOld[(size_t) c], &outNextOld[(size_t) c] })
                std::fill (v->begin(), v->end(), 0.0f);
        fdlHead = q = macDone = 0;
        retire (old);
        old = nullptr;
        playingCrossfade = false;
        tailSettled.store (next == nullptr, std::memory_order_relaxed);
    }

    int activeSegments() const noexcept
    {
        int s = cur != nullptr ? cur->tail.segments : 0;
        if (old != nullptr) s = juce::jmax (s, old->tail.segments);
        return s;
    }

    void runMacs (int target) noexcept
    {
        for (int s = macDone; s < target; ++s)
        {
            const int slot = (fdlHead - s + maxSegments) % maxSegments;
            for (int c = 0; c < 2; ++c)
            {
                const float* xr = fdlRe[(size_t) c].data() + (size_t) (slot * bins);
                const float* xi = fdlIm[(size_t) c].data() + (size_t) (slot * bins);
                if (cur != nullptr && s < cur->tail.segments)
                    complexMac (accRe[(size_t) c].data(), accIm[(size_t) c].data(), xr, xi,
                                cur->tail.re[(size_t) c].data() + (size_t) (s * bins), cur->tail.im[(size_t) c].data() + (size_t) (s * bins), bins);
                if (old != nullptr && s < old->tail.segments)
                    complexMac (oldAccRe[(size_t) c].data(), oldAccIm[(size_t) c].data(), xr, xi,
                                old->tail.re[(size_t) c].data() + (size_t) (s * bins), old->tail.im[(size_t) c].data() + (size_t) (s * bins), bins);
            }
        }
        macDone = juce::jmax (macDone, target);
    }

    // Overlap-save: the second half of the inverse transform is the valid block.
    void inverseInto (const std::vector<float>& re, const std::vector<float>& im, std::vector<float>& dest) noexcept
    {
        const int n = 2 * P;
        for (int k = 0; k < bins; ++k) { fftBuf[(size_t) (2 * k)] = re[(size_t) k]; fftBuf[(size_t) (2 * k + 1)] = im[(size_t) k]; }
        for (int k = 1; k < P; ++k) { fftBuf[(size_t) (2 * (n - k))] = re[(size_t) k]; fftBuf[(size_t) (2 * (n - k) + 1)] = -im[(size_t) k]; }
        fft->performRealOnlyInverseTransform (fftBuf.data());
        std::copy (fftBuf.begin() + P, fftBuf.begin() + 2 * P, dest.begin());
    }

    void boundary() noexcept
    {
        runMacs (activeSegments());
        for (int c = 0; c < 2; ++c)
        {
            inverseInto (accRe[(size_t) c], accIm[(size_t) c], outNext[(size_t) c]);
            std::swap (outCur[(size_t) c], outNext[(size_t) c]);
            if (old != nullptr)
            {
                inverseInto (oldAccRe[(size_t) c], oldAccIm[(size_t) c], outNextOld[(size_t) c]);
                std::swap (outCurOld[(size_t) c], outNextOld[(size_t) c]);
            }
        }
        playingCrossfade = old != nullptr;   // the coming period crossfades from the old IR's block to the new one's
        retire (old);
        old = nullptr;

        // The block just completed enters the frequency-domain delay line.
        fdlHead = (fdlHead + 1) % maxSegments;
        for (int c = 0; c < 2; ++c)
        {
            auto& in = inBlock[(size_t) c];
            std::copy (in.begin(), in.end(), fftBuf.begin());
            std::fill (fftBuf.begin() + 2 * P, fftBuf.end(), 0.0f);
            fft->performRealOnlyForwardTransform (fftBuf.data(), true);
            float* xr = fdlRe[(size_t) c].data() + (size_t) (fdlHead * bins);
            float* xi = fdlIm[(size_t) c].data() + (size_t) (fdlHead * bins);
            for (int k = 0; k < bins; ++k) { xr[k] = fftBuf[(size_t) (2 * k)]; xi[k] = fftBuf[(size_t) (2 * k + 1)]; }
            std::copy (in.begin() + P, in.end(), in.begin());
        }

        // A new tail takes over here: both are accumulated during this period, crossfaded during the next one.
        if (next != nullptr)
        {
            old = cur;
            cur = next;
            next = nullptr;
            irSamplesNow.store (cur->irSamples, std::memory_order_relaxed);
        }
        for (int c = 0; c < 2; ++c)
            for (auto* v : { &accRe[(size_t) c], &accIm[(size_t) c], &oldAccRe[(size_t) c], &oldAccIm[(size_t) c] })
                std::fill (v->begin(), v->end(), 0.0f);
        macDone = 0;
        q = 0;
        tailSettled.store (next == nullptr && old == nullptr && ! playingCrossfade, std::memory_order_relaxed);
    }

    // Adds the tail's output to outL / outR.
    void tailProcess (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept
    {
        const float* ins[2] { inL, inR };
        float* outs[2] { outL, outR };
        int i = 0;
        while (i < n)
        {
            const int m = juce::jmin (n - i, P - q);
            for (int c = 0; c < 2; ++c)
            {
                std::copy (ins[c] + i, ins[c] + i + m, inBlock[(size_t) c].begin() + P + q);
                const float* now = outCur[(size_t) c].data() + q;
                float* o = outs[c] + i;
                if (playingCrossfade)
                {
                    const float* was = outCurOld[(size_t) c].data() + q;
                    for (int j = 0; j < m; ++j)
                    {
                        const float g = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * ((float) (q + j) + 0.5f) / (float) P);
                        o[j] += was[j] + g * (now[j] - was[j]);
                    }
                }
                else
                    juce::FloatVectorOperations::add (o, now, m);
            }
            q += m;
            i += m;
            const int total = activeSegments();
            runMacs (q >= P ? total : (int) ((juce::int64) total * q / P));   // spread evenly over the period
            if (q >= P) boundary();
        }
    }

    // One chunk (<= maxBlock): the JUCE head writes the output, the tail adds to it.
    void runChunk (const float* l, const float* r, float* outL, float* outR, int len, bool sound) noexcept
    {
        const float* ins[2] { l, r };
        float* outs[2] { outL, outR };
        juce::dsp::AudioBlock<const float> inBlockJ (ins, 2, (size_t) len);
        juce::dsp::AudioBlock<float> outBlockJ (outs, 2, (size_t) len);
        conv->process (juce::dsp::ProcessContextNonReplacing<float> (inBlockJ, outBlockJ));
        tailProcess (l, r, outL, outR, len);
        samplesSinceInput = sound ? 0 : juce::jmin (kHistoryClear, samplesSinceInput + len);
        const int nowSamples = conv->getCurrentIRSize();
        headSamplesNow.store (nowSamples, std::memory_order_relaxed);
        const int left = crossfadeLeft.load (std::memory_order_relaxed);
        if (nowSamples == expectedHeadSamples.load (std::memory_order_relaxed) && left > 0)
            crossfadeLeft.store (juce::jmax (0, left - len), std::memory_order_relaxed);
    }

    // Stage idle or asleep (process() not called during the last host block) with a silent history: feeds silence
    // so that the new IR is installed now. Zeros into a silent history change nothing, and the next note then starts
    // in the new IR (JUCE's head engine would otherwise start empty in the middle of it).
    void advanceIdleSwap() noexcept
    {
        if (! swapInProgress() || ! historyClear()) return;
        const bool headInstalled = headSamplesNow.load (std::memory_order_relaxed) == expectedHeadSamples.load (std::memory_order_relaxed);
        const int chunks = headInstalled ? 16 : 1;   // waiting for JUCE's background build: one poll per block
        for (int c = 0; c < chunks && swapInProgress(); ++c)
            runChunk (silence.data(), silence.data(), discard.data(), discard.data() + maxBlock, maxBlock, false);
    }
};

//==============================================================================
ReverseReverbEngine::ReverseReverbEngine() : impl (std::make_unique<Impl>()) {}
ReverseReverbEngine::~ReverseReverbEngine() = default;   // Impl: worker joined, then the convolution

ReverseReverbSettings ReverseReverbEngine::sanitised (const ReverseReverbSettings& in) noexcept
{
    const ReverseReverbSettings d;
    ReverseReverbSettings s;
    s.lengthSeconds = juce::jlimit (kMinLengthSeconds, kMaxLengthSeconds, std::isfinite (in.lengthSeconds) ? in.lengthSeconds : d.lengthSeconds);
    s.predelayMs = juce::jlimit (0.0f, kMaxPredelayMs, std::isfinite (in.predelayMs) ? in.predelayMs : d.predelayMs);
    s.tone = juce::jlimit (0.0f, 1.0f, std::isfinite (in.tone) ? in.tone : d.tone);
    s.fade = juce::jlimit (0.0f, 1.0f, std::isfinite (in.fade) ? in.fade : d.fade);
    return s;
}

float ReverseReverbEngine::envelopeAt (const ReverseReverbSettings& in, float tSeconds) noexcept
{
    const auto s = sanitised (in);
    return (float) envelopeAfterPredelay ((double) tSeconds - (double) s.predelayMs * 0.001, (double) s.lengthSeconds, (double) s.fade);
}

double ReverseReverbEngine::tailSeconds (const ReverseReverbSettings& in) noexcept
{
    const auto s = sanitised (in);
    return (double) s.predelayMs * 0.001 + (double) s.lengthSeconds + 0.1;
}

juce::AudioBuffer<float> ReverseReverbEngine::buildImpulse (const ReverseReverbSettings& in, double sampleRate)
{
    const auto s = sanitised (in);
    const double rate = sampleRate > 0.0 ? sampleRate : 48000.0;
    const double T = (double) s.lengthSeconds;
    const int pre = (int) std::lround ((double) s.predelayMs * 0.001 * rate);
    const int len = juce::jmax (1, (int) std::lround (T * rate));
    juce::AudioBuffer<float> ir (2, pre + len);
    ir.clear();

    const double toneHz = toneHzFor ((double) s.tone);
    const double nyquistGuard = 0.45 * rate;
    // Fixed 120 Hz high-pass: RBJ 2nd-order Butterworth.
    const double w0 = juce::MathConstants<double>::twoPi * (double) kHighPassHz / rate;
    const double cw = std::cos (w0), alpha = std::sin (w0) / juce::MathConstants<double>::sqrt2;   // Q = 1 / sqrt 2
    const double a0 = 1.0 + alpha;
    const double hb0 = (1.0 + cw) * 0.5 / a0, hb1 = -(1.0 + cw) / a0, hb2 = hb0, ha1 = -2.0 * cw / a0, ha2 = (1.0 - alpha) / a0;
    const double targetEnergy = std::pow (10.0, (double) kNoiseGainDb / 10.0);
    const juce::uint32 seeds[2] { 0x9E3779B9u, 0x7F4A7C15u };   // fixed: reproducible, and L / R independent

    for (int c = 0; c < 2; ++c)
    {
        auto* out = ir.getWritePointer (c) + pre;
        juce::uint32 state = seeds[c];
        double lp = 0.0, x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0, energy = 0.0;
        for (int n = 0; n < len; ++n)
        {
            state ^= state << 13; state ^= state >> 17; state ^= state << 5;   // xorshift32
            const double white = ((double) (state >> 8) * (1.0 / 16777216.0) * 2.0 - 1.0) * 1.7320508075688772;   // unit variance
            const double u = (double) n / rate, r = u / T;
            const double fc = juce::jmin (nyquistGuard, toneHz * (0.25 + 0.75 * r * r));
            const double a = 1.0 - std::exp (-juce::MathConstants<double>::twoPi * fc / rate);
            lp += a * (white - lp);
            const double coloured = lp * std::sqrt ((2.0 - a) / a);   // one-pole power loss a / (2 - a) compensated
            const double hp = hb0 * coloured + hb1 * x1 + hb2 * x2 - ha1 * y1 - ha2 * y2;
            x2 = x1; x1 = coloured; y2 = y1; y1 = hp;
            const double v = hp * envelopeAfterPredelay (u, T, (double) s.fade);
            out[n] = (float) v;
            energy += v * v;
        }
        if (energy > 0.0) juce::FloatVectorOperations::multiply (out, (float) std::sqrt (targetEnergy / energy), len);
    }
    return ir;
}

void ReverseReverbEngine::prepare (double sampleRate, int maxBlockSize)
{
    auto& m = *impl;
    m.prepared = false;
    m.stopWorker();
    m.dropPackets();
    m.sr = sampleRate > 0.0 ? sampleRate : 48000.0;
    m.maxBlock = juce::jmax (1, maxBlockSize);
    m.scratchL.assign ((size_t) m.maxBlock, 0.0f);
    m.scratchR.assign ((size_t) m.maxBlock, 0.0f);
    m.silence.assign ((size_t) m.maxBlock, 0.0f);
    m.discard.assign ((size_t) m.maxBlock * 2, 0.0f);

    // The tail engine: everything allocated here, for the longest IR (pre-delay 500 ms + 8 s).
    m.P = partitionFor (m.sr);
    m.bins = m.P + 1;
    const int longest = (int) std::ceil ((double) (kMaxPredelayMs * 0.001f + kMaxLengthSeconds) * m.sr) + 2;
    m.maxSegments = juce::jmax (1, (longest - 2 * m.P + m.P - 1) / m.P + 1);
    m.fft = std::make_unique<juce::dsp::FFT> (orderOf (2 * m.P));
    m.fftBuf.assign ((size_t) (4 * m.P), 0.0f);
    for (int c = 0; c < 2; ++c)
    {
        m.inBlock[(size_t) c].assign ((size_t) (2 * m.P), 0.0f);
        m.fdlRe[(size_t) c].assign ((size_t) (m.maxSegments * m.bins), 0.0f);
        m.fdlIm[(size_t) c].assign ((size_t) (m.maxSegments * m.bins), 0.0f);
        for (auto* v : { &m.accRe, &m.accIm, &m.oldAccRe, &m.oldAccIm }) (*v)[(size_t) c].assign ((size_t) m.bins, 0.0f);
        for (auto* v : { &m.outCur, &m.outNext, &m.outCurOld, &m.outNextOld }) (*v)[(size_t) c].assign ((size_t) m.P, 0.0f);
    }

    // The first IR, synchronously. A fresh convolution per prepare: its first prepare builds a trivial engine at the
    // right spec, the second one runs the queued load (JUCE pops its queue in prepare), so the head is in place.
    const juce::dsp::ProcessSpec spec { m.sr, (juce::uint32) m.maxBlock, 2 };
    m.conv = std::make_unique<juce::dsp::Convolution> (juce::dsp::Convolution::NonUniform { kHeadSize }, *m.queue);
    m.conv->prepare (spec);
    const auto gen = m.requestGen.load (std::memory_order_acquire);
    m.lastHeadSamples = 0;
    auto* first = m.makePacket (sanitised (m.requested()), gen);
    m.conv->loadImpulseResponse (std::move (first->head), m.sr, juce::dsp::Convolution::Stereo::yes,
                                 juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
    m.conv->prepare (spec);
    m.conv->reset();
    m.cur = first;
    ++m.buildCount;
    m.builtGen = gen;
    m.builtGenPublished.store (gen);
    m.loadedGen.store (gen);
    m.expectedHeadSamples.store (first->headSamples);
    m.headSamplesNow.store (m.conv->getCurrentIRSize());
    m.irSamplesNow.store (first->irSamples);
    m.latency.store (m.conv->getLatency());
    jassert (m.conv->getLatency() == 0);
    m.crossfadeLeft.store (0);
    m.tailReset();
    m.tailSettled.store (true);
    m.processedSinceSettings = false;
    m.samplesSinceInput = kHistoryClear;
    m.prepared = true;

    m.worker = std::make_unique<Impl::Worker> (m);
    m.worker->startThread (juce::Thread::Priority::low);
}

void ReverseReverbEngine::reset() noexcept
{
    auto& m = *impl;
    if (m.conv != nullptr && m.prepared.load (std::memory_order_relaxed))
    {
        m.conv->reset();
        m.tailReset();
    }
    m.samplesSinceInput = kHistoryClear;
}

void ReverseReverbEngine::wake() noexcept
{
    // Starts clean. After a sleep the history is provably silent (the stage only sleeps after more than the whole IR
    // of gated-off input), so the costly clear of the partition buffers is skipped then.
    if (! impl->historyClear()) reset();
}

void ReverseReverbEngine::resumeFromIdle() noexcept {}

void ReverseReverbEngine::setSettings (const ReverseReverbSettings& in) noexcept
{
    auto& m = *impl;
    requestSettings (in);
    if (! m.prepared.load (std::memory_order_relaxed) || m.conv == nullptr) return;
    // Called once per host block by the chain, even while the stage is idle or asleep: new IRs are picked up here.
    m.collectPending();
    if (! m.processedSinceSettings) m.advanceIdleSwap();
    m.processedSinceSettings = false;
}

void ReverseReverbEngine::requestSettings (const ReverseReverbSettings& in) noexcept
{
    auto& m = *impl;
    const auto s = sanitised (in);
    const auto& o = m.lastRequested;
    if (differs (s.lengthSeconds, o.lengthSeconds, 0.01f, 0.0f) || differs (s.predelayMs, o.predelayMs, 0.01f, 0.5f)
        || differs (s.tone, o.tone, 0.0f, 0.005f) || differs (s.fade, o.fade, 0.0f, 0.005f))
    {
        m.lastRequested = s;
        m.reqLength.store (s.lengthSeconds, std::memory_order_relaxed);
        m.reqPredelay.store (s.predelayMs, std::memory_order_relaxed);
        m.reqTone.store (s.tone, std::memory_order_relaxed);
        m.reqFade.store (s.fade, std::memory_order_relaxed);
        m.requestGen.fetch_add (1, std::memory_order_release);   // the worker polls (5 ms offline): no signal, no lock
    }
}

bool ReverseReverbEngine::isLatestImpulseBuilt() const noexcept
{
    const auto& m = *impl;
    const auto req = m.requestGen.load (std::memory_order_acquire);
    return m.prepared.load() && (m.loadedGen.load (std::memory_order_acquire) == req || m.builtGenPublished.load (std::memory_order_acquire) == req);
}

void ReverseReverbEngine::process (const float* inL, const float* inR, float* outL, float* outR, int n) noexcept
{
    auto& m = *impl;
    if (! m.prepared.load (std::memory_order_relaxed) || m.conv == nullptr)
    {
        juce::FloatVectorOperations::clear (outL, n);
        juce::FloatVectorOperations::clear (outR, n);
        return;
    }
    m.processedSinceSettings = true;
    m.collectPending();

    for (int pos = 0; pos < n; pos += m.maxBlock)
    {
        const int len = juce::jmin (m.maxBlock, n - pos);
        bool sound = false;
        for (int i = 0; i < len; ++i)
        {
            // NaN-safe: a non-finite input would poison the convolution history for the whole IR.
            const float l = inL[pos + i], r = inR[pos + i];
            m.scratchL[(size_t) i] = std::isfinite (l) ? l : 0.0f;
            m.scratchR[(size_t) i] = std::isfinite (r) ? r : 0.0f;
            sound = sound || m.scratchL[(size_t) i] != 0.0f || m.scratchR[(size_t) i] != 0.0f;
        }
        m.runChunk (m.scratchL.data(), m.scratchR.data(), outL + pos, outR + pos, len, sound);
    }
}

void ReverseReverbEngine::setNonRealtime (bool offline) noexcept { impl->nonRealtime.store (offline, std::memory_order_relaxed); }

bool ReverseReverbEngine::isImpulseReady() const noexcept
{
    const auto& m = *impl;
    return m.prepared.load() && m.loadedGen.load (std::memory_order_acquire) == m.requestGen.load (std::memory_order_acquire)
        && m.headSamplesNow.load (std::memory_order_relaxed) == m.expectedHeadSamples.load (std::memory_order_relaxed)
        && m.crossfadeLeft.load (std::memory_order_relaxed) == 0 && m.tailSettled.load (std::memory_order_relaxed);
}

int ReverseReverbEngine::latencySamples() const noexcept { return impl->latency.load(); }
int ReverseReverbEngine::currentImpulseSamples() const noexcept { return impl->irSamplesNow.load(); }
int ReverseReverbEngine::impulseBuildCount() const noexcept { return impl->buildCount.load(); }
int ReverseReverbEngine::tailPartitionSamples() const noexcept { return impl->P; }
}
