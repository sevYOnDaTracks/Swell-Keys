#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "WaveformView.h"
#include "../Components/Controls.h"
#include "../Components/Knob.h"
#include "../Components/EffectsPanel.h"
#include "../../Engine/Effects/ReverseReverbEngine.h"

class SwellKeysProcessor;

namespace swellkeys::ui
{
// One section card of the Reverse page: glyph, accent, title and subtitle, optional power switch, a glow when it was
// opened from the rack.
class ReverseSection : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Glyph { sample, tempo, reverb };
    ReverseSection (const juce::String& title, const juce::String& subtitle, Glyph, juce::Colour accent);
    ~ReverseSection() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    virtual void refresh() {}

    const juce::String& getTitle() const noexcept { return title; }
    juce::Colour getAccent() const noexcept { return accent; }
    void setHighlighted (bool);               // glows, then fades out over 2.5 s
    bool isHighlighted() const noexcept;      // still glowing
    bool consumeHighlightEnd() noexcept;      // true once when the glow has just ended (a last repaint)
    PowerButton* getPowerButton() const noexcept { return power.get(); }
    static constexpr int kHeaderHeight = 46, kPad = 12;

protected:
    void bindPower (juce::AudioProcessorValueTreeState&, const char* paramId, const juce::String& tip);
    bool isPowerOn() const noexcept;
    virtual void layoutSection (juce::Rectangle<int>) {}
    virtual void paintSection (juce::Graphics&) {}
    // Greys a control out (disabled and dimmed): it has no effect in the current mode.
    static void setActive (juce::Component&, bool active);
    // A section switched off dims its controls (they stay usable, as in the rack); repaints its header on a change.
    void dimForPower();

private:
    juce::String title, subtitle;
    Glyph glyph;
    juce::Colour accent;
    std::unique_ptr<PowerButton> power;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> powerAttachment;
    juce::uint32 highlightStart = 0;
    bool lastPowerOn = true;
};

// A: Sample Reverse, in the voices (no latency).
class SampleReverseSection : public ReverseSection
{
public:
    explicit SampleReverseSection (SwellKeysProcessor&);
    void refresh() override;
    SegmentedControl mode;
    Knob start, end, length, division, mix, fadeIn, fadeOut, crossfade;
    ToggleSwitch sync, loop;
    juce::String getInfoText() const { return info; }

private:
    void layoutSection (juce::Rectangle<int>) override;
    void paintSection (juce::Graphics&) override;
    SwellKeysProcessor& proc;
    juce::Rectangle<int> infoArea;
    juce::String info;
    bool infoWarn = false;
};

// B: Tempo Reverse FX (after the voices; one segment late, or Grid Align latency).
class TempoReverseSection : public ReverseSection
{
public:
    explicit TempoReverseSection (SwellKeysProcessor&);
    void refresh() override;
    ChoiceGrid grid;
    ToggleSwitch sync, continuous, fadeIn, fadeOut, align;
    Knob mix, crossfade, freeLength;
    juce::String getLatencyText() const { return latency; }
    juce::String getReadout() const { return readout; }

private:
    void layoutSection (juce::Rectangle<int>) override;
    void paintSection (juce::Graphics&) override;
    SwellKeysProcessor& proc;
    juce::Rectangle<int> readoutArea, phaseArea, latencyArea;
    juce::String latency, readout;
    float phase = 0.0f;
    bool running = false, latencyWarn = false;
};

// C: Reverse Reverb (post-swell, zero latency).
class ReverseReverbSection : public ReverseSection
{
public:
    explicit ReverseReverbSection (SwellKeysProcessor&);
    void refresh() override;
    Knob mix, length, division, predelay, tone, fade;
    ToggleSwitch sync;

private:
    void layoutSection (juce::Rectangle<int>) override;
    void paintSection (juce::Graphics&) override;
    SwellKeysProcessor& proc;
    juce::Rectangle<int> envelopeArea;
    fx::ReverseReverbSettings shown;
    bool hasShown = false;
    juce::String status;
};

// The Reverse page (content region, covers the centre and right columns): waveform card, then the three sections
// A Sample Reverse, B Tempo Reverse, C Reverse Reverb. Documentation/PHASE5_DESIGN.md §6.3.
class ReversePage : public juce::Component, private juce::Timer
{
public:
    explicit ReversePage (SwellKeysProcessor&);
    ~ReversePage() override;
    void resized() override;
    void visibilityChanged() override;
    void refresh();   // what the timer does while the page is shown (30 Hz)

    enum class Section { none, sample, tempo, reverb };
    void highlight (Section);
    Section getHighlighted() const noexcept;

    WaveformView& getWaveform() noexcept { return waveform; }
    SampleReverseSection& getSampleSection() noexcept { return sample; }
    TempoReverseSection& getTempoSection() noexcept { return tempo; }
    ReverseReverbSection& getReverbSection() noexcept { return reverb; }
    juce::Array<ReverseSection*> getSections() noexcept { return { &sample, &tempo, &reverb }; }

    static constexpr int kWaveHeight = 150, kGap = 10, kSectionGap = 12;
    static constexpr int kSampleWidth = 404, kTempoWidth = 344, kReverbWidth = 312;

private:
    void timerCallback() override { refresh(); }
    WaveformView waveform;
    SampleReverseSection sample;
    TempoReverseSection tempo;
    ReverseReverbSection reverb;
};
}
