// Swell Keys - tests of the illustrations: index by file name, lookup priority, user folder, caches, editor banner.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "UI/Illustrations.h"
#include "Library/LibraryScanner/LibraryScanner.h"
#include "Library/Metadata/DisplayNames.h"
#include "Utilities/AppPaths.h"
#include "TestCommon.h"

using namespace swellkeys;
using swellkeys::ui::Illustrations;

namespace
{
// A solid image (or two halves) encoded as PNG / JPEG in memory.
juce::MemoryBlock encode (juce::Colour left, juce::Colour right, int w, int h, bool jpeg = false)
{
    juce::Image img (juce::Image::RGB, w, h, false);
    {
        juce::Graphics g (img);
        g.setColour (left);
        g.fillRect (0, 0, w / 2, h);
        g.setColour (right);
        g.fillRect (w / 2, 0, w - w / 2, h);
    }
    juce::MemoryOutputStream out;
    if (jpeg) { juce::JPEGImageFormat f; f.setQuality (0.95f); f.writeImageToStream (img, out); }
    else      { juce::PNGImageFormat f; f.writeImageToStream (img, out); }
    return out.getMemoryBlock();
}

bool writeImage (const juce::File& f, juce::Colour c, bool jpeg = false)
{
    f.getParentDirectory().createDirectory();
    const auto data = encode (c, c, 96, 64, jpeg);
    return f.replaceWithData (data.getData(), data.getSize());
}

// Close to the colour (JPEG / scaling tolerance).
bool near (juce::Colour a, juce::Colour b, int tolerance = 24)
{
    return std::abs (a.getRed() - b.getRed()) <= tolerance && std::abs (a.getGreen() - b.getGreen()) <= tolerance
           && std::abs (a.getBlue() - b.getBlue()) <= tolerance;
}

juce::String describe (juce::Colour c) { return "rgb(" + juce::String (c.getRed()) + "," + juce::String (c.getGreen()) + "," + juce::String (c.getBlue()) + ")"; }

bool waitUntil (std::function<bool()> cond, int ms)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (! cond())
    {
        if (juce::Time::getMillisecondCounter() > end) return false;
        pumpMessages (10);
    }
    return true;
}

bool writeTone (const juce::File& f, int midiNote, double seconds)
{
    f.getParentDirectory().createDirectory();
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
    if (out == nullptr) return false;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (16));
    if (writer == nullptr) return false;
    const int n = (int) (seconds * 48000.0);
    juce::AudioBuffer<float> b (2, n);
    const double hz = 440.0 * std::pow (2.0, (midiNote - 69) / 12.0);
    for (int i = 0; i < n; ++i)
    {
        const auto v = 0.3f * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / 48000.0);
        b.setSample (0, i, v); b.setSample (1, i, v);
    }
    return writer->writeFromAudioSampleBuffer (b, 0, n);
}

const juce::Colour red { 0xffc83228 }, green { 0xff28b43c }, blue { 0xff2850c8 }, yellow { 0xffd2c828 };

