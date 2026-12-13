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
      volume (p.apvts, params::id::masterVolume, swell::tr ("Volume", "Volume", "Volumen")),
      attack (p.apvts, params::id::attack, swell::tr ("Attack", "Attaque", "Ataque")),
      decay (p.apvts, params::id::decay, "Decay"),
      sustain (p.apvts, params::id::sustain, "Sustain"),
      release (p.apvts, params::id::release, "Release"),
      velocity (p.apvts, params::id::velocitySens, swell::tr ("Velocity", "Vélocité", "Velocidad")),
      transpose (p.apvts, params::id::transpose, "Transp."),
      fine (p.apvts, params::id::fineTune, swell::tr ("Fine", "Fin", "Fino")),
      bend (p.apvts, params::id::pitchBendRange, "Bend"),
      fxRack (p),
      browser (presets),
      libraryPage (p.getLibrary(), presets),
      moduleEditor (p),
      keyboard (p.keyboardState)
{
    setLookAndFeel (&look);
    logo = juce::ImageCache::getFromMemory (BinaryData::swell_logo_png, BinaryData::swell_logo_pngSize);

    addAndMakeVisible (content);
    for (auto* c : std::initializer_list<juce::Component*> { &prevButton, &nextButton, &randomButton, &favouriteButton, &saveButton, &gearButton,
                                                              &volume, &attack, &decay, &sustain, &release, &velocity, &transpose, &fine, &bend,
                                                              &linButton, &expButton, &polyphonyBox, &fxRack, &browser, &keyboard, &meter })
        content.addAndMakeVisible (c);
    content.addChildComponent (moduleEditor);
    content.addChildComponent (libraryPage);

    // The FX rack (Documentation/PHASE5_DESIGN.md §6.2): a click on a module's name opens its detail editor.
    fxRack.onExpand = [this] (const juce::String& id) { openModuleEditor (id); };
    moduleEditor.onClose = [this] { content.repaint (stageArea.getUnion (fxArea)); };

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
    saveButton.setTooltip (swell::tr ("Save, Save As, Reset, tags and preset files", "Enregistrer, Enregistrer sous, Réinitialiser, tags et fichiers de presets", "Guardar, Guardar como, Restablecer, etiquetas y archivos de presets"));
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

    for (auto n : { "32", "64", "128", "256" })
        polyphonyBox.addItem (juce::String (n) + " " + swell::tr ("voices", "voix", "voces"), polyphonyBox.getNumItems() + 1);
    polyAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, params::id::polyphony, polyphonyBox);
    polyphonyBox.setTooltip (swell::tr ("Maximum number of simultaneous voices", "Nombre maximal de voix simultanées", "Número máximo de voces simultáneas"));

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
    linButton.setTooltip (swell::tr ("Linear envelope curves (electronic, organ-like)", "Courbes d'enveloppe linéaires (électronique, style orgue)", "Curvas de envolvente lineales (electrónicas, tipo órgano)"));
    expButton.setTooltip (swell::tr ("Exponential envelope curves (natural decay of acoustic instruments)", "Courbes d'enveloppe exponentielles (extinction naturelle des instruments acoustiques)", "Curvas de envolvente exponenciales (caída natural de los instrumentos acústicos)"));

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

