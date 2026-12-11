#include "PluginEditor.h"
#include "BinaryData.h"
#include "Utilities/AppPaths.h"
#include "Engine/SampleMapping/NoteNames.h"
#include "UI/Components/Dialogs.h"

using namespace swellkeys;
using namespace swellkeys::ui;

//==============================================================================
SwellKeysEditor::SwellKeysEditor (SwellKeysProcessor& p)
    : AudioProcessorEditor (&p), proc (p), presets (p.getPresets()),
      volume (p.apvts, params::id::masterVolume, "Volume"),
      attack (p.apvts, params::id::attack, "Attack"),
      decay (p.apvts, params::id::decay, "Decay"),
      sustain (p.apvts, params::id::sustain, "Sustain"),
      release (p.apvts, params::id::release, "Release"),
      velocity (p.apvts, params::id::velocitySens, "Velocity"),
      transpose (p.apvts, params::id::transpose, "Transp."),
      fine (p.apvts, params::id::fineTune, "Fine"),
      bend (p.apvts, params::id::pitchBendRange, "Bend"),
      fxRack (p),
      browser (presets),
      libraryPage (p.getLibrary(), presets),
      reversePage (p),
      moduleEditor (p),
      playbackMode (*p.apvts.getParameter (params::id::rvsMode), { "Forward", "Reverse", "Ping-Pong" }),
      keyboard (p.keyboardState)
{
    setLookAndFeel (&look);
    logo = juce::ImageCache::getFromMemory (BinaryData::swell_logo_png, BinaryData::swell_logo_pngSize);

    addAndMakeVisible (content);
    for (auto* c : std::initializer_list<juce::Component*> { &prevButton, &nextButton, &randomButton, &favouriteButton, &saveButton, &gearButton,
                                                              &volume, &attack, &decay, &sustain, &release, &velocity, &transpose, &fine, &bend,
                                                              &linButton, &expButton, &polyphonyBox, &fxRack, &browser, &keyboard, &meter,
                                                              &pageTabs, &playbackMode, &openReverseButton })
        content.addAndMakeVisible (c);
    content.addChildComponent (reversePage);
    content.addChildComponent (moduleEditor);
    content.addChildComponent (libraryPage);

    // Pages and the FX rack (Documentation/PHASE5_DESIGN.md §6).
    pageTabs.onTabClicked = [this] (int t) { showPage (t == 1 ? Page::reverse : Page::instrument); };
    fxRack.onExpand = [this] (const juce::String& id) { openModuleEditor (id); };
    moduleEditor.onClose = [this] { content.repaint (stageArea.getUnion (fxArea)); };
    playbackMode.setTooltip ("Sample playback: Forward (as recorded), Reverse (each note swells backwards into its attack) or Ping-Pong "
                             "(backwards into the attack, then forwards). More on the Reverse page.");
    openReverseButton.setClickingTogglesState (false);
    openReverseButton.onClick = [this] { showPage (Page::reverse); reversePage.highlight (ReversePage::Section::sample); };

    prevButton.onClick = [this] { stepPreset (-1); };
    nextButton.onClick = [this] { stepPreset (+1); };
    randomButton.onClick = [this]
    {
        const auto key = presets.random (proc.getCurrentPresetKey(), browser.getFilter(), random);
        if (key.isNotEmpty()) loadPreset (key, browser.getView() != PresetManager::View::recent);
    };
    favouriteButton.onClick = [this]
    {
        const auto key = proc.getCurrentPresetKey();
        if (presets.find (key) != nullptr) presets.setFavourite (key, ! presets.isFavourite (key));
        refreshPresetInfo();
    };
    saveButton.setTooltip ("Save, Save As, Reset, tags and preset files");
    saveButton.onClick = [this] { showSaveMenu(); };
    gearButton.setClickingTogglesState (false);
    gearButton.onClick = [this] { showLibraryPage (! libraryPage.isVisible()); };
    browser.onLoad = [this] (const juce::String& key) { loadPreset (key); };
    browser.isLibraryScanning = [this] { return ! proc.getLibrary().hasScanned() || proc.getLibrary().isScanning(); };
    browser.onRenamed = [this] (const juce::String& oldKey, const juce::String& newKey, const juce::String& name)
    {
        proc.presetRenamed (oldKey, newKey, name);
        refreshPresetInfo();
    };
    libraryPage.onClose = [this] { showLibraryPage (false); };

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
    presets.addChangeListener (this);

    constrainer.setFixedAspectRatio ((double) designWidth / designHeight);
    constrainer.setSizeLimits (designWidth * 3 / 5, designHeight * 3 / 5, designWidth * 3 / 2, designHeight * 3 / 2);
    setConstrainer (&constrainer);
    setResizable (true, true);
    const auto scale = (double) paths::loadSettings().getProperty ("uiScale", 0.85);
    setSize (juce::roundToInt (designWidth * juce::jlimit (0.6, 1.5, scale)), juce::roundToInt (designHeight * juce::jlimit (0.6, 1.5, scale)));
    art->rescanIfChanged();   // images added to the user folder while no window was open
    artGeneration = art->generation();
    refreshNow();
    startTimerHz (30);
}