//==============================================================================
void testNormaliseAndIndex()
{
    section ("Illustrations: names and index");
    check (Illustrations::normalise ("  Keys -Classic   Rhodes ") == "keys - classic rhodes"
           && Illustrations::normalise ("KEYS - CLASSIC RHODES") == "keys - classic rhodes"
           && Illustrations::normalise ("Keys_-_Classic_Rhodes") == "keys - classic rhodes",
           "names compared without case and extra spaces ('_' = space)", Illustrations::normalise ("  Keys -Classic   Rhodes "));
    const juce::String precomposed = juce::CharPointer_UTF8 ("Cat\xc3\xa9gorie - \xc3\x89lectrique \xc5\x92uvre");
    const juce::String decomposed = juce::CharPointer_UTF8 ("Cate\xcc\x81gorie - E\xcc\x81lectrique \xc5\x92uvre");
    check (Illustrations::normalise (precomposed) == "categorie - electrique oeuvre" && Illustrations::normalise (decomposed) == "categorie - electrique oeuvre",
           "accents ignored, precomposed or decomposed (macOS file names)", Illustrations::normalise (decomposed));
    check (Illustrations::normalise (juce::CharPointer_UTF8 ("Piano \xe2\x80\x93 Cinematic")) == "piano - cinematic",
           "an en dash counts as the separator");

    const auto a = encode (red, red, 32, 32), b = encode (green, green, 32, 32), c = encode (blue, blue, 32, 32), d = encode (yellow, yellow, 32, 32);
    Illustrations art ({ { "Category - Alpha.png", a.getData(), a.getSize() },
                         { "Alpha - Sine A.png", b.getData(), b.getSize() },
                         { juce::CharPointer_UTF8 ("Category - \xc3\x89lectrique.png"), c.getData(), c.getSize() },
                         { "Lonely.png", d.getData(), d.getSize() } },
                       testTempFolder().getChildFile ("swellkeys-art-none"));
    const auto& entries = art.entries();
    const auto* cat = art.entry ("category - alpha");
    const auto* inst = art.entry ("alpha - sine a");
    const auto* lonely = art.entry ("lonely");
    check (entries.size() == 4 && cat != nullptr && inst != nullptr && lonely != nullptr, "every image indexed by its normalised name", juce::String ((int) entries.size()));
    check (cat != nullptr && cat->isCategory && cat->group == "Category" && cat->subject == "Alpha"
           && inst != nullptr && ! inst->isCategory && inst->group == "Alpha" && inst->subject == "Sine A"
           && lonely != nullptr && lonely->group.isEmpty() && lonely->subject == "Lonely" && ! lonely->isCategory,
           "names parsed: 'Category - <folder>', '<folder> - <instrument>', a name without ' - '");

    // Priority: preset field > instrument (display name, then folder) > category (folder, then display) > none.
    Illustrations::Subject s;
    s.categoryFolder = "Alpha"; s.categoryDisplay = "Alpha"; s.instrumentName = "Sine A"; s.instrumentFolder = "Sine A";
    const auto own = art.find (s);
    s.instrumentName = "Sine B"; s.instrumentFolder = "Sine B";
    const auto byCategory = art.find (s);
    s.instrumentName = "Display Name"; s.instrumentFolder = "sine a";
    const auto byFolder = art.find (s);
    Illustrations::Subject none;
    none.categoryFolder = "Gamma"; none.instrumentName = "Sine A";
    check (own == "alpha - sine a" && byCategory == "category - alpha" && byFolder == "alpha - sine a" && art.find (none).isEmpty(),
           "lookup: instrument image first, then the category's, else none",
           own + " / " + byCategory + " / " + byFolder + " / '" + art.find (none) + "'");
    Illustrations::Subject withPreset = s;
    withPreset.presetIllustration = "Lonely.PNG";
    Illustrations::Subject missingPresetArt = s;
    missingPresetArt.presetIllustration = "nothing-like-this.png";
    check (art.find (withPreset) == "lonely" && art.find (missingPresetArt) == "alpha - sine a",
           "a preset's own illustration wins; unknown, it falls back to the instrument / category");
    Illustrations::Subject shouty;
    shouty.categoryFolder = "ALPHA"; shouty.instrumentName = "sine   a";
    Illustrations::Subject accents;
    accents.categoryFolder = "electrique"; accents.instrumentName = "Whatever";
    Illustrations::Subject displayOnly;
    displayOnly.categoryFolder = "Folder Name"; displayOnly.categoryDisplay = juce::CharPointer_UTF8 ("\xc3\xa9LECTRIQUE");
    check (art.find (shouty) == "alpha - sine a" && art.find (accents) == "category - electrique" && art.find (displayOnly) == "category - electrique",
           "case- and accent-insensitive match, the category's display name as a fallback",
           art.find (shouty) + " / " + art.find (accents) + " / " + art.find (displayOnly));

    // Decoding: lazy, cached; scaled versions: cached per size, exact size, cropped around the focus.
    check (art.decodeCount() == 0, "nothing decoded before an image is used");
    const auto img1 = art.getImage ("category - alpha");
    const auto img2 = art.getImage ("category - alpha");
    check (img1.isValid() && img1.getWidth() == 32 && art.decodeCount() == 1 && img2.isValid(), "decoded once, then from the cache",
           juce::String (art.decodeCount()) + " decodes");
    check (! art.getImage ("no such image").isValid() && ! art.getCover ("", 10, 10).isValid(), "unknown key: no image, no crash");
    const auto halves = encode (red, green, 200, 100);
    Illustrations two ({ { "Category - Halves.png", halves.getData(), halves.getSize() } }, {});
    const auto left = two.getCover ("category - halves", 40, 80, 0.0f, 0.5f);
    const auto right = two.getCover ("category - halves", 40, 80, 1.0f, 0.5f);
    const auto again = two.getCover ("category - halves", 40, 80, 0.0f, 0.5f);
    check (left.getWidth() == 40 && left.getHeight() == 80 && near (left.getPixelAt (20, 40), red) && near (right.getPixelAt (20, 40), green),
           "cover: exact size, cropped around the focus point (left half / right half of a wider image)",
           describe (left.getPixelAt (20, 40)) + " / " + describe (right.getPixelAt (20, 40)));
    check (two.scaleCount() == 2 && two.decodeCount() == 1 && again.getPixelAt (5, 5) == left.getPixelAt (5, 5) && two.hasCover ("category - halves", 40, 80, 0.0f, 0.5f),
           "scaled versions cached per size and focus (paint only draws)", juce::String (two.scaleCount()) + " scaled, " + juce::String (two.decodeCount()) + " decoded");
    const auto wide = two.getCover ("category - halves", 300, 50);
    check (wide.getWidth() == 300 && wide.getHeight() == 50 && near (wide.getPixelAt (10, 25), red) && near (wide.getPixelAt (290, 25), green),
           "cover wider than the image: the full width, cropped vertically");
}