void SwellKeysEditor::openModuleEditor (const juce::String& moduleId)
{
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
    rightArea = r.removeFromRight (330);
    r.removeFromRight (16);
    // Centre column: the instrument's banner, the FX rack under it; a module's detail editor covers both.
    moduleEditor.setBounds (r);
    stageArea = r.removeFromTop (200);
    r.removeFromTop (10);
    fxArea = r;
    fxRack.setBounds (fxArea);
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
    drawOnBaseline (g, swell::tr ("PREMIUM KEYBOARD COLLECTION", "COLLECTION DE CLAVIERS PREMIUM", "COLECCIÓN DE TECLADOS PREMIUM"), uiFont (10.5f, true).withExtraKerningFactor (0.12f), x, taglineBaseline);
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
    const auto shownName = presetName.isNotEmpty() ? presetName : swell::tr ("No preset", "Aucun preset", "Sin preset");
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
    if (presetModified) category << "   " << juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) << "   " << swell::tr ("EDITED", "MODIFIÉ", "EDITADO");
    drawSpacedText (g, category, pa.withTrimmedTop (32).withTrimmedBottom (4).toFloat(), uiFont (10.5f, true), 0.18f, juce::Justification::centred);
    if (proc.isLoading())
    {
        const auto bar = presetArea.toFloat().reduced (12.0f, 0).withTop ((float) presetArea.getBottom() - 4.0f).withHeight (2.0f);
        g.setColour (colours::border);
        g.fillRect (bar);
        g.setColour (colours::glow);
        g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, proc.getLoadProgress())));
    }

    paintStage (g);

    // Right panel.
    auto rp = rightArea.toFloat();
    g.setColour (colours::panel);
    g.fillRoundedRectangle (rp, 12.0f);
    g.setColour (colours::border.withAlpha (0.7f));
    g.drawRoundedRectangle (rp.reduced (0.5f), 12.0f, 1.0f);
    g.setColour (colours::champagne);
    drawSpacedText (g, swell::tr ("AMP ENVELOPE", "ENVELOPPE D'AMPLITUDE", "ENVOLVENTE DE AMPLITUD"), rp.withHeight (46.0f).withTrimmedLeft (22.0f), uiFont (12.5f, true), 0.2f, juce::Justification::centredLeft);
    drawSpacedText (g, swell::tr ("PLAYING", "JEU", "INTERPRETACIÓN"), { rp.getX() + 22.0f, (float) velocity.getY() - 44.0f, 200.0f, 30.0f }, uiFont (12.5f, true), 0.2f, juce::Justification::centredLeft);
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
        parts.add (juce::String ((int) e->samples.size()) + " " + swell::tr ("samples", "samples", "samples"));
        if (e->lowestRoot <= e->highestRoot) parts.add (swell::tr ("sampled ", "échantillonné ", "muestreado ") + midiNoteName (e->lowestRoot) + " - " + midiNoteName (e->highestRoot));
        if (! e->samples.empty()) parts.add (juce::String (e->samples.front().info.sampleRate / 1000.0, 1) + " kHz / " + juce::String (e->samples.front().info.bitsPerSample) + "-bit");
        parts.add (juce::String (juce::jmax (1, e->velocityLayers.size())) + (e->velocityLayers.size() > 1 ? swell::tr (" velocity layers", " couches de vélocité", " capas de velocidad") : swell::tr (" velocity layer", " couche de vélocité", " capa de velocidad")));
        instDetails = parts.joinIntoString ("  -  ");
        if (e->description.isNotEmpty()) instDetails << "\n" << e->description;
    }
    else if (shownId.isNotEmpty())
    {
        instName = shownId.fromLastOccurrenceOf ("/", false, false);
        instDetails = proc.getLibrary().isScanning() ? swell::tr ("Scanning the library...", "Analyse de la bibliothèque...", "Analizando la biblioteca...")
                                                       : swell::tr ("This instrument is not in the scanned libraries.", "Cet instrument n'est pas dans les bibliothèques analysées.", "Este instrumento no está en las bibliotecas analizadas.");
    }
    else if (! proc.getLibrary().root().isDirectory())
        instDetails = swell::tr ("Library not found. Open Library & Settings (gear button) and choose Relocate... or Import Library...", "Bibliothèque introuvable. Ouvre Bibliothèque et réglages (bouton engrenage) et choisis Déplacer... ou Importer une bibliothèque...", "Biblioteca no encontrada. Abre Biblioteca y ajustes (botón de engranaje) y elige Reubicar... o Importar biblioteca...");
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
    favouriteButton.setTooltip (fav ? swell::tr ("Remove the preset from the favourites", "Retirer le preset des favoris", "Quitar el preset de favoritos")
                                     : swell::tr ("Add the preset to the favourites", "Ajouter le preset aux favoris", "Añadir el preset a favoritos"));
    browser.setCurrentKey (shownPresetKey);
    refreshArt();   // a preset may name its own illustration
    content.repaint (headerArea);
}

void SwellKeysEditor::loadPreset (const juce::String& key, bool addToRecents)
{
    if (! proc.loadPreset (key, addToRecents))
        showError (swell::tr ("Load Preset", "Charger le preset", "Cargar preset"), proc.getPresetError());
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
    dialogs::inform (*this, title, message.isNotEmpty() ? message : swell::tr ("Something went wrong.", "Une erreur s'est produite.", "Algo ha fallado."));
}