SwellKeysEditor::~SwellKeysEditor()
{
    stopTimer();
    dialogs::closeAll (*this);
    presets.removeChangeListener (this);
    proc.getLibrary().removeChangeListener (this);
    setLookAndFeel (nullptr);
}

void SwellKeysEditor::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (source == &proc.getLibrary())
    {
        proc.getPresets();   // hands the new library model to the presets (their own change message follows)
        refreshInstrumentInfo();
    }
    proc.refreshCurrentPreset();   // before reading it: user preset keys may have moved, names changed
    browser.refresh();
    if (libraryPage.isVisible()) libraryPage.refresh();
    refreshPresetInfo();
    content.repaint();
}

void SwellKeysEditor::refreshNow()
{
    browser.refresh();
    libraryPage.refresh();
    fxRack.refresh();
    refreshInstrumentInfo();
    refreshPresetInfo();
    content.repaint();
}

void SwellKeysEditor::showLibraryPage (bool shouldShow)
{
    if (shouldShow) libraryPage.refresh();
    libraryPage.setVisible (shouldShow);
    if (shouldShow) libraryPage.toFront (false);
    gearButton.setToggleState (shouldShow, juce::dontSendNotification);
    content.repaint();
}

void SwellKeysEditor::showPage (Page p)
{
    page = p;
    const bool inst = p == Page::instrument;
    if (! inst) moduleEditor.close();
    for (auto* c : std::initializer_list<juce::Component*> { &fxRack, &playbackMode, &openReverseButton, &attack, &decay, &sustain, &release, &velocity,
                                                              &transpose, &fine, &bend, &linButton, &expButton, &polyphonyBox })
        c->setVisible (inst);
    reversePage.setVisible (! inst);
    pageTabs.setCurrentTab (inst ? 0 : 1);
    if (inst) fxRack.refresh();
    else reversePage.refresh();
    if (libraryPage.isVisible()) libraryPage.toFront (false);
    content.repaint();
}

void SwellKeysEditor::openModuleEditor (const juce::String& moduleId)
{
    if (moduleId == "tempoReverse" || moduleId == "reverseReverb")
    {
        showPage (Page::reverse);
        reversePage.highlight (moduleId == "tempoReverse" ? ReversePage::Section::tempo : ReversePage::Section::reverb);
        return;
    }
    if (moduleEditor.isOpen() && moduleEditor.getModuleId() == moduleId)   // a second click closes it
    {
        moduleEditor.close();
        return;
    }
    if (page != Page::instrument) showPage (Page::instrument);
    if (moduleEditor.open (moduleId) && libraryPage.isVisible()) libraryPage.toFront (false);
}

void SwellKeysEditor::paint (juce::Graphics& g) { g.fillAll (colours::background); }

void SwellKeysEditor::resized()
{
    const float scale = (float) getWidth() / (float) designWidth;
    content.setBounds (0, 0, designWidth, designHeight);
    content.setTransform (juce::AffineTransform::scale (scale));
    prepareArt();   // the content keeps its design size (its own resized() does not run): the new pixel size is made here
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
    // Content region (x 336-1420): page tabs, then the page body (y 126-580).
    contentArea = r;
    tabsArea = r.removeFromTop (32);
    r.removeFromTop (8);
    pageTabs.setBounds (tabsArea);
    reversePage.setBounds (r);
    rightArea = r.removeFromRight (330);
    r.removeFromRight (16);
    // Instrument page, centre column: the instrument's banner, the FX rack under it.
    moduleEditor.setBounds (r);
    stageArea = r.removeFromTop (200);
    r.removeFromTop (10);
    fxArea = r;
    fxRack.setBounds (fxArea);

    // Quick Reverse access: a glass pill at the top right of the banner (PLAYBACK  Forward | Reverse | Ping-Pong  [open]).
    {
        const int labelW = (int) std::ceil (spacedTextWidth ("PLAYBACK", uiFont (12.0f, true), 0.2f));
        const int w = 12 + labelW + 10 + 3 * 76 + 8 + 24 + 8;
        playbackPill = { stageArea.getRight() - 14 - w, stageArea.getY() + 14, w, 40 };
        playbackMode.setBounds (playbackPill.getX() + 12 + labelW + 10, playbackPill.getY() + 6, 3 * 76, 28);
        openReverseButton.setBounds (playbackMode.getRight() + 8, playbackPill.getCentreY() - 12, 24, 24);
    }
    pageArea = juce::Rectangle<int> (20, headerArea.getBottom() + 10, designWidth - 40, statusArea.getY() - headerArea.getBottom() - 14);

    browser.setBounds (left);
    libraryPage.setBounds (pageArea);
    keyboard.setBounds (keyboardArea.withTrimmedTop (6).withTrimmedLeft (70));

    // Header: [prev] [preset strip] [next] [random] [favourite] [save]   [gear] [volume] [meter]
    presetArea = juce::Rectangle<int> (476, 13, 440, 50);
    const int y = presetArea.getY() + 3;
    prevButton.setBounds (presetArea.getX() - 54, y, 44, 44);
    nextButton.setBounds (presetArea.getRight() + 10, y, 44, 44);
    randomButton.setBounds (nextButton.getRight() + 10, y, 44, 44);
    favouriteButton.setBounds (randomButton.getRight() + 10, y, 44, 44);
    saveButton.setBounds (favouriteButton.getRight() + 10, y, 92, 44);
    gearButton.setBounds (headerArea.getRight() - 236, y, 44, 44);
    volume.setBounds (headerArea.getRight() - 150, 4, 70, 70);
    volume.slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    meter.setBounds (headerArea.getRight() - 42, 14, 14, 48);

    // Right panel: envelope + performance controls.
    auto rp = rightArea.reduced (18, 34);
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
    prepareArt();
}