//==============================================================================
void testUserFolder()
{
    section ("Illustrations: user folder");
    auto folder = testTempFolder().getChildFile ("swellkeys-art-user");
    folder.deleteRecursively();
    const auto a = encode (red, red, 32, 32);
    Illustrations art ({ { "Category - Alpha.png", a.getData(), a.getSize() } }, folder);
    check (art.getUserFolder() == folder && art.entries().size() == 1 && ! art.rescanIfChanged(), "missing user folder: embedded images only, nothing to rescan");
    const int gen0 = art.generation();
    check (near (art.getImage ("category - alpha").getPixelAt (5, 5), red), "embedded image shown");

    // Replaces an embedded image, adds a new one; other files are ignored.
    const bool written = writeImage (folder.getChildFile ("CATEGORY - alpha.jpg"), blue, true)
                         && writeImage (folder.getChildFile ("Beta - Sine C.png"), green)
                         && folder.getChildFile ("notes.txt").replaceWithText ("not an image")
                         && writeImage (folder.getChildFile (".hidden - image.png"), yellow);
    check (written, "user images written (temporary folder)");
    check (art.rescanIfChanged() && art.generation() != gen0, "a change in the user folder is seen (index rebuilt)");
    const auto* cat = art.entry ("category - alpha");
    const auto* beta = art.entry ("beta - sine c");
    check (art.entries().size() == 2 && cat != nullptr && cat->fromUserFolder && beta != nullptr && beta->fromUserFolder,
           "user image replaces the embedded one of the same name, adds the others; text and hidden files ignored",
           juce::String ((int) art.entries().size()) + " images");
    check (near (art.getImage ("category - alpha").getPixelAt (5, 5), blue) && near (art.getImage ("beta - sine c").getPixelAt (5, 5), green),
           "the user's pixels are drawn (decoded from the folder, cache cleared)");
    check (! art.rescanIfChanged(), "nothing changed: no rebuild");
    Illustrations::Subject s;
    s.categoryFolder = "Beta"; s.instrumentName = "Sine C";
    check (art.find (s) == "beta - sine c", "an instrument image from the user folder is found");

    folder.getChildFile ("CATEGORY - alpha.jpg").deleteFile();
    check (art.rescanIfChanged() && near (art.getImage ("category - alpha").getPixelAt (5, 5), red) && ! art.entry ("category - alpha")->fromUserFolder,
           "user image removed: the embedded one is back");

    // The default folder: ~/Music/Swell Audio/Swell Keys/Illustrations, overridable (the tests never read the real one).
    const auto saved = Illustrations::defaultUserFolder();
    Illustrations::setUserFolderOverride ({});
    const auto real = Illustrations::defaultUserFolder();
    Illustrations::setUserFolderOverride (saved);
    check (real == juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Swell Audio/Swell Keys/Illustrations")
           && Illustrations::defaultUserFolder() == saved && saved != real,
           "default user folder in ~/Music/Swell Audio/Swell Keys; this run uses a temporary one", saved.getFullPathName());
    folder.deleteRecursively();
}


