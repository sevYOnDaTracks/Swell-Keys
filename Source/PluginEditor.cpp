#include "PluginEditor.h"
#include "BinaryData.h"
#include "Utilities/AppPaths.h"
#include "Engine/SampleMapping/NoteNames.h"

using namespace swellkeys;
using namespace swellkeys::ui;

//==============================================================================
void IconButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (colours::surface.withAlpha (over ? 1.0f : 0.75f));
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (over ? colours::champagne.withAlpha (0.7f) : colours::border);
    g.drawRoundedRectangle (r, 8.0f, 1.0f);
    const auto c = r.getCentre().translated (0.0f, down ? 0.5f : 0.0f);
    const float s = juce::jmin (r.getWidth(), r.getHeight()) * 0.22f;
    g.setColour (over ? colours::glow : colours::champagne);
    juce::Path p;
    switch (icon)
    {
        case Icon::prev: p.startNewSubPath (c.x + s * 0.5f, c.y - s); p.lineTo (c.x - s * 0.5f, c.y); p.lineTo (c.x + s * 0.5f, c.y + s); break;
        case Icon::next: p.startNewSubPath (c.x - s * 0.5f, c.y - s); p.lineTo (c.x + s * 0.5f, c.y); p.lineTo (c.x - s * 0.5f, c.y + s); break;
        case Icon::gear:
        {
            const float ro = s * 1.25f, ri = s * 0.95f;
            for (int i = 0; i < 16; ++i)
            {
                const float a = juce::MathConstants<float>::twoPi * (float) i / 16.0f;
                const float rr = (i % 2 == 0) ? ro : ri;
                const auto pt = c.getPointOnCircumference (rr, a);
                if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
            }
            p.closeSubPath();
            p.addEllipse (c.x - s * 0.42f, c.y - s * 0.42f, s * 0.84f, s * 0.84f);
            break;
        }
        case Icon::dice:
        {
            p.addRoundedRectangle (c.x - s, c.y - s, s * 2.0f, s * 2.0f, s * 0.35f);
            g.strokePath (p, juce::PathStrokeType (1.6f));
            for (auto d : { juce::Point<float> (-0.45f, -0.45f), juce::Point<float> (0.45f, 0.45f), juce::Point<float> (0, 0) })
                g.fillEllipse (c.x + d.x * s - 1.7f, c.y + d.y * s - 1.7f, 3.4f, 3.4f);
            return;
        }
    }
    g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

//==============================================================================
Knob::Knob (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& l, bool big)
    : label (l), large (big)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, 20);
    slider.setRotaryParameters (juce::degreesToRadians (225.0f), juce::degreesToRadians (495.0f), true);
    slider.setPopupDisplayEnabled (false, false, nullptr);
    slider.setDoubleClickReturnValue (true, (double) state.getParameterRange (id).convertFrom0to1 (state.getParameter (id)->getDefaultValue()));
    addAndMakeVisible (slider);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, slider);
    slider.setTooltip (state.getParameter (id)->getName (64) + " - double-click to reset");
}

void Knob::resized()
{
    auto r = getLocalBounds();
    r.removeFromBottom (large ? 0 : 22);
    slider.setBounds (r);
}

void Knob::paint (juce::Graphics& g)
{
    if (large) return;
    g.setColour (colours::textDim);
    drawSpacedText (g, label.toUpperCase(), getLocalBounds().removeFromBottom (20).toFloat(), uiFont (12.0f, true), 0.12f, juce::Justification::centred);
}