namespace
{
// One line of text drawn on a baseline; returns its advance width.
float drawOnBaseline (juce::Graphics& g, const juce::String& t, juce::Font f, float x, float baseline)
{
    juce::GlyphArrangement ga;
    ga.addLineOfText (f, t, x, baseline);
    ga.draw (g);
    return juce::GlyphArrangement::getStringWidth (f, t);
}
}

void SwellKeysEditor::paintWordmark (juce::Graphics& g, float x)
{
    // Product lock-up: "Swell" Regular + "Keys" SemiBold (the logo already says swell, the product name leads), near-zero
    // tracking; tagline in small SemiBold caps, champagne, moderate tracking. Baselines sit on the logo's own lines:
    // the name on "swell" (its l's reach the logo's ascenders), the tagline on "AUDIO" with the same cap height.
    constexpr float nameSize = 27.0f, nameTracking = 0.005f, nameBaseline = 36.5f, taglineBaseline = 53.5f;
    g.setColour (colours::text);
    const float advance = drawOnBaseline (g, "Swell ", displayFont (nameSize).withExtraKerningFactor (nameTracking), x - 1.0f, nameBaseline);
    drawOnBaseline (g, "Keys", displayFont (nameSize, true).withExtraKerningFactor (nameTracking), x - 1.0f + advance, nameBaseline);
    g.setColour (colours::champagne);
    drawOnBaseline (g, "PREMIUM KEYBOARD COLLECTION", uiFont (10.5f, true).withExtraKerningFactor (0.12f), x, taglineBaseline);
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
        g.drawImage (logo, { 24.0f, ((float) headerArea.getHeight() - h) * 0.5f, w, h }, juce::RectanglePlacement::centred);
        g.setOpacity (1.0f);
        g.setColour (colours::border);
        g.drawVerticalLine (juce::roundToInt (24.0f + w + 18.0f), 20.0f, 56.0f);
        paintWordmark (g, 24.0f + w + 36.0f);
    }

    // Preset strip: the active preset, its category, a dot when its settings were changed.
    g.setColour (colours::surface);
    g.fillRoundedRectangle (presetArea.toFloat(), 9.0f);
    g.setColour (colours::border);
    g.drawRoundedRectangle (presetArea.toFloat().reduced (0.5f), 9.0f, 1.0f);
    auto pa = presetArea.reduced (18, 0);
    const auto nameFont = uiFont (19.0f, true);
    const auto shownName = presetName.isNotEmpty() ? presetName : juce::String ("No preset");
    const float nameW = juce::jmin ((float) pa.getWidth() - 30.0f, juce::GlyphArrangement::getStringWidth (nameFont, shownName));
    const auto nameBox = juce::Rectangle<float> (nameW, 26.0f).withCentre ({ (float) pa.getCentreX(), (float) presetArea.getY() + 19.0f });
    g.setColour (colours::text);
    g.setFont (nameFont);
    g.drawText (shownName, nameBox, juce::Justification::centred, true);
    if (presetModified)
    {
        g.setColour (colours::glow);
        g.fillEllipse (nameBox.getRight() + 7.0f, nameBox.getCentreY() - 3.0f, 6.0f, 6.0f);
    }
    g.setColour (colours::champagne);
    auto category = presetCategory.toUpperCase();
    if (presetModified) category << "   " << juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) << "   EDITED";
    drawSpacedText (g, category, pa.withTrimmedTop (32).withTrimmedBottom (4).toFloat(), uiFont (10.5f, true), 0.18f, juce::Justification::centred);
    if (proc.isLoading())
    {
        const auto bar = presetArea.toFloat().reduced (12.0f, 0).withTop ((float) presetArea.getBottom() - 4.0f).withHeight (2.0f);
        g.setColour (colours::border);
        g.fillRect (bar);
        g.setColour (colours::glow);
        g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, proc.getLoadProgress())));
    }

    if (page == Page::instrument)
    {
        paintStage (g);
        paintPlaybackPill (g);
    }

    // Right panel (Instrument page; the Reverse page covers it).
    if (page == Page::instrument)
    {
    auto rp = rightArea.toFloat();
    g.setColour (colours::panel);
    g.fillRoundedRectangle (rp, 12.0f);
    g.setColour (colours::border.withAlpha (0.7f));
    g.drawRoundedRectangle (rp.reduced (0.5f), 12.0f, 1.0f);
    g.setColour (colours::champagne);
    drawSpacedText (g, "AMP ENVELOPE", rp.withHeight (46.0f).withTrimmedLeft (22.0f), uiFont (12.5f, true), 0.2f, juce::Justification::centredLeft);
    drawSpacedText (g, "PLAYING", { rp.getX() + 22.0f, (float) velocity.getY() - 44.0f, 200.0f, 30.0f }, uiFont (12.5f, true), 0.2f, juce::Justification::centredLeft);
    g.setColour (colours::border.withAlpha (0.6f));
    g.drawHorizontalLine (velocity.getY() - 52, rp.getX() + 18.0f, rp.getRight() - 18.0f);
    }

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

