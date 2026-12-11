#include "WaveformView.h"
#include "../Theme/SwellKeysLook.h"
#include "../../PluginProcessor.h"
#include "../../Engine/SampleMapping/NoteNames.h"

namespace swellkeys::ui
{
namespace
{
const juce::String kDot (juce::CharPointer_UTF8 ("\xc2\xb7"));
constexpr float kHandleHit = 24.0f;   // hit width of a Start / End handle (design units)

bool near (double a, double b) noexcept { return std::abs (a - b) < 1.0e-6; }

float sampleAt (const SampleData& s, int ch, juce::int64 i) noexcept
{
    return s.isInt16 ? (float) s.channel16 (ch)[i] * (1.0f / 32768.0f) : s.channel32 (ch)[i];
}

juce::String secondsText (double s)
{
    if (s < 1.0) return juce::String (juce::roundToInt (s * 1000.0)) + " ms";
    return juce::String (s, 2) + " s";
}
}

bool WaveformView::Overlay::operator== (const Overlay& o) const noexcept
{
    return hasSample == o.hasSample && sampleIndex == o.sampleIndex && displayKey == o.displayKey && near (sampleRate, o.sampleRate)
           && near (hostRate, o.hostRate) && near (inc0, o.inc0) && startFrame == o.startFrame && endFrame == o.endFrame
           && usefulEnd == o.usefulEnd && residentEnd == o.residentEnd && streamed == o.streamed && mode == o.mode
           && segment.valid == o.segment.valid && segment.windowLo == o.segment.windowLo && segment.windowHi == o.segment.windowHi
           && near (segment.segLo, o.segment.segLo) && near (segment.segHi, o.segment.segHi) && segment.clampedByResidency == o.segment.clampedByResidency
           && near (windowLo, o.windowLo) && near (windowHi, o.windowHi) && near (startMarker, o.startMarker) && near (endMarker, o.endMarker)
           && endTooClose == o.endTooClose && near (fadeInFrames, o.fadeInFrames) && near (fadeOutFrames, o.fadeOutFrames)
           && near (crossfadeFrames, o.crossfadeFrames) && loop == o.loop;
}

WaveformView::WaveformView (SwellKeysProcessor& p) : proc (p) {}
WaveformView::~WaveformView() = default;

void WaveformView::resized()
{
    waveArea = getLocalBounds().withTrimmedTop (kHeaderHeight + 6).reduced (16, 0).withTrimmedBottom (12);
    ensurePeaks();
}

float WaveformView::frameToX (double frame) const noexcept
{
    const double span = overlay.endFrame > 0 ? (double) overlay.endFrame : 1.0;
    return (float) waveArea.getX() + (float) waveArea.getWidth() * (float) juce::jlimit (0.0, 1.0, frame / span);
}

double WaveformView::xToFrame (float x) const noexcept
{
    const double t = juce::jlimit (0.0, 1.0, (double) (x - (float) waveArea.getX()) / juce::jmax (1.0, (double) waveArea.getWidth()));
    return t * (double) overlay.endFrame;
}

juce::Rectangle<int> WaveformView::getHandleBounds (bool endHandle) const noexcept
{
    if (! overlay.hasSample) return {};
    const float x = frameToX (endHandle ? overlay.endMarker : overlay.startMarker);
    return juce::Rectangle<float> (kHandleHit, (float) waveArea.getHeight()).withCentre ({ x, (float) waveArea.getCentreY() }).toNearestInt();
}

juce::String WaveformView::getStreamNote() const
{
    if (! overlay.hasSample || ! overlay.streamed) return {};
    const bool clamped = overlay.segment.valid ? overlay.segment.clampedByResidency
                                               : (double) juce::jmax ((juce::int64) 0, overlay.residentEnd - 3) < (double) overlay.usefulEnd;
    if (! clamped) return {};
    const double secs = (overlay.windowHi - (double) overlay.startFrame) / juce::jmax (1.0, overlay.sampleRate);
    return "Streamed: reverse uses the first " + juce::String (juce::jmax (0.0, secs), 2) + " s";
}

void WaveformView::refresh()
{
    auto inst = proc.getLoadedInstrument();
    const int key = proc.getDisplayKey();
    const auto params = proc.currentSampleReverseParams();
    const double rate = proc.getCurrentSampleRate() > 0.0 ? proc.getCurrentSampleRate() : 48000.0;

    Overlay o;
    o.displayKey = key;
    o.mode = params.mode;
    o.hostRate = rate;
    o.loop = params.loop;
    juce::String title;
    if (inst != nullptr && key >= 0 && ! inst->zones.empty())
    {
        int candidates[KeyMap::kMaxCandidates];
        const int n = inst->keyMap.find (inst->zones, juce::jlimit (0, 127, key), 100, false, candidates);
        if (n > 0 && juce::isPositiveAndBelow (inst->zones[(size_t) candidates[0]].sampleIndex, (int) inst->samples.size()))
        {
            const auto& zone = inst->zones[(size_t) candidates[0]];
            const auto& s = inst->samples[(size_t) zone.sampleIndex];
            o.hasSample = s.endFrame > 0;
            o.sampleIndex = zone.sampleIndex;
            o.sampleRate = s.sampleRate;
            o.startFrame = s.startFrame;
            o.endFrame = s.endFrame;
            o.streamed = s.isStreamed();
            o.residentEnd = s.isStreamed() ? s.numFrames : s.endFrame;
            o.usefulEnd = s.usefulEndFrame > s.startFrame + 64 ? s.usefulEndFrame : s.endFrame;
            o.inc0 = reverse::playbackIncrement (s, zone, key, 0.0f, rate);
            o.segment = reverse::computeSegment (s, params, o.inc0, rate);
            if (o.segment.valid)
            {
                o.windowLo = (double) o.segment.windowLo;
                o.windowHi = (double) o.segment.windowHi;
            }
            else
            {
                // The same window definition as the engine (Documentation/PHASE5_DESIGN.md §1.1), for the markers.
                const juce::int64 residentLimit = s.isStreamed() ? s.numFrames - 3 : s.endFrame;
                o.windowLo = (double) s.startFrame;
                o.windowHi = (double) juce::jmax (s.startFrame, juce::jmin (o.usefulEnd, residentLimit));
            }
            const double len = o.windowHi - o.windowLo;
            const float endPct = juce::jmax (params.endPct, params.startPct + 5.0f);
            o.endTooClose = params.endPct < params.startPct + 5.0f;
            o.startMarker = o.windowLo + (double) params.startPct * 0.01 * len;
            o.endMarker = o.windowLo + (double) juce::jmin (100.0f, endPct) * 0.01 * len;
            const double framesPerMs = rate * 0.001 * o.inc0;   // host ms -> source frames at note-on speed
            o.fadeInFrames = (double) params.fadeInMs * framesPerMs;
            o.fadeOutFrames = (double) params.fadeOutMs * framesPerMs;
            o.crossfadeFrames = (double) params.crossfadeMs * framesPerMs;
            const auto file = juce::File::createFileWithoutCheckingPath ("/" + s.relativePath.replaceCharacter ('\\', '/')).getFileName();
            title << midiNoteName (key) << "   " << kDot << "   " << (file.isNotEmpty() ? file : juce::String ("sample")) << "   " << kDot << "   "
                  << secondsText ((double) s.endFrame / juce::jmax (1.0, s.sampleRate));
            if (s.isStreamed()) title << "   " << kDot << "   streamed";
        }
    }
    if (title.isEmpty()) title = inst == nullptr ? juce::String ("No instrument loaded") : juce::String ("No sample on this key");

    const double bpm = proc.getHostBpm();
    juce::String tempo;
    if (proc.hasHostTempo())
        tempo << juce::String (bpm, 1) << " BPM   " << kDot << "   " << proc.getTimeSigNumerator() << "/" << proc.getTimeSigDenominator() << "   " << kDot << "   host";
    else
        tempo << juce::String (juce::roundToInt (reverse::sanitiseBpm (bpm))) << " BPM (no host tempo)";

    const bool instChanged = inst.get() != instrument.get();
    instrument = inst;
    if (instChanged || ! (o == overlay) || title != titleText || tempo != tempoText)
    {
        overlay = o;
        titleText = title;
        tempoText = tempo;
        ensurePeaks();
        repaint();
    }
}

void WaveformView::releaseInstrument()
{
    instrument = nullptr;
    overlay = {};
    titleText.clear();
    tempoText.clear();
    std::vector<float>().swap (mins);
    std::vector<float>().swap (maxs);
    peakLevel = 0.0f;
    peaksFor = nullptr;
    peaksSample = -1;
    peaksColumns = 0;
    peakLayer = {};
    peakLayerKey = {};
    if (dragging >= 0)   // hidden mid-drag: the host gesture still ends
        if (auto* p = proc.apvts.getParameter (dragging == 1 ? params::id::rvsEnd : params::id::rvsStart)) p->endChangeGesture();
    dragging = -1;
    hoverHandle = -1;
}

void WaveformView::ensurePeaks()
{
    const int columns = juce::jmax (1, waveArea.getWidth() * 2);
    if (instrument == nullptr || ! overlay.hasSample)
    {
        mins.clear(); maxs.clear();
        peaksFor = nullptr; peaksSample = -1; peaksColumns = 0;
        return;
    }
    if (peaksFor == instrument.get() && peaksSample == overlay.sampleIndex && peaksColumns == columns) return;
    const auto& s = instrument->samples[(size_t) overlay.sampleIndex];
    mins.assign ((size_t) columns, 0.0f);
    maxs.assign ((size_t) columns, 0.0f);
    const double span = (double) juce::jmax ((juce::int64) 1, s.endFrame);
    const juce::int64 resident = juce::jmin (s.numFrames, s.endFrame);
    // Each column covers at least 20 ms (centred on it): with columns shorter than the tone's period, the min/max of
    // each column would catch only part of a cycle and draw a false beating pattern (moire) over a steady note.
    const auto minSpan = (juce::int64) std::ceil (0.02 * (s.sampleRate > 0.0 ? s.sampleRate : 44100.0));
    for (int c = 0; c < columns; ++c)
    {
        auto a = (juce::int64) ((double) c / columns * span);
        auto b = juce::jmax (a + 1, (juce::int64) ((double) (c + 1) / columns * span));
        if (b - a < minSpan)
        {
            const auto grow = (minSpan - (b - a)) / 2;
            a = juce::jmax ((juce::int64) 0, a - grow);
            b = b + grow;
        }
        b = juce::jmin (resident, b);
        float lo = 0.0f, hi = 0.0f;
        for (int ch = 0; ch < juce::jmax (1, s.numChannels); ++ch)
            for (auto i = a; i < b; ++i)
            {
                const float v = sampleAt (s, ch, i);
                lo = juce::jmin (lo, v);
                hi = juce::jmax (hi, v);
            }
        mins[(size_t) c] = lo;
        maxs[(size_t) c] = hi;
    }
    peakLevel = 0.0f;
    for (size_t c = 0; c < mins.size(); ++c) peakLevel = juce::jmax (peakLevel, -mins[c], maxs[c]);
    peaksFor = instrument.get();
    peaksSample = overlay.sampleIndex;
    peaksColumns = columns;
    ++peakComputations;
}

void WaveformView::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    juce::ColourGradient fill (colours::surface, r.getX(), r.getY(), colours::panel, r.getX(), r.getBottom(), false);
    g.setGradientFill (fill);
    g.fillRoundedRectangle (r, 12.0f);
    g.setColour (colours::border.withAlpha (0.8f));
    g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.0f);

    // Header: note, file, duration; tempo on the right.
    auto header = getLocalBounds().removeFromTop (kHeaderHeight + 6).reduced (16, 0).withTrimmedTop (6).toFloat();
    g.setColour (colours::champagne);
    drawSpacedText (g, "WAVEFORM", header.withWidth (92.0f), uiFont (12.0f, true), 0.25f, juce::Justification::centredLeft);
    g.setColour (colours::text.withAlpha (0.85f));
    g.setFont (uiFont (13.0f));
    g.drawText (titleText, header.withTrimmedLeft (100.0f).withTrimmedRight (300.0f), juce::Justification::centredLeft, true);
    g.setColour (proc.hasHostTempo() ? colours::glow : colours::textDim);
    g.setFont (uiFont (13.0f, true));
    g.drawText (tempoText, header.withTrimmedLeft (header.getWidth() - 300.0f), juce::Justification::centredRight, true);

    const auto wa = waveArea.toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (wa, 8.0f);
    g.setColour (colours::border.withAlpha (0.6f));
    g.drawRoundedRectangle (wa.reduced (0.5f), 8.0f, 1.0f);
    if (! overlay.hasSample || mins.empty())
    {
        g.setColour (colours::textDim);
        g.setFont (uiFont (13.0f));
        g.drawText (titleText, wa, juce::Justification::centred);
        return;
    }

    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (waveArea.reduced (1));
    const auto& o = overlay;
    const bool reverseMode = o.mode != reverse::Mode::forward;
    const bool seg = reverseMode && o.segment.valid;
    // Shown normalised (the library's samples peak anywhere from -30 to 0 dBFS): the shape matters here, not the level.
    const float mid = wa.getCentreY(), halfH = (wa.getHeight() * 0.5f - 8.0f) / juce::jmax (1.0e-4f, peakLevel);
    const float xLead = frameToX ((double) o.startFrame), xUseful = frameToX ((double) o.usefulEnd);
    const float xRes = frameToX ((double) o.residentEnd);
    const float xSegLo = seg ? frameToX (o.segment.segLo) : 0.0f, xSegHi = seg ? frameToX (o.segment.segHi) : 0.0f;

    // Read segment: a lit band behind the peaks.
    if (seg)
    {
        juce::ColourGradient band (colours::champagne.withAlpha (0.14f), xSegLo, 0.0f, colours::champagne.withAlpha (0.05f), xSegHi, 0.0f, false);
        g.setGradientFill (band);
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xSegLo, wa.getY(), xSegHi, wa.getBottom()));
    }

    // Peaks (two columns per design pixel): the read part lit, trims dimmed. Each run of columns of one kind is one
    // outline (top envelope, then bottom envelope back): a few polygons instead of thousands of rectangles. Drawn into
    // a cached image at the screen's pixel density.
    const float scale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const std::array<float, 9> key { scale, wa.getWidth(), wa.getHeight(), xLead, xUseful, xRes,   // + the peaks themselves
                                     seg ? xSegLo : (reverseMode ? -1.0f : -2.0f), seg ? xSegHi : 0.0f, (float) peakComputations };
    bool sameKey = peakLayer.isValid();
    for (size_t i = 0; i < key.size() && sameKey; ++i) sameKey = std::abs (key[i] - peakLayerKey[i]) < 0.01f;
    if (! sameKey)
    {
        ++peakLayerRenders;
        peakLayerKey = key;
        peakLayer = juce::Image (juce::Image::ARGB, juce::roundToInt (wa.getWidth() * scale), juce::roundToInt (wa.getHeight() * scale), true);
        juce::Graphics pg (peakLayer);
        pg.addTransform (juce::AffineTransform::translation (-wa.getX(), -wa.getY()).scaled (scale));
        juce::Path lit, normal, dim;
        const int columns = (int) mins.size();
        const float colW = wa.getWidth() / (float) columns;
        auto kindOf = [&] (int c)
        {
            const float cx = wa.getX() + ((float) c + 0.5f) * colW;
            if (cx < xLead || cx > xUseful) return 0;
            return (seg ? (cx >= xSegLo && cx <= xSegHi) : (! reverseMode)) ? 2 : 1;
        };
        auto topOf = [&] (int c) { return juce::jmin (mid - maxs[(size_t) c] * halfH, mid - 0.5f); };
        auto bottomOf = [&] (int c) { return juce::jmax (mid - mins[(size_t) c] * halfH, mid + 0.5f); };
        const int lastColumn = juce::jmin (columns, (int) std::ceil ((xRes - wa.getX()) / colW));
        for (int start = 0; start < lastColumn;)
        {
            const int kind = kindOf (start);
            int end = start + 1;
            while (end < lastColumn && kindOf (end) == kind) ++end;
            auto& path = kind == 2 ? lit : (kind == 1 ? normal : dim);
            path.startNewSubPath (wa.getX() + (float) start * colW, topOf (start));
            for (int c = start; c < end; ++c)
            {
                const float x = wa.getX() + (float) c * colW;
                path.lineTo (x, topOf (c));
                path.lineTo (x + colW, topOf (c));
            }
            for (int c = end - 1; c >= start; --c)
            {
                const float x = wa.getX() + (float) c * colW;
                path.lineTo (x + colW, bottomOf (c));
                path.lineTo (x, bottomOf (c));
            }
            path.closeSubPath();
            start = end;
        }
        pg.setColour (colours::textDim.withAlpha (0.35f));
        pg.fillPath (dim);
        pg.setColour (colours::champagne.withAlpha (0.55f));
        pg.fillPath (normal);
        pg.setColour (colours::glow.withAlpha (0.95f));
        pg.fillPath (lit);
    }
    g.drawImage (peakLayer, wa, juce::RectanglePlacement::stretchToFit);
    g.setColour (colours::border.withAlpha (0.6f));
    g.fillRect (wa.getX(), mid - 0.5f, wa.getWidth(), 1.0f);

    // Leading and trailing trims: shaded.
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (wa.getX(), wa.getY(), xLead, wa.getBottom()));
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xUseful, wa.getY(), juce::jmax (xUseful, xRes), wa.getBottom()));

    // Streamed part (not in RAM): hatched.
    if (o.streamed && xRes < wa.getRight())
    {
        const auto hatch = juce::Rectangle<float>::leftTopRightBottom (xRes, wa.getY(), wa.getRight(), wa.getBottom());
        juce::Graphics::ScopedSaveState hs (g);
        g.reduceClipRegion (hatch.toNearestInt());
        g.setColour (colours::border.withAlpha (0.55f));
        for (float x = hatch.getX() - hatch.getHeight(); x < hatch.getRight(); x += 9.0f)
            g.drawLine (x, hatch.getBottom(), x + hatch.getHeight(), hatch.getY(), 1.0f);
        const auto note = getStreamNote();
        g.setColour (colours::text.withAlpha (0.8f));
        g.setFont (uiFont (12.0f, true));
        g.drawText (note.isNotEmpty() ? note : juce::String ("Streamed from disk"), hatch.reduced (10.0f, 6.0f), juce::Justification::topLeft, true);
    }

    // Fades and loop crossfade (where the voice applies them).
    if (seg)
    {
        const float top = wa.getY() + 8.0f, bottom = wa.getBottom() - 8.0f;
        g.setColour (colours::glow.withAlpha (0.8f));
        const float fiX = frameToX (juce::jmax (o.segment.segLo, o.segment.segHi - o.fadeInFrames));
        g.drawLine (xSegHi, bottom, fiX, top, 1.2f);   // fade in from the start of the reverse read
        if (o.mode == reverse::Mode::reverse && o.loop)
        {
            const float xf = frameToX (juce::jmin (o.segment.segHi, o.segment.segLo + o.crossfadeFrames));
            g.setColour (colours::glow.withAlpha (0.18f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xSegLo, top, xf, bottom));
            g.setColour (colours::text.withAlpha (0.8f));
            g.setFont (uiFont (12.0f, true));
            g.drawText ("loop xfade", juce::Rectangle<float> (xSegLo + 4.0f, bottom - 16.0f, 80.0f, 14.0f), juce::Justification::centredLeft, false);
        }
        else if (o.mode == reverse::Mode::reverse)
        {
            const float foX = frameToX (juce::jmin (o.segment.segHi, o.segment.segLo + o.fadeOutFrames));
            g.drawLine (foX, top, xSegLo, bottom, 1.2f);   // fade out into the attack point
        }
        else if (! o.loop)
        {
            const float foX = frameToX (juce::jmax (o.segment.segLo, o.segment.segHi - o.fadeOutFrames));
            g.setColour (colours::champagne.withAlpha (0.8f));
            g.drawLine (foX, top, xSegHi, bottom, 1.2f);   // ping-pong: fade out at the end of the forward pass
        }
        // Direction: <- for Reverse, <-> for Ping-Pong.
        const float ay = wa.getY() + 12.0f;
        juce::Path arrow;
        arrow.addArrow ({ xSegHi - 4.0f, ay, xSegLo + 4.0f, ay }, 1.6f, 9.0f, 8.0f);
        if (o.mode == reverse::Mode::pingPong) arrow.addArrow ({ xSegLo + 4.0f, ay, xSegHi - 4.0f, ay }, 1.6f, 9.0f, 8.0f);
        g.setColour (colours::glow);
        g.fillPath (arrow);
    }
    else if (! reverseMode)
    {
        juce::Path arrow;
        const float ay = wa.getY() + 12.0f;
        arrow.addArrow ({ xLead + 4.0f, ay, juce::jmin (xLead + 90.0f, wa.getRight() - 8.0f), ay }, 1.6f, 9.0f, 8.0f);
        g.setColour (colours::champagne.withAlpha (0.8f));
        g.fillPath (arrow);
        g.setFont (uiFont (12.0f, true));
        g.drawText ("Forward", juce::Rectangle<float> (xLead + 100.0f, ay - 8.0f, 120.0f, 16.0f), juce::Justification::centredLeft, false);
    }
    else
    {
        g.setColour (colours::text.withAlpha (0.75f));
        g.setFont (uiFont (12.0f, true));
        g.drawText ("No reverse segment for this sample: notes play Forward", wa.reduced (12.0f, 6.0f).withHeight (16.0f), juce::Justification::centredLeft, false);
    }

    // Start and End handles (Start = the attack point the reverse ends on).
    for (int h = 0; h < 2; ++h)
    {
        const bool endH = h == 1;
        const float x = frameToX (endH ? o.endMarker : o.startMarker);
        const bool hot = hoverHandle == h || dragging == h;
        auto c = endH && o.endTooClose ? colours::danger : (hot ? colours::glow : colours::champagne);
        if (! reverseMode) c = c.withAlpha (0.45f);
        g.setColour (c);
        g.fillRect (x - 0.75f, wa.getY(), 1.5f, wa.getHeight());
        const auto tab = juce::Rectangle<float> (16.0f, 18.0f).withCentre ({ juce::jlimit (wa.getX() + 9.0f, wa.getRight() - 9.0f, x), wa.getBottom() - 11.0f });
        g.fillRoundedRectangle (tab, 3.0f);
        g.setColour (colours::background);
        g.setFont (uiFont (12.0f, true));
        g.drawText (endH ? "E" : "S", tab, juce::Justification::centred, false);
    }
}