//==============================================================================
// Files with an image name that cannot be decoded: never read again on every paint, something else is shown.
void testUndecodable()
{
    section ("Illustrations: files that cannot be decoded");
    auto folder = testTempFolder().getChildFile ("swellkeys-art-broken");
    folder.deleteRecursively();
    folder.createDirectory();
    const auto catA = encode (red, red, 32, 32), instA = encode (green, green, 32, 32), catB = encode (blue, blue, 32, 32);
    const auto png = encode (yellow, yellow, 64, 64);
    // A PNG cut after its header (truncated download): looks like a PNG, does not decode.
    const juce::MemoryBlock truncated (png.getData(), juce::jmin ((size_t) 48, png.getSize()));
    // A HEIC renamed to .png (its first bytes are not a PNG / JPEG).
    const char heic[] = "\0\0\0\x18" "ftypheic\0\0\0\0mif1heic";
    bool written = folder.getChildFile ("Alpha - Sine A.png").replaceWithData (truncated.getData(), truncated.getSize())
                   && folder.getChildFile ("Category - Alpha.png").replaceWithData (heic, sizeof (heic))
                   && folder.getChildFile ("Beta - Sine B.png").replaceWithData (truncated.getData(), truncated.getSize());
    check (written, "broken user images written (temporary folder)");
    Illustrations art ({ { "Category - Alpha.png", catA.getData(), catA.getSize() },
                         { "Alpha - Sine A.png", instA.getData(), instA.getSize() },
                         { "Category - Beta.png", catB.getData(), catB.getSize() } },
                       folder);
    const auto* cat = art.entry ("category - alpha");
    check (cat != nullptr && ! cat->fromUserFolder && near (art.getImage ("category - alpha").getPixelAt (5, 5), red),
           "a file that is not a JPEG / PNG inside (renamed HEIC) is left out: the embedded image stays");
    check (! art.rescanIfChanged(), "the left-out file does not make the folder look changed at every check");

    // Truncated user file replacing an embedded image: the embedded one is used, the file is not read again.
    const auto inst = art.getImage ("alpha - sine a");
    const int afterFallback = art.decodeCount();
    check (inst.isValid() && near (inst.getPixelAt (5, 5), green) && ! art.entry ("alpha - sine a")->fromUserFolder && ! art.hasFailed ("alpha - sine a"),
           "a user file that fails to decode gives way to the embedded image of the same name", describe (inst.getPixelAt (5, 5)));

    // Truncated file with no embedded image: remembered as failed, never decoded again.
    const int before = art.decodeCount();
    const bool firstInvalid = ! art.getImage ("beta - sine b").isValid();
    const int afterFirst = art.decodeCount();
    bool allInvalid = firstInvalid;
    for (int i = 0; i < 90; ++i)   // three seconds of 30 Hz paints
        allInvalid &= ! art.getCover ("beta - sine b", 200, 100).isValid() && ! art.getImage ("beta - sine b").isValid();
    check (allInvalid && afterFirst == before + 1 && art.decodeCount() == afterFirst && art.hasFailed ("beta - sine b"),
           "an undecodable file is read once, then never again (not at every paint)",
           juce::String (art.decodeCount() - before) + " decode attempts, " + juce::String (afterFallback) + " before");

    // The lookups skip it: the category's image is shown instead of the vector banner.
    Illustrations art2 ({ { "Category - Beta.png", catB.getData(), catB.getSize() } }, folder);
    Illustrations::Subject s;
    s.categoryFolder = "Beta"; s.instrumentName = "Sine B";
    const auto found = art2.find (s);
    const auto resolved = art2.resolve (s);
    check (found == "beta - sine b" && resolved == "category - beta" && art2.find (s) == "category - beta"
           && near (art2.getCover (resolved, 20, 10).getPixelAt (5, 5), blue),
           "resolve: an instrument image that cannot be decoded gives the category's image", found + " -> " + resolved);
    const int d = art2.decodeCount();
    check (art2.resolve (s) == "category - beta" && art2.resolveCategory ("Beta") == "category - beta" && art2.decodeCount() == d,
           "resolving again decodes nothing (failures and successes remembered)");

    // A fixed file (folder changed): tried again.
    folder.getChildFile ("Beta - Sine B.png").replaceWithData (png.getData(), png.getSize());
    folder.getChildFile ("Beta - Sine B.png").setLastModificationTime (juce::Time::getCurrentTime() + juce::RelativeTime::seconds (5));
    check (art2.rescanIfChanged() && art2.resolve (s) == "beta - sine b" && ! art2.hasFailed ("beta - sine b"),
           "the file replaced by a good one: used after the rescan");
    folder.deleteRecursively();
}