namespace
{
constexpr float kArtFocusX = 0.5f, kArtFocusY = 0.42f;   // the instrument sits in the middle of every illustration (keep its top)
constexpr juce::uint32 kArtFadeMs = 220;
}

juce::Rectangle<float> SwellKeysEditor::artArea() const
{
    // The right part of the banner (wide enough to show most of the instrument, about 2.25:1), its left edge melting
    // into the dark background behind the text.
    const auto st = stageArea.toFloat();
    return st.withTrimmedLeft (st.getWidth() - juce::jmin (st.getWidth() * 0.70f, st.getHeight() * 2.25f));
}

float SwellKeysEditor::pixelScale() const
{
    float s = (float) getWidth() / (float) designWidth;
    if (isShowing())
        if (auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (getScreenBounds()))
            s *= (float) d->scale;
    return s;
}

bool SwellKeysEditor::isBannerFading() const noexcept
{
    return fadeStart != 0 && juce::Time::getMillisecondCounter() - fadeStart < kArtFadeMs;
}

void SwellKeysEditor::refreshArt()
{
    ui::Illustrations::Subject subject;
    const auto model = proc.getLibrary().model();
    const auto* inst = model->find (proc.getSelectedInstrumentId());
    if (inst != nullptr)
    {
        subject.categoryFolder = inst->categoryFolder;
        subject.categoryDisplay = inst->categoryDisplay;
        subject.instrumentName = inst->displayName;
        subject.instrumentFolder = inst->folderName;
    }
    if (const auto* info = presets.find (proc.getCurrentPresetKey()))
    {
        subject.presetIllustration = info->illustration;
        if (subject.categoryFolder.isEmpty()) { subject.categoryFolder = info->categoryFolder; subject.categoryDisplay = info->categoryDisplay; }
    }
    const auto key = art->resolve (subject);   // a candidate that cannot be decoded is skipped (category image, else none)
    if (key == artKey) return;

    // Crossfade from the image shown until now (already scaled: taken from the cache, nothing decoded here).
    fadeFrom = {};
    if (artKey.isNotEmpty() && key.isNotEmpty())
    {
        const auto a = artArea();
        const float sc = pixelScale();
        const int w = juce::roundToInt (a.getWidth() * sc), h = juce::roundToInt (a.getHeight() * sc);
        if (art->hasCover (artKey, w, h, kArtFocusX, kArtFocusY)) fadeFrom = art->getCover (artKey, w, h, kArtFocusX, kArtFocusY);
    }
    artKey = key;
    fadeStart = key.isNotEmpty() && isShowing() ? juce::jmax ((juce::uint32) 1, juce::Time::getMillisecondCounter()) : 0;
    prepareArt();
    content.repaint (stageArea);
}

void SwellKeysEditor::prepareArt()
{
    const float sc = pixelScale();
    preparedScale = sc;
    browser.prepareThumbnails();
    if (artKey.isEmpty() || stageArea.isEmpty()) return;
    const auto a = artArea();
    art->getCover (artKey, juce::roundToInt (a.getWidth() * sc), juce::roundToInt (a.getHeight() * sc), kArtFocusX, kArtFocusY);
}

void SwellKeysEditor::prepareArtIfScaleChanged()
{
    if (std::abs (pixelScale() - preparedScale) > 1.0e-4f) prepareArt();
}

void SwellKeysEditor::parentHierarchyChanged()
{
    // Added to the host's window: the display scale is only known once it is on screen.
    juce::Component::SafePointer<SwellKeysEditor> safe (this);
    juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->prepareArtIfScaleChanged(); });
}

void SwellKeysEditor::visibilityChanged() { prepareArtIfScaleChanged(); }