void SwellKeysEditor::showSaveMenu()
{
    const auto key = proc.getCurrentPresetKey();
    const auto* info = presets.find (key);
    const bool isUser = info != nullptr && info->source == PresetSource::user;
    juce::PopupMenu menu;
    menu.addItem (1, swell::tr ("Save", "Enregistrer", "Guardar"), isUser);
    menu.addItem (2, swell::tr ("Save As...", "Enregistrer sous...", "Guardar como..."), proc.getSelectedInstrumentId().isNotEmpty());
    menu.addSeparator();
    menu.addItem (3, swell::tr ("Reset Preset", "Réinitialiser le preset", "Restablecer preset"), proc.isPresetModified());
    menu.addItem (4, swell::tr ("Edit Tags...", "Modifier les tags...", "Editar etiquetas..."), info != nullptr);
    menu.addSeparator();
    menu.addItem (5, swell::tr ("Import Preset File...", "Importer un fichier de preset...", "Importar archivo de preset..."));
    menu.addItem (6, swell::tr ("Show User Presets Folder", "Afficher le dossier des presets utilisateur", "Mostrar la carpeta de presets de usuario"));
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
                ed->showError (swell::tr ("Save Preset", "Enregistrer le preset", "Guardar preset"), ed->proc.getPresetError());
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
    dialogs::askForText (*this, swell::tr ("Save Preset As", "Enregistrer le preset sous", "Guardar preset como"),
                         swell::tr ("A new user preset with the instrument and every setting.", "Un nouveau preset utilisateur avec l'instrument et tous les réglages.", "Un nuevo preset de usuario con el instrumento y todos los ajustes."),
                         { { swell::tr ("Name", "Nom", "Nombre"), proc.getCurrentPresetName() }, { swell::tr ("Tags (separated by commas)", "Tags (séparés par des virgules)", "Etiquetas (separadas por comas)"), d.tags.joinIntoString (", ") } },
                         swell::tr ("Save", "Enregistrer", "Guardar"),
                         [safe] (const juce::StringArray& v)
                         {
                             auto* ed = safe.getComponent();
                             if (ed == nullptr) return;
                             if (ed->proc.saveUserPreset (v[0], dialogs::splitTags (v[1]), true).isEmpty())
                                 ed->showError (swell::tr ("Save Preset As", "Enregistrer le preset sous", "Guardar preset como"), ed->proc.getPresetError());
                             ed->refreshPresetInfo();
                         });
}

void SwellKeysEditor::editTags()
{
    const auto key = proc.getCurrentPresetKey();
    if (presets.find (key) == nullptr) return;
    juce::Component::SafePointer<SwellKeysEditor> safe (this);
    dialogs::askForText (*this, swell::tr ("Edit Tags", "Modifier les tags", "Editar etiquetas"),
                         swell::tr ("Your tags for \"", "Tes tags pour « ", "Tus etiquetas para «") + proc.getCurrentPresetName() + swell::tr ("\", separated by commas.", " », séparés par des virgules.", "», separadas por comas."),
                         { { swell::tr ("Tags", "Tags", "Etiquetas"), presets.userTags (key).joinIntoString (", ") } }, swell::tr ("Save Tags", "Enregistrer les tags", "Guardar etiquetas"),
                         [safe, key] (const juce::StringArray& v)
                         {
                             if (auto* ed = safe.getComponent()) ed->presets.setUserTags (key, dialogs::splitTags (v[0]));
                         });
}

void SwellKeysEditor::importPresetFile()
{
    chooser = std::make_unique<juce::FileChooser> (swell::tr ("Import a Swell Keys preset", "Importer un preset Swell Keys", "Importar un preset de Swell Keys"), juce::File::getSpecialLocation (juce::File::userHomeDirectory),
                                                   juce::String ("*") + presetio::kExtension, true);
    juce::Component::SafePointer<SwellKeysEditor> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
    {
        auto* ed = safe.getComponent();
        const auto file = fc.getResult();
        if (ed == nullptr || ! file.existsAsFile()) return;
        const auto key = ed->presets.importFile (file);
        if (key.isEmpty()) ed->showError (swell::tr ("Import Preset File", "Importer un fichier de preset", "Importar archivo de preset"), ed->presets.lastError());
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
    s << swell::tr ("Voices ", "Voix ", "Voces ") << proc.getActiveVoices();
    s << "     " << swell::tr ("Instrument RAM ", "RAM instrument ", "RAM instrumento ") << (inst != nullptr ? juce::File::descriptionOfSizeInBytes ((juce::int64) inst->memoryBytes()) : juce::String ("-"));
    if (inst != nullptr && inst->streamedSampleCount() > 0) s << " (" << inst->streamedSampleCount() << " " << swell::tr ("samples streamed", "samples en streaming", "samples en streaming") << ")";
    s << "     " << swell::tr ("Cache ", "Cache ", "Caché ") << juce::File::descriptionOfSizeInBytes ((juce::int64) proc.getLibrary().cachedBytes());
    if (rate > 0) s << "     " << juce::String (rate / 1000.0, 1) << " kHz / " << proc.getCurrentBlockSize() << " " << swell::tr ("samples", "échantillons", "muestras");
    if (inst != nullptr && inst->missingFiles.size() > 0) s << "     " << inst->missingFiles.size() << " " << swell::tr ("missing files", "fichiers manquants", "archivos que faltan");
    if (s != statusText || proc.isLoading()) { statusText = s; content.repaint(); }
    else content.repaint (keyboardArea.withWidth (70));
    content.repaint (statusArea);
}