//==============================================================================
// Caches sized to what is on screen: the banner and every category thumbnail rebuilt together at a new size.
void testCacheSizes()
{
    section ("Illustrations: cache sizes");
    std::vector<juce::MemoryBlock> data;
    std::vector<Illustrations::EmbeddedImage> list;
    const juce::Colour colours[] = { red, green, blue, yellow, juce::Colour (0xff808080), juce::Colour (0xff20c0c0), juce::Colour (0xffc020c0) };
    const int numCategories = 6;
    data.reserve ((size_t) numCategories + 1);
    for (int i = 0; i < numCategories; ++i)
        data.push_back (encode (colours[i], colours[i], 320, 200));
    data.push_back (encode (colours[6], colours[6], 320, 200));
    for (int i = 0; i < numCategories; ++i)
        list.push_back ({ "Category - Cat " + juce::String (i) + ".png", data[(size_t) i].getData(), data[(size_t) i].getSize() });
    list.push_back ({ "Cat 0 - Banner.png", data.back().getData(), data.back().getSize() });
    Illustrations art (list, {});
    check (art.decodedCapacity() >= (size_t) numCategories + 1, "decoded images kept: every category image plus the banner",
           juce::String ((int) art.decodedCapacity()));

    // Banner, then every thumbnail, at three successive sizes (a resize): each image decoded once only.
    for (int step = 0; step < 3; ++step)
    {
        art.getCover ("cat 0 - banner", 300 + step * 40, 80 + step * 10);
        for (int i = 0; i < numCategories; ++i)
            art.getCover ("category - cat " + juce::String (i), 46 + step * 4, 22 + step * 2, 0.5f, 0.45f, 1.4f);
    }
    check (art.decodeCount() == numCategories + 1, "new sizes for the banner and every thumbnail: no image decoded again",
           juce::String (art.decodeCount()) + " decodes for " + juce::String (numCategories + 1) + " images");

    // Scaled versions: least recently used out first, the one in use survives, memory bounded.
    for (int w = 100; w < 100 + 80 * 4; w += 4)
    {
        art.getCover ("cat 0 - banner", 400, 100);                     // the current size, used at every step
        art.getCover ("category - cat 1", w, w / 2);                   // the sizes a drag-resize passes through
    }
    check (art.hasCover ("cat 0 - banner", 400, 100) && art.coverBytes() <= Illustrations::maxCoverBytes && art.coverCount() <= 48,
           "scaled versions: the one in use kept while older sizes are dropped, memory bounded",
           juce::String ((int) art.coverCount()) + " kept, " + juce::File::descriptionOfSizeInBytes ((juce::int64) art.coverBytes()));
    const int scalesBefore = art.scaleCount();
    art.getCover ("cat 0 - banner", 400, 100);
    check (art.scaleCount() == scalesBefore, "the cover in use is still a cache hit");

    // A very tall user image is reduced at decode on both sides, not only its width.
    const auto tall = encode (red, red, 200, 2400);
    Illustrations tallArt ({ { "Category - Tall.png", tall.getData(), tall.getSize() } }, {});
    const auto t = tallArt.getImage ("category - tall");
    check (t.isValid() && t.getHeight() <= Illustrations::maxDecodedSide && t.getWidth() <= Illustrations::maxDecodedSide && t.getWidth() >= 120,
           "a tall image is reduced at decode (height limited too, proportions kept)", juce::String (t.getWidth()) + " x " + juce::String (t.getHeight()));
}