void SwellKeysEditor::paintStage (juce::Graphics& g)
{
    if (! g.clipRegionIntersects (stageArea)) return;   // a repaint of another area (the status bar, 30 times a second)
    const auto st = stageArea.toFloat();
    const auto err = proc.getLoadError();
    const float physical = g.getInternalContext().getPhysicalPixelScaleFactor();
    const auto aa = artArea();
    juce::Image image;
    if (artKey.isNotEmpty())   // a cache hit (prepareArt at every size / display scale change): only drawn here
        image = art->getCover (artKey, juce::roundToInt (aa.getWidth() * physical), juce::roundToInt (aa.getHeight() * physical), kArtFocusX, kArtFocusY);

    if (! image.isValid())
    {
        // No illustration for this instrument or category: the vector composition in the brand colours.
        juce::ColourGradient stageFill (colours::surface, st.getX(), st.getY(), colours::panel, st.getX(), st.getBottom(), false);
        g.setGradientFill (stageFill);
        g.fillRoundedRectangle (st, 12.0f);
        g.setColour (colours::border.withAlpha (0.7f));
        g.drawRoundedRectangle (st.reduced (0.5f), 12.0f, 1.0f);
        const float top = st.getY() + juce::jmax (0.0f, (st.getHeight() - 118.0f) * 0.5f);
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (stageArea.reduced (1));
            const auto c = juce::Point<float> (st.getCentreX(), top + 89.0f);
            for (int i = 0; i < 7; ++i)
            {
                const float rad = 50.0f + (float) i * 30.0f;
                g.setColour (colours::champagne.withAlpha (0.04f + 0.01f * (float) (6 - i)));
                g.drawEllipse (juce::Rectangle<float> (rad * 2.6f, rad * 2.0f).withCentre (c), 1.0f);
            }
            juce::ColourGradient halo (colours::champagne.withAlpha (0.10f), c.x, c.y, juce::Colours::transparentBlack, c.x, c.y + 150.0f, true);
            g.setGradientFill (halo);
            g.fillEllipse (juce::Rectangle<float> (560.0f, 300.0f).withCentre (c));
        }
        g.setColour (colours::champagne);
        drawSpacedText (g, instCategory.toUpperCase(), { st.getX(), top + 12.0f, st.getWidth(), 18.0f }, uiFont (12.5f, true), 0.25f, juce::Justification::centred);
        paintModeBadge (g, st.getCentreX() + spacedTextWidth (instCategory.toUpperCase(), uiFont (12.5f, true), 0.25f) * 0.5f + 12.0f, top + 21.0f);
        g.setColour (colours::text);
        drawSpacedText (g, instName, { st.getX() + 20.0f, top + 28.0f, st.getWidth() - 40.0f, 44.0f }, displayFont (34.0f), 0.01f, juce::Justification::centred);
        const auto details = juce::Rectangle<float> (st.getX() + 24.0f, top + 74.0f, st.getWidth() - 48.0f, st.getBottom() - top - 78.0f).toNearestInt();
        g.setFont (uiFont (13.5f));
        g.setColour (err.isNotEmpty() ? colours::danger : colours::textDim);
        g.drawFittedText (err.isNotEmpty() ? err : instDetails, details, err.isNotEmpty() ? juce::Justification::centred : juce::Justification::centredTop, 2);
        return;
    }

    // Cinematic banner: the illustration on the right, melting into the dark on the left where the text sits.
    juce::Path frame;
    frame.addRoundedRectangle (st, 12.0f);
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (frame);
        g.setColour (juce::Colour (0xff09090a));   // the illustrations' own black (warm, not the blue-grey panels)
        g.fillRect (st);

        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        const float t = fadeFrom.isValid() && isBannerFading()
                          ? juce::jlimit (0.0f, 1.0f, (float) (juce::Time::getMillisecondCounter() - fadeStart) / (float) kArtFadeMs) : 1.0f;
        if (t < 1.0f)
        {
            g.setOpacity (1.0f);
            g.drawImage (fadeFrom, aa, juce::RectanglePlacement::stretchToFit);
        }
        g.setOpacity (t);
        g.drawImage (image, aa, juce::RectanglePlacement::stretchToFit);
        g.setOpacity (1.0f);

        // Left: opaque under the text, then fading out over the first part of the picture.
        const juce::Colour ink (0xff09090a);
        const float fadeW = aa.getWidth() * 0.5f;
        juce::ColourGradient left (ink, aa.getX(), 0.0f, ink.withAlpha (0.0f), aa.getX() + fadeW, 0.0f, false);
        left.addColour (0.25, ink.withAlpha (0.86f));
        left.addColour (0.50, ink.withAlpha (0.52f));
        left.addColour (0.75, ink.withAlpha (0.18f));
        g.setGradientFill (left);
        g.fillRect (aa.withWidth (fadeW + 1.0f));
        // The illustrations light their top-left corner: dimmed, so the picture has no visible left edge.
        juce::ColourGradient corner (ink.withAlpha (0.75f), aa.getX(), aa.getY(), ink.withAlpha (0.0f), aa.getX() + aa.getWidth() * 0.45f, aa.getY(), true);
        g.setGradientFill (corner);
        g.fillRect (aa);
        // Top and bottom: a soft fade so the picture sits inside the frame.
        juce::ColourGradient bottom (ink.withAlpha (0.0f), 0.0f, st.getBottom() - st.getHeight() * 0.35f, ink.withAlpha (0.65f), 0.0f, st.getBottom(), false);
        g.setGradientFill (bottom);
        g.fillRect (st.withTop (st.getBottom() - st.getHeight() * 0.35f));
        juce::ColourGradient topFade (ink.withAlpha (0.45f), 0.0f, st.getY(), ink.withAlpha (0.0f), 0.0f, st.getY() + st.getHeight() * 0.22f, false);
        g.setGradientFill (topFade);
        g.fillRect (st.withHeight (st.getHeight() * 0.22f));
        // Vignette.
        const auto c = aa.getCentre();
        juce::ColourGradient vignette (ink.withAlpha (0.0f), c.x, c.y, ink.withAlpha (0.55f), aa.getRight() + 40.0f, st.getY() - 10.0f, true);
        vignette.addColour (0.55, ink.withAlpha (0.0f));
        g.setGradientFill (vignette);
        g.fillRect (aa);
        // A faint warm light behind the title.
        juce::ColourGradient warm (colours::champagne.withAlpha (0.07f), st.getX() + 40.0f, st.getY() + 20.0f,
                                   colours::champagne.withAlpha (0.0f), st.getX() + 360.0f, st.getY() + 20.0f, true);
        g.setGradientFill (warm);
        g.fillRect (st);
    }
    g.setColour (colours::border.withAlpha (0.8f));
    g.drawRoundedRectangle (st.reduced (0.5f), 12.0f, 1.0f);
    // A lit top edge fading out at both ends.
    juce::ColourGradient edge (colours::champagne.withAlpha (0.0f), st.getX() + 12.0f, 0.0f, colours::champagne.withAlpha (0.0f), st.getRight() - 12.0f, 0.0f, false);
    edge.addColour (0.3, colours::champagne.withAlpha (0.55f));
    g.setGradientFill (edge);
    g.fillRect (st.getX() + 12.0f, st.getY() + 0.5f, st.getWidth() - 24.0f, 1.2f);

    // Text block, vertically centred on the left.
    const float tx = st.getX() + 28.0f, tw = st.getWidth() * 0.50f;
    const float blockH = 18.0f + 6.0f + 46.0f + 14.0f + 40.0f;
    float y = st.getY() + juce::jmax (14.0f, (st.getHeight() - blockH) * 0.5f);
    g.setColour (colours::champagne);
    drawSpacedText (g, instCategory.toUpperCase(), { tx, y, tw, 18.0f }, uiFont (12.5f, true), 0.25f, juce::Justification::centredLeft);
    paintModeBadge (g, tx + spacedTextWidth (instCategory.toUpperCase(), uiFont (12.5f, true), 0.25f) + (instCategory.isEmpty() ? 0.0f : 12.0f), y + 9.0f);
    y += 24.0f;
    g.setColour (colours::text);
    const auto titleFont = displayFont (instName.length() > 18 ? 32.0f : 38.0f);
    drawSpacedText (g, instName, { tx - 1.0f, y, st.getWidth() * 0.62f, 46.0f }, titleFont, 0.01f, juce::Justification::centredLeft);
    y += 52.0f;
    g.setColour (colours::champagne.withAlpha (0.7f));
    g.fillRect (tx, y, 34.0f, 1.5f);
    y += 12.0f;
    g.setFont (uiFont (13.0f));
    g.setColour (err.isNotEmpty() ? colours::danger : colours::text.withAlpha (0.62f));
    g.drawFittedText (err.isNotEmpty() ? err : instDetails, juce::Rectangle<float> (tx, y, tw, st.getBottom() - y - 10.0f).toNearestInt(),
                      juce::Justification::topLeft, 3, 1.0f);
}