//==============================================================================
SwellKeysEditor::SwellKeysEditor (SwellKeysProcessor& p)
    : AudioProcessorEditor (&p), proc (p),
      volume (p.apvts, params::id::masterVolume, "Volume"),
      attack (p.apvts, params::id::attack, "Attack"),
      decay (p.apvts, params::id::decay, "Decay"),
      sustain (p.apvts, params::id::sustain, "Sustain"),
      release (p.apvts, params::id::release, "Release"),
      velocity (p.apvts, params::id::velocitySens, "Velocity"),
      transpose (p.apvts, params::id::transpose, "Transp."),
      fine (p.apvts, params::id::fineTune, "Fine"),
      bend (p.apvts, params::id::pitchBendRange, "Bend"),
      keyboard (p.keyboardState)
{
    setLookAndFeel (&look);
    logo = juce::ImageCache::getFromMemory (BinaryData::swell_logo_png, BinaryData::swell_logo_pngSize);

    addAndMakeVisible (content);
    for (auto* c : std::initializer_list<juce::Component*> { &prevButton, &nextButton, &randomButton, &gearButton, &volume, &attack, &decay, &sustain,
                                                              &release, &velocity, &transpose, &fine, &bend, &linButton, &expButton, &polyphonyBox,
                                                              &browser, &keyboard, &meter })
        content.addAndMakeVisible (c);

    prevButton.onClick = [this] { proc.selectRelative (-1); };
    nextButton.onClick = [this] { proc.selectRelative (+1); };
    randomButton.onClick = [this]
    {
        auto m = proc.getLibrary().model();
        if (m->instruments.size() > 1)
        {
            juce::String id = proc.getSelectedInstrumentId();
            while (id == proc.getSelectedInstrumentId())
                id = m->instruments[(size_t) random.nextInt ((int) m->instruments.size())].id;
            proc.selectInstrument (id);
        }
    };
    gearButton.onClick = [this] { showGearMenu(); };
    browser.onSelect = [this] (const juce::String& id) { proc.selectInstrument (id); };

    polyphonyBox.addItemList ({ "32 voices", "64 voices", "128 voices", "256 voices" }, 1);
    polyAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, params::id::polyphony, polyphonyBox);
    polyphonyBox.setTooltip ("Maximum number of simultaneous voices");

    for (auto* b : { &linButton, &expButton })
    {
        b->setClickingTogglesState (false);
        b->onClick = [this, b]
        {
            auto* param = proc.apvts.getParameter (params::id::envCurve);
            param->beginChangeGesture();
            param->setValueNotifyingHost (b == &expButton ? 1.0f : 0.0f);
            param->endChangeGesture();
        };
    }
    linButton.setTooltip ("Linear envelope curves (electronic, organ-like)");
    expButton.setTooltip ("Exponential envelope curves (natural decay of acoustic instruments)");

    proc.getLibrary().addChangeListener (this);
    browser.setModel (proc.getLibrary().model());
    browser.setSelected (proc.getSelectedInstrumentId());

    constrainer.setFixedAspectRatio ((double) designWidth / designHeight);
    constrainer.setSizeLimits (designWidth * 3 / 5, designHeight * 3 / 5, designWidth * 3 / 2, designHeight * 3 / 2);
    setConstrainer (&constrainer);
    setResizable (true, true);
    const auto scale = (double) paths::loadSettings().getProperty ("uiScale", 0.85);
    setSize (juce::roundToInt (designWidth * juce::jlimit (0.6, 1.5, scale)), juce::roundToInt (designHeight * juce::jlimit (0.6, 1.5, scale)));
    refreshInstrumentInfo();
    startTimerHz (30);
}

SwellKeysEditor::~SwellKeysEditor()
{
    proc.getLibrary().removeChangeListener (this);
    stopTimer();
    setLookAndFeel (nullptr);
}

void SwellKeysEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    browser.setModel (proc.getLibrary().model());
    refreshInstrumentInfo();
    content.repaint();
}

void SwellKeysEditor::paint (juce::Graphics& g) { g.fillAll (colours::background); }

void SwellKeysEditor::resized()
{
    const float scale = (float) getWidth() / (float) designWidth;
    content.setBounds (0, 0, designWidth, designHeight);
    content.setTransform (juce::AffineTransform::scale (scale));
    auto s = paths::loadSettings();
    if (auto* o = s.getDynamicObject())
        if (std::abs ((double) o->getProperty ("uiScale") - (double) scale) > 0.01)
        {
            o->setProperty ("uiScale", scale);
            paths::saveSettings (s);
        }
}