//==============================================================================
void testEmbedded (const juce::File& libraryRoot)
{
    section ("Illustrations: embedded artwork");
    const auto embedded = Illustrations::embeddedImages();
    size_t bytes = 0;
    bool decodes = true, named = true;
    int categories = 0;
    Illustrations art (embedded, {});
    juce::StringArray badNames;
    for (auto& e : art.entries())
    {
        const auto img = art.getImage (e.key);
        decodes &= img.isValid() && img.getWidth() >= 640 && img.getHeight() >= 360;
        if (e.group.isEmpty() || e.subject.isEmpty()) { named = false; badNames.add (e.fileName); }
        if (e.isCategory) ++categories;
    }
    for (auto& e : embedded) bytes += e.size;
    check (! embedded.empty() && art.entries().size() == embedded.size() && decodes, "every embedded illustration decodes",
           juce::String ((int) embedded.size()) + " images, " + juce::File::descriptionOfSizeInBytes ((juce::int64) bytes));
    check (named && categories > 0, "every embedded name is '<group> - <subject>'", badNames.joinIntoString (", "));

    if (! libraryRoot.isDirectory()) return;
    DisplayNames names;
    names.loadBuiltIn();
    names.loadOverrides (libraryRoot);
    const auto model = LibraryScanner::scan (libraryRoot, names);
    juce::StringArray missing, own, unmatched;
    for (auto& c : model.categories)
        if (art.findCategory (c.folder, c.display).isEmpty()) missing.add (c.folder);
    for (auto& inst : model.instruments)
    {
        Illustrations::Subject s;
        s.categoryFolder = inst.categoryFolder; s.categoryDisplay = inst.categoryDisplay;
        s.instrumentName = inst.displayName; s.instrumentFolder = inst.folderName;
        const auto key = art.find (s);
        if (key.isNotEmpty() && ! art.entry (key)->isCategory) own.add (inst.id);
    }
    // Each instrument image must name an instrument of the library (a typo would leave it unused).
    for (auto& e : art.entries())
    {
        if (e.isCategory) continue;
        bool used = false;
        for (auto& inst : model.instruments)
            used |= Illustrations::normalise (inst.categoryFolder + " - " + inst.displayName) == e.key
                    || Illustrations::normalise (inst.categoryFolder + " - " + inst.folderName) == e.key;
        if (! used) unmatched.add (e.fileName);
    }
    check (! model.categories.empty() && missing.isEmpty(), "every category folder of the library has an illustration",
           missing.isEmpty() ? juce::String ((int) model.categories.size()) + " categories" : "missing: " + missing.joinIntoString (", "));
    check (unmatched.isEmpty(), "every instrument illustration names an instrument of the library",
           unmatched.isEmpty() ? juce::String (own.size()) + " instruments with their own image: " + own.joinIntoString (", ") : "unused: " + unmatched.joinIntoString (", "));
}