void SwellKeysEditor::paintModeBadge (juce::Graphics& g, float x, float centreY)
{
    // Sample Reverse is on: REVERSE / PING-PONG next to the instrument's category.
    const auto mode = reverse::modeFromIndex ((int) std::lround (proc.apvts.getRawParameterValue (params::id::rvsMode)->load()));
    if (mode == reverse::Mode::forward) return;
    const juce::String text = juce::String (reverse::modeName (mode)).toUpperCase();
    const auto f = uiFont (11.0f, true);
    const float w = spacedTextWidth (text, f, 0.2f) + 30.0f;
    const auto b = juce::Rectangle<float> (w, 20.0f).withPosition (x, centreY - 10.0f);
    g.setColour (colours::champagne.withAlpha (0.18f));
    g.fillRoundedRectangle (b, 10.0f);
    g.setColour (colours::champagne.withAlpha (0.85f));
    g.drawRoundedRectangle (b.reduced (0.5f), 10.0f, 1.0f);
    juce::Path arrow;   // a small "backwards" arrow
    arrow.addArrow ({ b.getX() + 13.0f, b.getCentreY(), b.getX() + 6.0f, b.getCentreY() }, 1.2f, 5.0f, 4.0f);
    g.setColour (colours::glow);
    g.fillPath (arrow);
    drawSpacedText (g, text, b.withTrimmedLeft (14.0f), f, 0.2f, juce::Justification::centred);
}

void SwellKeysEditor::paintPlaybackPill (juce::Graphics& g)
{
    // Dark glass pill over the banner's picture: PLAYBACK  [Forward | Reverse | Ping-Pong]  [open the Reverse page].
    const auto b = playbackPill.toFloat();
    g.setColour (juce::Colour (0xff09090a).withAlpha (0.55f));
    g.fillRoundedRectangle (b, b.getHeight() * 0.5f);
    g.setColour (colours::champagne.withAlpha (0.28f));
    g.drawRoundedRectangle (b.reduced (0.5f), b.getHeight() * 0.5f, 1.0f);
    g.setColour (colours::champagne);
    drawSpacedText (g, "PLAYBACK", { b.getX() + 12.0f, b.getY(), (float) playbackMode.getX() - b.getX() - 12.0f, b.getHeight() }, uiFont (12.0f, true), 0.2f,
                    juce::Justification::centredLeft);
    if (proc.isReverseResidencyPending())
    {
        g.setColour (colours::glow);
        g.setFont (uiFont (12.0f, true));
        g.drawText (juce::String ("Preparing reverse") + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\xa6")),
                    juce::Rectangle<float> (b.getX(), b.getBottom() + 4.0f, b.getWidth() - 10.0f, 16.0f), juce::Justification::centredRight, false);
    }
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
        instDetails = proc.getLibrary().isScanning() ? "Scanning the library..." : "This instrument is not in the scanned libraries.";
    }
    else if (! proc.getLibrary().root().isDirectory())
        instDetails = "Library not found. Open Library & Settings (gear button) and choose Relocate... or Import Library...";
    refreshArt();
}