void WaveformView::setMarkerFromX (bool endHandle, float x, bool gestureStart)
{
    auto* p = proc.apvts.getParameter (endHandle ? params::id::rvsEnd : params::id::rvsStart);
    if (p == nullptr || overlay.windowHi <= overlay.windowLo) return;
    const double pct = (xToFrame (x) - overlay.windowLo) / (overlay.windowHi - overlay.windowLo) * 100.0;
    if (gestureStart) p->beginChangeGesture();
    p->setValueNotifyingHost (p->convertTo0to1 ((float) pct));   // convertTo0to1 clamps to the parameter range
}

void WaveformView::mouseDown (const juce::MouseEvent& e)
{
    dragging = -1;
    if (! overlay.hasSample) return;
    const bool inEnd = getHandleBounds (true).contains (e.getPosition()), inStart = getHandleBounds (false).contains (e.getPosition());
    if (! inEnd && ! inStart) return;
    // Both under the mouse: the nearer one.
    const float xs = frameToX (overlay.startMarker), xe = frameToX (overlay.endMarker);
    const bool endHandle = inEnd && (! inStart || std::abs ((float) e.x - xe) < std::abs ((float) e.x - xs));
    dragging = endHandle ? 1 : 0;
    setMarkerFromX (endHandle, (float) e.x, true);
}

void WaveformView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging >= 0) setMarkerFromX (dragging == 1, (float) e.x, false);
}

void WaveformView::mouseUp (const juce::MouseEvent&)
{
    if (dragging >= 0)
        if (auto* p = proc.apvts.getParameter (dragging == 1 ? params::id::rvsEnd : params::id::rvsStart)) p->endChangeGesture();
    dragging = -1;
    repaint();
}

void WaveformView::mouseMove (const juce::MouseEvent& e)
{
    const int h = getHandleBounds (true).contains (e.getPosition()) ? 1 : getHandleBounds (false).contains (e.getPosition()) ? 0 : -1;
    if (h != hoverHandle)
    {
        hoverHandle = h;
        setMouseCursor (h >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}
}