//==============================================================================
// The editor's banner and the browser's thumbnails, with and without images (synthetic library, user folder images).
void testEditor()
{
    section ("Illustrations: editor banner and browser thumbnails");
    auto base = testTempFolder().getChildFile ("swellkeys-art-editor");
    base.deleteRecursively();
    auto lib = base.getChildFile ("Library");
    // Category names that no embedded image uses: only the images written below can match.
    const juce::String catA = "Zq Alpha", catB = "Zq Beta";
    bool written = true;
    for (auto& id : { catA + "/Sine A", catA + "/Sine B", catB + "/Sine C" })
        written &= writeTone (lib.getChildFile (id).getChildFile (id.fromFirstOccurrenceOf ("/", false, false) + " C4.wav"), 60, 1.0);
    auto artFolder = base.getChildFile ("Illustrations");
    written &= writeImage (artFolder.getChildFile ("Category - " + catA + ".png"), red)
               && writeImage (artFolder.getChildFile (catA.toLowerCase() + " - sine b.png"), green);
    check (written, "synthetic library and user illustrations written (temporary folder)");

    const auto savedSupport = paths::supportFolder();
    const auto savedArt = Illustrations::defaultUserFolder();
    paths::setSupportFolderOverride (base.getChildFile ("Support"));
    paths::setLibraryRootOverride (lib);
    Illustrations::setUserFolderOverride (artFolder);
    {
        SwellKeysProcessor p;
        p.setPlayConfigDetails (0, 2, 48000, 256);
        p.prepareToPlay (48000, 256);
        waitUntil ([&] { return p.getLibrary().hasScanned() && p.getCurrentPresetKey().isNotEmpty(); }, 30000);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* se = dynamic_cast<SwellKeysEditor*> (ed.get());
        check (se != nullptr, "editor created");
        if (se != nullptr)
        {
            se->setSize (SwellKeysEditor::designWidth, SwellKeysEditor::designHeight);
            auto show = [&] (const juce::String& instrumentId)
            {
                p.loadPreset ("inst:" + instrumentId);
                se->refreshNow();
                waitUntil ([&] { return ! se->isBannerFading(); }, 2000);
                return se->getBannerIllustration();
            };
            const auto banner = se->getBannerArea();
            const juce::Point<int> probe (banner.getRight() - banner.getWidth() / 5, banner.getCentreY());   // inside the picture
            auto pixel = [&]
            {
                auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
                return img.getPixelAt (probe.x, probe.y);
            };

            const auto keyA = show (catA + "/Sine A");
            const auto pa = pixel();
            check (keyA == Illustrations::normalise ("Category - " + catA) && pa.getRed() > 90 && pa.getRed() > pa.getGreen() + 50,
                   "instrument without its own image: the category's illustration in the banner", keyA + ", " + describe (pa));
            const auto keyB = show (catA + "/Sine B");
            const auto pb = pixel();
            check (keyB == Illustrations::normalise (catA + " - Sine B") && pb.getGreen() > 70 && pb.getGreen() > pb.getRed() + 40,
                   "instrument with its own image: that image (changing preset updates the banner)", keyB + ", " + describe (pb));
            const auto keyC = show (catB + "/Sine C");
            const auto pc = pixel();
            check (keyC.isEmpty() && std::abs (pc.getRed() - pc.getGreen()) < 20 && pc.getBrightness() < 0.3f,
                   "no image for the instrument or its category: the vector banner, no crash", describe (pc));

            // A short crossfade on change, then the new image alone.
            p.loadPreset ("inst:" + catA + "/Sine A");
            se->refreshNow();
            const bool fading = se->isBannerFading();
            waitUntil ([&] { return ! se->isBannerFading(); }, 2000);
            check (! se->isBannerFading() && se->getBannerIllustration() == keyA, "banner change: crossfade, then settled",
                   fading ? "fade seen" : "editor not on screen: no fade");

            auto& browser = se->getBrowser();
            browser.setView (PresetManager::View::library);
            check (browser.headerIllustration (catA) == keyA && browser.headerIllustration (catB).isEmpty(),
                   "browser: category header thumbnail when the category has an image");

            // A new window size: the banner and the thumbnails are scaled at once (resized), paint only draws them.
            {
                juce::SharedResourcePointer<Illustrations> shared;
                for (const double sz : { 1.2, 0.7 })
                {
                    se->setSize (juce::roundToInt (SwellKeysEditor::designWidth * sz), juce::roundToInt (SwellKeysEditor::designHeight * sz));
                    const int scales = shared->scaleCount(), decodes = shared->decodeCount();
                    auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
                    const auto b = se->getBannerArea();
                    const auto px = img.getPixelAt (juce::roundToInt ((b.getRight() - b.getWidth() / 5) * sz), juce::roundToInt (b.getCentreY() * sz));
                    check (shared->scaleCount() == scales && shared->decodeCount() == decodes && px.getRed() > 90,
                           "window resized to " + juce::String (sz, 1) + "x: banner and thumbnails ready before paint (nothing scaled or decoded in paint)",
                           juce::String (shared->scaleCount() - scales) + " scaled and " + juce::String (shared->decodeCount() - decodes)
                               + " decoded in paint, " + describe (px));
                }
                se->setSize (SwellKeysEditor::designWidth, SwellKeysEditor::designHeight);
            }

            // Layout: the taller banner leaves the FX rack whole; inside it, at every depth, each visible component sits
            // inside its parent and visible siblings never overlap.
            const auto fx = se->getEffectsArea();
            auto& rack = se->getFxRack();
            bool inside = banner.getHeight() > 118 && fx.getY() > banner.getBottom() && fx.getHeight() >= 200 && rack.getBounds() == fx;
            bool overlaps = false;
            int checked = 0;
            std::function<void (juce::Component&)> visit = [&] (juce::Component& parent)
            {
                juce::Array<juce::Component*> shown;
                for (auto* c : parent.getChildren()) if (c->isVisible()) shown.add (c);
                for (int i = 0; i < shown.size(); ++i)
                {
                    ++checked;
                    inside &= parent.getLocalBounds().contains (shown[i]->getBounds());
                    for (int j = i + 1; j < shown.size(); ++j) overlaps |= shown[i]->getBounds().intersects (shown[j]->getBounds());
                    visit (*shown[i]);
                }
            };
            visit (rack);
            check (inside && ! overlaps && checked > 0, "taller banner: FX rack controls inside their parents, none overlapping",
                   "banner " + juce::String (banner.getHeight()) + " px, rack " + juce::String (fx.getHeight()) + " px, "
                       + juce::String (checked) + " components checked");

            // A new image dropped into the user folder shows up without reopening the window.
            writeImage (artFolder.getChildFile ("Category - " + catB + ".png"), blue);
            juce::File (artFolder).setLastModificationTime (juce::Time::getCurrentTime());
            const bool appeared = waitUntil ([&] { return browser.headerIllustration (catB).isNotEmpty(); }, 5000);
            const auto keyC2 = show (catB + "/Sine C");
            check (appeared && keyC2 == Illustrations::normalise ("Category - " + catB), "an image added to the user folder appears in the open editor", keyC2);

            // An instrument image that cannot be decoded (truncated): the category's image stays, and painting does
            // not read the file again.
            {
                juce::SharedResourcePointer<Illustrations> shared;
                const auto good = encode (yellow, yellow, 96, 64);
                const auto broken = artFolder.getChildFile (catB + " - Sine C.png");
                broken.replaceWithData (good.getData(), 48);
                juce::File (artFolder).setLastModificationTime (juce::Time::getCurrentTime());
                const int gen = shared->generation();
                waitUntil ([&] { return shared->generation() != gen && shared->hasFailed (Illustrations::normalise (catB + " - Sine C")); }, 5000);
                waitUntil ([&] { return ! se->isBannerFading(); }, 2000);
                const int decodes = shared->decodeCount();
                for (int i = 0; i < 5; ++i) ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
                se->refreshNow();
                check (se->getBannerIllustration() == keyC2 && shared->decodeCount() == decodes,
                       "an undecodable instrument image: the category's image in the banner, the file not read again at each paint",
                       se->getBannerIllustration() + ", " + juce::String (shared->decodeCount() - decodes) + " decodes in paint");
            }
            p.editorBeingDeleted (ed.get());
        }
        ed.reset();
        check (true, "editor destroyed without crash");
    }
    Illustrations::setUserFolderOverride (savedArt);
    paths::setSupportFolderOverride (savedSupport);
    paths::setLibraryRootOverride ({});
    base.deleteRecursively();
}
}

void runIllustrationTests (const juce::File& libraryRoot, bool quick)
{
    juce::ignoreUnused (quick);
    testNormaliseAndIndex();
    testUserFolder();
    testUndecodable();
    testCacheSizes();
    testEmbedded (libraryRoot);
    testEditor();
}