void SwellKeysEditor::refreshPresetInfo()
{
    shownPresetKey = proc.getCurrentPresetKey();
    presetName = proc.getCurrentPresetName();
    presetModified = proc.isPresetModified();
    const auto* info = presets.find (shownPresetKey);
    presetCategory.clear();
    if (info != nullptr) presetCategory = info->categoryDisplay;
    else if (const auto* e = proc.getLibrary().model()->find (proc.getSelectedInstrumentId())) presetCategory = e->categoryDisplay;
    const bool fav = info != nullptr && presets.isFavourite (shownPresetKey);
    favouriteButton.setEnabled (info != nullptr);
    favouriteButton.setToggleState (fav, juce::dontSendNotification);
    favouriteButton.setTooltip (fav ? "Remove the preset from the favourites" : "Add the preset to the favourites");
    browser.setCurrentKey (shownPresetKey);
    refreshArt();   // a preset may name its own illustration
    content.repaint (headerArea);
}

void SwellKeysEditor::loadPreset (const juce::String& key, bool addToRecents)
{
    if (! proc.loadPreset (key, addToRecents))
        showError ("Load Preset", proc.getPresetError());
    refreshPresetInfo();
    refreshInstrumentInfo();
    content.repaint();
}

void SwellKeysEditor::stepPreset (int delta)
{
    const auto key = browser.relativeKey (proc.getCurrentPresetKey(), delta);
    // Stepping through the Recent view must not reorder it (it would only ever alternate between two presets).
    if (key.isNotEmpty()) loadPreset (key, browser.getView() != PresetManager::View::recent);
}

void SwellKeysEditor::showError (const juce::String& title, const juce::String& message)
{
    dialogs::inform (*this, title, message.isNotEmpty() ? message : juce::String ("Something went wrong."));
}

void SwellKeysEditor::showSaveMenu()
{
    const auto key = proc.getCurrentPresetKey();
    const auto* info = presets.find (key);
    const bool isUser = info != nullptr && info->source == PresetSource::user;
    juce::PopupMenu menu;
    menu.addItem (1, "Save", isUser);
    menu.addItem (2, "Save As...", proc.getSelectedInstrumentId().isNotEmpty());
    menu.addSeparator();
    menu.addItem (3, "Reset Preset", proc.isPresetModified());
    menu.addItem (4, "Edit Tags...", info != nullptr);
    menu.addSeparator();
    menu.addItem (5, "Import Preset File...");
    menu.addItem (6, "Show User Presets Folder");
    juce::Component::SafePointer<SwellKeysEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&saveButton), [safe] (int r)
    {
        auto* ed = safe.getComponent();
        if (ed == nullptr || r == 0) return;
        if (r == 1)
        {
            // Save keeps the preset's own tags (the user's tags live in UserData) and its current name (it may have
            // been renamed in another instance or host since this one loaded it).
            ed->proc.refreshCurrentPreset();
            PresetData d;
            juce::String err;
            const auto current = ed->proc.getCurrentPresetKey();
            ed->presets.load (current, d, err);
            const auto* currentInfo = ed->presets.find (current);
            const auto name = currentInfo != nullptr ? currentInfo->name : ed->proc.getCurrentPresetName();
            if (ed->proc.saveUserPreset (name, d.tags, false).isEmpty())
                ed->showError ("Save Preset", ed->proc.getPresetError());
            ed->refreshPresetInfo();
        }
        else if (r == 2) ed->saveAs();
        else if (r == 3) { ed->proc.resetPreset(); ed->refreshPresetInfo(); }
        else if (r == 4) ed->editTags();
        else if (r == 5) ed->importPresetFile();
        else if (r == 6)
        {
            const auto folder = ed->presets.userPresetFolder();
            folder.createDirectory();
            folder.startAsProcess();
        }
    });
}

void SwellKeysEditor::saveAs()
{
    PresetData d;
    juce::String err;
    presets.load (proc.getCurrentPresetKey(), d, err);
    juce::Component::SafePointer<SwellKeysEditor> safe (this);
    dialogs::askForText (*this, "Save Preset As", "A new user preset with the instrument and every setting.",
                         { { "Name", proc.getCurrentPresetName() }, { "Tags (separated by commas)", d.tags.joinIntoString (", ") } }, "Save",
                         [safe] (const juce::StringArray& v)
                         {
                             auto* ed = safe.getComponent();
                             if (ed == nullptr) return;
                             if (ed->proc.saveUserPreset (v[0], dialogs::splitTags (v[1]), true).isEmpty())
                                 ed->showError ("Save Preset As", ed->proc.getPresetError());
                             ed->refreshPresetInfo();
                         });
}