void SwellKeysEditor::layoutContent()
{
    auto r = juce::Rectangle<int> (0, 0, designWidth, designHeight);
    headerArea = r.removeFromTop (76);
    statusArea = r.removeFromBottom (30).reduced (20, 0);
    keyboardArea = r.removeFromBottom (190).reduced (20, 8);
    r.reduce (20, 10);
    auto left = r.removeFromLeft (300);
    r.removeFromLeft (16);
    rightArea = r.removeFromRight (330);
    r.removeFromRight (16);
    stageArea = r;

    browser.setBounds (left);
    keyboard.setBounds (keyboardArea.withTrimmedTop (6).withTrimmedLeft (70));

    // Header: preset strip centred, gear + volume + meter right.
    presetArea = juce::Rectangle<int> (0, 0, 470, 50).withCentre (headerArea.getCentre());
    prevButton.setBounds (presetArea.getX() - 54, presetArea.getY() + 3, 44, 44);
    nextButton.setBounds (presetArea.getRight() + 10, presetArea.getY() + 3, 44, 44);
    randomButton.setBounds (nextButton.getRight() + 10, presetArea.getY() + 3, 44, 44);
    gearButton.setBounds (headerArea.getRight() - 236, presetArea.getY() + 3, 44, 44);
    volume.setBounds (headerArea.getRight() - 150, 4, 70, 70);
    volume.slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    meter.setBounds (headerArea.getRight() - 42, 14, 14, 48);

    // Right panel: envelope + performance controls.
    auto rp = rightArea.reduced (18, 52);
    auto row1 = rp.removeFromTop (118);
    const int kw = row1.getWidth() / 4;
    for (auto* k : { &attack, &decay, &sustain, &release }) k->setBounds (row1.removeFromLeft (kw).reduced (2, 0));
    rp.removeFromTop (10);
    auto curveRow = rp.removeFromTop (34);
    linButton.setBounds (curveRow.removeFromLeft (curveRow.getWidth() / 2).reduced (6, 2));
    expButton.setBounds (curveRow.reduced (6, 2));
    rp.removeFromTop (54);
    auto row2 = rp.removeFromTop (118);
    for (auto* k : { &velocity, &transpose, &fine, &bend }) k->setBounds (row2.removeFromLeft (kw).reduced (2, 0));
    rp.removeFromTop (16);
    polyphonyBox.setBounds (rp.removeFromTop (36).reduced (6, 0));
}

void SwellKeysEditor::contentClicked (const juce::MouseEvent& e)
{
    if (presetArea.contains (e.getPosition())) showInstrumentMenu();
}

