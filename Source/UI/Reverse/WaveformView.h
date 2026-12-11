#pragma once
#include <array>
#include <juce_audio_processors/juce_audio_processors.h>
#include "../../Engine/ReverseEngine/SampleReverse.h"

class SwellKeysProcessor;

namespace swellkeys::ui
{
// Waveform card of the Reverse page: the display key's sample (the last played key, else the middle of the
// instrument) with what Sample Reverse reads, from the engine's own maths (reverse::computeSegment): leading and
// trailing trims dimmed, Start / End handles (bound to rvsStart / rvsEnd), the read segment and its direction, the
// fades, the loop crossfade and, for streamed samples, the part that is not in RAM. Header: note, file, duration and
// the tempo the notes would get. Documentation/PHASE5_DESIGN.md §6.3.
// Everything is read on the message thread from the processor's immutable, ref-counted instrument; peaks are
// computed once per (instrument, sample, width), never in paint.
class WaveformView : public juce::Component
{
public:
    explicit WaveformView (SwellKeysProcessor&);
    ~WaveformView() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

    // Re-reads instrument, display key, parameters and tempo (message thread); repaints when something changed.
    void refresh();
    // Drops the instrument reference and every cache built from it (the Reverse page is hidden): an instrument the
    // processor and the library no longer use is freed now, not when the page is shown again. The next refresh()
    // reads everything again.
    void releaseInstrument();
    const swellkeys::Instrument* getHeldInstrument() const noexcept { return instrument.get(); }   // tests

    // What is drawn, in source frames of the displayed sample (tests compare it with the engine).
    struct Overlay
    {
        bool hasSample = false;
        int sampleIndex = -1, displayKey = -1;
        double sampleRate = 48000.0, hostRate = 48000.0, inc0 = 1.0;
        juce::int64 startFrame = 0, endFrame = 0, usefulEnd = 0, residentEnd = 0;   // residentEnd: frames in RAM
        bool streamed = false;
        reverse::Mode mode = reverse::Mode::forward;
        reverse::Segment segment;            // reverse::computeSegment (valid = the voice reads it)
        double windowLo = 0.0, windowHi = 0.0;   // reversible window (the segment's, or the same definition when invalid)
        double startMarker = 0.0, endMarker = 0.0;
        bool endTooClose = false;            // End < Start + 5 %: the engine uses Start + 5 %
        double fadeInFrames = 0.0, fadeOutFrames = 0.0, crossfadeFrames = 0.0;
        bool loop = false;
        bool operator== (const Overlay&) const noexcept;
    };
    const Overlay& getOverlay() const noexcept { return overlay; }
    juce::Rectangle<int> getWaveArea() const noexcept { return waveArea; }
    float frameToX (double frame) const noexcept;
    double xToFrame (float x) const noexcept;
    juce::Rectangle<int> getHandleBounds (bool endHandle) const noexcept;   // hit areas of the Start / End handles
    int getPeakLayerRenders() const noexcept { return peakLayerRenders; }
    int getPeakComputations() const noexcept { return peakComputations; }
    const juce::String& getTitleText() const noexcept { return titleText; }
    const juce::String& getTempoText() const noexcept { return tempoText; }
    juce::String getStreamNote() const;     // "Streamed: reverse uses the first 1.36 s" (empty when not clamped)

    static constexpr int kHeaderHeight = 30;

private:
    void ensurePeaks();
    void setMarkerFromX (bool endHandle, float x, bool gestureStart);

    SwellKeysProcessor& proc;
    swellkeys::Instrument::Ptr instrument;
    Overlay overlay;
    juce::String titleText, tempoText;
    juce::Rectangle<int> waveArea;

    // Peak cache: min / max per column of the wave area (2 columns per design pixel).
    std::vector<float> mins, maxs;
    float peakLevel = 0.0f;                 // largest |sample| of the resident part (display gain: shown normalised)
    const void* peaksFor = nullptr;
    int peaksSample = -1, peaksColumns = 0;
    int peakComputations = 0;

    // The peaks drawn once into an image, redrawn only when the sample, the size or a region boundary moves
    // (the 30 Hz refresh and the playhead repaints reuse it).
    juce::Image peakLayer;
    std::array<float, 9> peakLayerKey {};
    int peakLayerRenders = 0;

    int dragging = -1;                      // -1 none, 0 Start, 1 End
    int hoverHandle = -1;
};
}