void SwellKeysEditor::editTags()
{
    const auto key = proc.getCurrentPresetKey();
    if (presets.find (key) == nullptr) return;
    juce::Component::SafePointer<SwellKeysEditor> safe (this);
    dialogs::askForText (*this, "Edit Tags", "Your tags for \"" + proc.getCurrentPresetName() + "\", separated by commas.",
                         { { "Tags", presets.userTags (key).joinIntoString (", ") } }, "Save Tags",
                         [safe, key] (const juce::StringArray& v)
                         {
                             if (auto* ed = safe.getComponent()) ed->presets.setUserTags (key, dialogs::splitTags (v[0]));
                         });
}

void SwellKeysEditor::importPresetFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Import a Swell Keys preset", juce::File::getSpecialLocation (juce::File::userHomeDirectory),
                                                   juce::String ("*") + presetio::kExtension, true);
    juce::Component::SafePointer<SwellKeysEditor> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
    {
        auto* ed = safe.getComponent();
        const auto file = fc.getResult();
        if (ed == nullptr || ! file.existsAsFile()) return;
        const auto key = ed->presets.importFile (file);
        if (key.isEmpty()) ed->showError ("Import Preset File", ed->presets.lastError());
        else ed->loadPreset (key);
    });
}

void SwellKeysEditor::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    const float dt = lastTick == 0 ? 0.033f : (float) (now - lastTick) * 0.001f;
    lastTick = now;
    meter.push (proc.takePeak (0), proc.takePeak (1), dt);
    prepareArtIfScaleChanged();   // moved to a display with another scale: scaled versions made here, not in paint

    if (proc.getSelectedInstrumentId() != shownId) refreshInstrumentInfo();
    if (proc.getCurrentPresetKey() != shownPresetKey || proc.getCurrentPresetName() != presetName || proc.isPresetModified() != presetModified)
        refreshPresetInfo();

    auto inst = proc.getLoadedInstrument();
    if (inst != nullptr && inst->id == proc.getSelectedInstrumentId())
        keyboard.setPlayableRange (juce::jmax (0, inst->lowestRoot - 24), juce::jmin (127, inst->highestRoot + 24));
    // Banner: REVERSE badge and "Preparing reverse..." follow the parameter and the processor.
    const int modeNow = (int) std::lround (proc.apvts.getRawParameterValue (params::id::rvsMode)->load());
    const bool preparing = proc.isReverseResidencyPending();
    if (modeNow != shownMode || preparing != shownPreparing)
    {
        shownMode = modeNow;
        shownPreparing = preparing;
        content.repaint (stageArea);
    }
    const bool expCurve = proc.apvts.getRawParameterValue (params::id::envCurve)->load() >= 0.5f;
    linButton.setToggleState (! expCurve, juce::dontSendNotification);
    expButton.setToggleState (expCurve, juce::dontSendNotification);

    // The user's illustration folder: new or replaced images show up without reopening the window.
    if (++artCheckCounter >= 60)
    {
        artCheckCounter = 0;
        art->rescanIfChanged();
        if (art->generation() != artGeneration)   // also when another window of the plug-in saw the change first
        {
            artGeneration = art->generation();
            artKey.clear();
            refreshArt();
            browser.refresh();
        }
    }
    if (fadeStart != 0)
    {
        content.repaint (stageArea);
        if (! isBannerFading()) fadeStart = 0, fadeFrom = {};
    }

    if (libraryPage.isVisible() && ++liveCounter >= 5)
    {
        liveCounter = 0;
        const auto& st = proc.getStreamer();
        LibraryPage::Live live;
        live.activeStreams = st.activeStreams();
        live.heldByThisInstance = proc.getStreamingChannelsHeld();
        live.underruns = st.underruns();
        live.exhausted = st.channelsExhausted();
        live.readErrors = st.readErrors();
        live.ringBytes = st.ramBytes();
        libraryPage.updateLive (live);
    }

    const auto rate = proc.getCurrentSampleRate();
    juce::String s;
    s << "Voices " << proc.getActiveVoices();
    s << "     Instrument RAM " << (inst != nullptr ? juce::File::descriptionOfSizeInBytes ((juce::int64) inst->memoryBytes()) : juce::String ("-"));
    if (inst != nullptr && inst->streamedSampleCount() > 0) s << " (" << inst->streamedSampleCount() << " samples streamed)";
    s << "     Cache " << juce::File::descriptionOfSizeInBytes ((juce::int64) proc.getLibrary().cachedBytes());
    if (rate > 0) s << "     " << juce::String (rate / 1000.0, 1) << " kHz / " << proc.getCurrentBlockSize() << " samples";
    if (inst != nullptr && inst->missingFiles.size() > 0) s << "     " << inst->missingFiles.size() << " missing files";
    if (s != statusText || proc.isLoading()) { statusText = s; content.repaint(); }
    else content.repaint (keyboardArea.withWidth (70));
    content.repaint (statusArea);
}