void SwellKeysEditor::paintContent (juce::Graphics& g)
{
    // Background: deep black with a soft warm light from the top centre.
    g.fillAll (colours::background);
    juce::ColourGradient light (colours::champagne.withAlpha (0.07f), designWidth * 0.5f, 60.0f,
                                juce::Colours::transparentBlack, designWidth * 0.5f, 700.0f, true);
    g.setGradientFill (light);
    g.fillRect (0, 0, designWidth, designHeight);

    // Header.
    g.setColour (colours::panel.withAlpha (0.85f));
    g.fillRect (headerArea);
    g.setColour (colours::border.withAlpha (0.6f));
    g.drawHorizontalLine (headerArea.getBottom() - 1, 0.0f, (float) designWidth);
    if (logo.isValid())
    {
        const float h = 34.0f, w = h * (float) logo.getWidth() / (float) logo.getHeight();
        g.setOpacity (0.95f);
        g.drawImage (logo, { 24.0f, (headerArea.getHeight() - h) * 0.5f, w, h }, juce::RectanglePlacement::centred);
        g.setOpacity (1.0f);
        g.setColour (colours::border);
        g.drawVerticalLine (juce::roundToInt (24.0f + w + 18.0f), 20.0f, 56.0f);
        const float tx = 24.0f + w + 36.0f;
        g.setColour (colours::text);
        drawSpacedText (g, "SWELL KEYS", { tx, 16.0f, 260.0f, 26.0f }, displayFont (22.0f), 0.32f, juce::Justification::centredLeft);
        g.setColour (colours::champagne);
        drawSpacedText (g, "PREMIUM KEYBOARD COLLECTION", { tx, 42.0f, 260.0f, 16.0f }, uiFont (10.5f, true), 0.3f, juce::Justification::centredLeft);
    }

    // Preset strip (click opens the instrument menu).
    g.setColour (colours::surface);
    g.fillRoundedRectangle (presetArea.toFloat(), 9.0f);
    g.setColour (colours::border);
    g.drawRoundedRectangle (presetArea.toFloat().reduced (0.5f), 9.0f, 1.0f);
    g.setColour (colours::text);
    g.setFont (uiFont (19.0f, true));
    auto pa = presetArea.reduced (16, 0);
    g.drawText (instName.isNotEmpty() ? instName : juce::String ("No instrument"), pa.withTrimmedBottom (14), juce::Justification::centred);
    g.setColour (colours::champagne);
    drawSpacedText (g, instCategory.toUpperCase(), pa.withTrimmedTop (28).toFloat(), uiFont (10.5f, true), 0.25f, juce::Justification::centred);
    if (proc.isLoading())
    {
        const auto bar = presetArea.toFloat().reduced (12.0f, 0).withTop ((float) presetArea.getBottom() - 4.0f).withHeight (2.0f);
        g.setColour (colours::border);
        g.fillRect (bar);
        g.setColour (colours::glow);
        g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, proc.getLoadProgress())));
    }

    // Stage: instrument identity. Illustrations arrive with the artwork (Assets/Instruments); until then a
    // vector composition in the brand colours.
    auto st = stageArea.toFloat();
    juce::ColourGradient stageFill (colours::surface, st.getX(), st.getY(), colours::panel, st.getX(), st.getBottom(), false);
    g.setGradientFill (stageFill);
    g.fillRoundedRectangle (st, 12.0f);
    g.setColour (colours::border.withAlpha (0.7f));
    g.drawRoundedRectangle (st.reduced (0.5f), 12.0f, 1.0f);
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (stageArea.reduced (1));
        const auto c = st.getCentre().translated (0.0f, -20.0f);
        for (int i = 0; i < 9; ++i)
        {
            const float rad = 60.0f + (float) i * 34.0f;
            g.setColour (colours::champagne.withAlpha (0.05f + 0.012f * (float) (8 - i)));
            g.drawEllipse (juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (c), 1.0f);
        }
        juce::ColourGradient halo (colours::champagne.withAlpha (0.12f), c.x, c.y, juce::Colours::transparentBlack, c.x, c.y + 260.0f, true);
        g.setGradientFill (halo);
        g.fillEllipse (juce::Rectangle<float> (520.0f, 520.0f).withCentre (c));
    }
    g.setColour (colours::champagne);
    drawSpacedText (g, instCategory.toUpperCase(), st.withTrimmedTop (st.getHeight() * 0.5f - 74.0f).withHeight (24.0f), uiFont (14.0f, true), 0.4f, juce::Justification::centred);
    g.setColour (colours::text);
    drawSpacedText (g, instName, st.withTrimmedTop (st.getHeight() * 0.5f - 50.0f).withHeight (60.0f), displayFont (46.0f), 0.04f, juce::Justification::centred);
    g.setColour (colours::textDim);
    g.setFont (uiFont (15.0f));
    g.drawFittedText (instDetails, stageArea.withTrimmedTop (stageArea.getHeight() / 2 + 18).withHeight (60).reduced (30, 0), juce::Justification::centredTop, 3);
    const auto err = proc.getLoadError();
    if (err.isNotEmpty())
    {
        g.setColour (colours::danger);
        g.setFont (uiFont (14.0f));
        g.drawFittedText (err, stageArea.withTrimmedTop (stageArea.getHeight() - 70).reduced (30, 10), juce::Justification::centred, 2);
    }

    // Right panel.
    auto rp = rightArea.toFloat();
    g.setColour (colours::panel);
    g.fillRoundedRectangle (rp, 12.0f);
    g.setColour (colours::border.withAlpha (0.7f));
    g.drawRoundedRectangle (rp.reduced (0.5f), 12.0f, 1.0f);
    g.setColour (colours::champagne);
    drawSpacedText (g, "AMP ENVELOPE", rp.withHeight (46.0f).withTrimmedLeft (22.0f), uiFont (12.5f, true), 0.3f, juce::Justification::centredLeft);
    drawSpacedText (g, "PLAYING", { rp.getX() + 22.0f, (float) velocity.getY() - 44.0f, 200.0f, 30.0f }, uiFont (12.5f, true), 0.3f, juce::Justification::centredLeft);
    g.setColour (colours::border.withAlpha (0.6f));
    g.drawHorizontalLine (velocity.getY() - 52, rp.getX() + 18.0f, rp.getRight() - 18.0f);

    // Keyboard frame + wheels area.
    g.setColour (colours::panel);
    g.fillRoundedRectangle (keyboardArea.toFloat(), 10.0f);
    g.setColour (colours::border.withAlpha (0.7f));
    g.drawRoundedRectangle (keyboardArea.toFloat().reduced (0.5f), 10.0f, 1.0f);
    {
        // Pitch bend indicator (reflects the real incoming wheel) and sustain pedal state.
        auto w = keyboardArea.withWidth (60).reduced (14, 18).toFloat();
        g.setColour (colours::surface);
        g.fillRoundedRectangle (w, 6.0f);
        g.setColour (colours::border);
        g.drawRoundedRectangle (w, 6.0f, 1.0f);
        const float range = juce::jmax (1.0f, proc.apvts.getRawParameterValue (params::id::pitchBendRange)->load());
        const float pos = juce::jlimit (-1.0f, 1.0f, proc.getPitchBendSemis() / range);
        const float y = w.getCentreY() - pos * (w.getHeight() * 0.5f - 8.0f);
        g.setColour (colours::champagne);
        g.fillRoundedRectangle (w.reduced (5.0f, 0).withHeight (8.0f).withCentre ({ w.getCentreX(), y }), 3.0f);
        g.setColour (colours::textDim);
        drawSpacedText (g, "BEND", w.withY (w.getBottom() + 1.0f).withHeight (16.0f), uiFont (9.5f, true), 0.1f, juce::Justification::centred);
    }

    // Status bar: real measurements only.
    g.setColour (colours::textDim);
    g.setFont (uiFont (13.0f));
    g.drawText (statusText, statusArea, juce::Justification::centredLeft);
    const bool sus = proc.isSustainDown();
    g.setColour (sus ? colours::glow : colours::border);
    g.fillEllipse ((float) statusArea.getRight() - 96.0f, (float) statusArea.getCentreY() - 4.0f, 8.0f, 8.0f);
    g.setColour (sus ? colours::text : colours::textDim);
    g.drawText ("SUSTAIN", statusArea.withTrimmedLeft (statusArea.getWidth() - 82), juce::Justification::centredLeft);
}

void SwellKeysEditor::refreshInstrumentInfo()
{
    shownId = proc.getSelectedInstrumentId();
    auto m = proc.getLibrary().model();
    instName.clear(); instCategory.clear(); instDetails.clear();
    if (const auto* e = m->find (shownId))
    {
        instName = e->displayName;
        instCategory = e->categoryDisplay;
        juce::StringArray parts;
        parts.add (juce::String ((int) e->samples.size()) + " samples");
        if (e->lowestRoot <= e->highestRoot) parts.add ("sampled " + midiNoteName (e->lowestRoot) + " - " + midiNoteName (e->highestRoot));
        if (! e->samples.empty()) parts.add (juce::String (e->samples.front().info.sampleRate / 1000.0, 1) + " kHz / " + juce::String (e->samples.front().info.bitsPerSample) + "-bit");
        parts.add (juce::String (juce::jmax (1, e->velocityLayers.size())) + (e->velocityLayers.size() > 1 ? " velocity layers" : " velocity layer"));
        instDetails = parts.joinIntoString ("  -  ");
        if (e->description.isNotEmpty()) instDetails << "\n" << e->description;
    }
    else if (shownId.isNotEmpty())
    {
        instName = shownId.fromLastOccurrenceOf ("/", false, false);
        instDetails = proc.getLibrary().isScanning() ? "Scanning the library..." : "This instrument is not in the library at " + proc.getLibrary().root().getFullPathName();
    }
    else if (! proc.getLibrary().root().isDirectory())
        instDetails = "Library not found. Open the gear menu and choose Locate Library...";
    browser.setSelected (shownId);
}

void SwellKeysEditor::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    const float dt = lastTick == 0 ? 0.033f : (float) (now - lastTick) * 0.001f;
    lastTick = now;
    meter.push (proc.takePeak (0), proc.takePeak (1), dt);

    if (proc.getSelectedInstrumentId() != shownId) refreshInstrumentInfo();

    auto inst = proc.getLoadedInstrument();
    if (inst != nullptr && inst->id == proc.getSelectedInstrumentId())
        keyboard.setPlayableRange (juce::jmax (0, inst->lowestRoot - 24), juce::jmin (127, inst->highestRoot + 24));
    const bool expCurve = proc.apvts.getRawParameterValue (params::id::envCurve)->load() >= 0.5f;
    linButton.setToggleState (! expCurve, juce::dontSendNotification);
    expButton.setToggleState (expCurve, juce::dontSendNotification);

    const auto rate = proc.getCurrentSampleRate();
    juce::String s;
    s << "Voices " << proc.getActiveVoices();
    s << "     Instrument RAM " << (inst != nullptr ? juce::File::descriptionOfSizeInBytes ((juce::int64) inst->memoryBytes()) : juce::String ("-"));
    s << "     Cache " << juce::File::descriptionOfSizeInBytes ((juce::int64) proc.getLibrary().cachedBytes());
    if (rate > 0) s << "     " << juce::String (rate / 1000.0, 1) << " kHz / " << proc.getCurrentBlockSize() << " samples";
    if (inst != nullptr && inst->missingFiles.size() > 0) s << "     " << inst->missingFiles.size() << " missing files";
    if (s != statusText || proc.isLoading()) { statusText = s; content.repaint(); }
    else content.repaint (keyboardArea.withWidth (70));
    content.repaint (statusArea);
}

void SwellKeysEditor::showInstrumentMenu()
{
    auto m = proc.getLibrary().model();
    juce::PopupMenu menu;
    const auto sel = proc.getSelectedInstrumentId();
    int itemId = 1;
    std::vector<juce::String> ids;
    for (auto& c : m->categories)
    {
        juce::PopupMenu sub;
        bool containsSel = false;
        for (auto i : c.instruments)
        {
            const auto& inst = m->instruments[(size_t) i];
            sub.addItem (itemId++, inst.displayName, true, inst.id == sel);
            ids.push_back (inst.id);
            containsSel |= inst.id == sel;
        }
        menu.addSubMenu (c.display + "  (" + juce::String ((int) c.instruments.size()) + ")", sub, true, nullptr, containsSel);
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&content).withTargetScreenArea (content.localAreaToGlobal (presetArea)),
                        [this, ids] (int r) { if (r > 0 && r <= (int) ids.size()) proc.selectInstrument (ids[(size_t) r - 1]); });
}

void SwellKeysEditor::showGearMenu()
{
    auto& lib = proc.getLibrary();
    auto m = lib.model();
    juce::PopupMenu menu;
    menu.addSectionHeader ("Library: " + (lib.root() == juce::File() ? juce::String ("not set") : lib.root().getFullPathName()));
    menu.addItem (99, juce::String ((int) m->instruments.size()) + " instruments, " + juce::String (m->totalSamples) + " samples, "
                      + juce::File::descriptionOfSizeInBytes (m->totalBytes), false, false);
    menu.addSeparator();
    menu.addItem (1, "Locate Library...");
    menu.addItem (2, lib.isScanning() ? "Scanning..." : "Rescan Library", ! lib.isScanning());
    menu.addItem (3, "Show Library in Finder", lib.root().isDirectory());
    menu.addItem (4, "Write Mapping Report");
    menu.addSeparator();
    menu.addItem (98, "SWELL KEYS " SWELL_KEYS_VERSION " - swell-audio.fr", false, false);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&gearButton), [this] (int r)
    {
        auto& l = proc.getLibrary();
        if (r == 1) locateLibrary();
        else if (r == 2) l.rescan();
        else if (r == 3) l.root().revealToUser();
        else if (r == 4)
        {
            auto report = paths::supportFolder().getChildFile ("Mapping Report.md");
            report.replaceWithText (LibraryIndex::mappingReport (*l.model()));
            report.revealToUser();
        }
    });
}

void SwellKeysEditor::locateLibrary()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose the SWELL KEYS library folder", proc.getLibrary().root(), "", true);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc)
    {
        const auto dir = fc.getResult();
        if (dir.isDirectory()) proc.getLibrary().relocate (dir);
    });
}
