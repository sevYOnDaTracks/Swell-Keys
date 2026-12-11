#include "Illustrations.h"
#include "IllustrationData.h"

namespace swellkeys::ui
{
namespace
{
constexpr size_t kExtraDecoded = 4;      // decoded images kept beyond the category images (banner, recent ones)
constexpr size_t kMaxCovers = 48;        // scaled versions kept (sizes x images), least recently used dropped first

juce::SpinLock overrideLock;
juce::File& userFolderOverride()
{
    static juce::File f;
    return f;
}

bool isImageFile (const juce::File& f)
{
    return ! f.isHidden() && ! f.getFileName().startsWithChar ('.')
           && (f.hasFileExtension ("jpg") || f.hasFileExtension ("jpeg") || f.hasFileExtension ("png"));
}

// The file starts like an image JUCE can decode (its first bytes only: a renamed HEIC / WebP / text file is not).
bool looksDecodable (const juce::File& f)
{
    juce::FileInputStream in (f);
    return in.openedOk() && juce::ImageFileFormat::findImageFormatForStream (in) != nullptr;
}

// Latin letters with accents -> the plain lower case letter.
juce::String foldAccent (juce::juce_wchar c)
{
    if (c < 0xC0) return juce::String::charToString (c);
    // Upper case letters the C library may leave alone (it depends on the locale): to their lower case form.
    if (c <= 0xDE && c != 0xD7) c += 0x20;
    else if (((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) && (c % 2) == 0) c += 1;
    else if (((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) && (c % 2) == 1) c += 1;
    else if (c == 0x178) c = 0xFF;
    switch (c)
    {
        case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE4: case 0xE5: case 0x101: case 0x103: case 0x105: return "a";
        case 0xE6: return "ae";
        case 0xE7: case 0x107: case 0x109: case 0x10B: case 0x10D: return "c";
        case 0xE8: case 0xE9: case 0xEA: case 0xEB: case 0x113: case 0x115: case 0x117: case 0x119: case 0x11B: return "e";
        case 0xEC: case 0xED: case 0xEE: case 0xEF: case 0x129: case 0x12B: case 0x12D: case 0x12F: case 0x131: return "i";
        case 0xF0: return "d";
        case 0xF1: case 0x144: case 0x146: case 0x148: return "n";
        case 0xF2: case 0xF3: case 0xF4: case 0xF5: case 0xF6: case 0xF8: case 0x14D: case 0x14F: case 0x151: return "o";
        case 0x153: return "oe";
        case 0xF9: case 0xFA: case 0xFB: case 0xFC: case 0x169: case 0x16B: case 0x16D: case 0x16F: case 0x171: case 0x173: return "u";
        case 0xFD: case 0xFF: return "y";
        case 0xDF: return "ss";
        case 0x15B: case 0x15D: case 0x15F: case 0x161: return "s";
        case 0x17A: case 0x17C: case 0x17E: return "z";
        default: return juce::String::charToString (c);
    }
}

// Decomposed accents (macOS file names are often NFD: "e" + U+0301) are dropped.
bool isCombiningMark (juce::juce_wchar c) { return c >= 0x300 && c <= 0x36F; }
}

//==============================================================================
Illustrations::Illustrations() : Illustrations (embeddedImages(), defaultUserFolder()) {}

Illustrations::Illustrations (std::vector<EmbeddedImage> e, const juce::File& folder)
    : embedded (std::move (e)), userFolder (folder)
{
    buildIndex();
}

juce::File Illustrations::defaultUserFolder()
{
    {
        const juce::SpinLock::ScopedLockType sl (overrideLock);
        if (userFolderOverride() != juce::File()) return userFolderOverride();
    }
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory)
               .getChildFile ("Swell Audio").getChildFile ("Swell Keys").getChildFile ("Illustrations");
}

void Illustrations::setUserFolderOverride (const juce::File& folder)
{
    const juce::SpinLock::ScopedLockType sl (overrideLock);
    userFolderOverride() = folder;
}

std::vector<Illustrations::EmbeddedImage> Illustrations::embeddedImages()
{
    std::vector<EmbeddedImage> list;
    for (int i = 0; i < IllustrationData::namedResourceListSize; ++i)
    {
        const char* resource = IllustrationData::namedResourceList[i];
        int size = 0;
        const char* data = IllustrationData::getNamedResource (resource, size);
        const char* original = IllustrationData::getNamedResourceOriginalFilename (resource);
        if (data != nullptr && size > 0 && original != nullptr)
            list.push_back ({ juce::CharPointer_UTF8 (original), data, (size_t) size });
    }
    return list;
}

juce::String Illustrations::normalise (const juce::String& name)
{
    // Lower case, no accents, '_' as a space, spaces collapsed, " - " around every dash.
    juce::String folded;
    const auto lower = name.toLowerCase();
    for (auto p = lower.getCharPointer(); ! p.isEmpty(); ++p)
    {
        const auto c = *p;
        if (isCombiningMark (c)) continue;
        if (c == '_') { folded << ' '; continue; }
        if (c == 0x2013 || c == 0x2014) { folded << '-'; continue; }   // en / em dash typed by a text editor
        folded << foldAccent (c);
    }
    juce::StringArray parts;
    parts.addTokens (folded, "-", {});
    for (auto& part : parts)
    {
        juce::StringArray words;
        words.addTokens (part, " \t", {});
        words.removeEmptyStrings();
        part = words.joinIntoString (" ");
    }
    return parts.joinIntoString (" - ").trim();
}

void Illustrations::buildIndex()
{
    std::vector<Entry> fresh;
    auto add = [&fresh] (Entry e)
    {
        const auto stem = e.fileName.upToLastOccurrenceOf (".", false, false);
        e.key = normalise (stem);
        if (e.key.isEmpty()) return;
        const int dash = stem.indexOfChar ('-');
        if (dash > 0)
        {
            e.group = stem.substring (0, dash).trim();
            e.subject = stem.substring (dash + 1).trim();
        }
        else e.subject = stem.trim();
        e.isCategory = normalise (e.group) == "category";
        // A user image replaces the embedded one of the same name.
        for (auto& existing : fresh)
            if (existing.key == e.key) { existing = std::move (e); return; }
        fresh.push_back (std::move (e));
    };

    for (auto& img : embedded)
    {
        Entry e;
        e.fileName = img.fileName;
        e.data = img.data;
        e.size = img.size;
        add (std::move (e));
    }

    juce::String signature;
    if (userFolder.isDirectory())
    {
        auto files = userFolder.findChildFiles (juce::File::findFiles, false, "*", juce::File::FollowSymlinks::no);
        files.sort();
        for (auto& f : files)
        {
            if (! isImageFile (f)) continue;
            Entry e;
            e.fileName = f.getFileName();
            e.fromUserFolder = true;
            e.file = f;
            e.modTime = f.getLastModificationTime().toMilliseconds();
            e.fileSize = f.getSize();
            signature << e.fileName << '|' << e.fileSize << '|' << e.modTime << '\n';   // listed either way: no rescan loop
            if (! looksDecodable (f)) continue;   // not a JPEG / PNG inside: the embedded or category image stays in use
            add (std::move (e));
        }
    }

    userSignature = signature;
    index = std::move (fresh);
    size_t categories = 0;
    for (auto& e : index) if (e.isCategory) ++categories;
    maxDecoded = categories + kExtraDecoded;
    clearCaches();
    ++indexGeneration;
}

void Illustrations::rescan() { buildIndex(); }

bool Illustrations::rescanIfChanged()
{
    juce::String signature;
    if (userFolder.isDirectory())
    {
        auto files = userFolder.findChildFiles (juce::File::findFiles, false, "*", juce::File::FollowSymlinks::no);
        files.sort();
        for (auto& f : files)
            if (isImageFile (f))
                signature << f.getFileName() << '|' << f.getSize() << '|' << f.getLastModificationTime().toMilliseconds() << '\n';
    }
    if (signature == userSignature) return false;
    buildIndex();
    return true;
}

void Illustrations::clearCaches()
{
    decoded.clear();
    covers.clear();
    coverTotalBytes = 0;
    failed.clear();
    verified.clear();
}

const Illustrations::Entry* Illustrations::entry (const juce::String& key) const
{
    for (auto& e : index) if (e.key == key) return &e;
    return nullptr;
}

juce::String Illustrations::lookup (const juce::String& name) const
{
    const auto key = normalise (name);
    return key.isNotEmpty() && entry (key) != nullptr && failed.count (key) == 0 ? key : juce::String();
}

juce::String Illustrations::findCategory (const juce::String& categoryFolder, const juce::String& categoryDisplay) const
{
    for (auto& cat : { categoryFolder, categoryDisplay })
        if (cat.trim().isNotEmpty())
            if (auto k = lookup ("Category - " + cat); k.isNotEmpty()) return k;
    return {};
}

juce::String Illustrations::find (const Subject& s) const
{
    if (s.presetIllustration.trim().isNotEmpty())
    {
        // The preset's own illustration: a file name ("rhodes.png") or a name ("Keys - Classic Rhodes").
        const auto name = s.presetIllustration.trim().replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false);
        const bool hasImageExtension = name.endsWithIgnoreCase (".jpg") || name.endsWithIgnoreCase (".jpeg") || name.endsWithIgnoreCase (".png");
        if (auto k = lookup (hasImageExtension ? name.upToLastOccurrenceOf (".", false, false) : name); k.isNotEmpty()) return k;
    }
    for (auto& cat : { s.categoryFolder, s.categoryDisplay })
    {
        if (cat.trim().isEmpty()) continue;
        for (auto& inst : { s.instrumentName, s.instrumentFolder })
            if (inst.trim().isNotEmpty())
                if (auto k = lookup (cat + " - " + inst); k.isNotEmpty()) return k;
    }
    return findCategory (s.categoryFolder, s.categoryDisplay);
}

bool Illustrations::usable (const juce::String& key)
{
    if (failed.count (key) > 0 || entry (key) == nullptr) return false;
    return verified.count (key) > 0 || getImage (key).isValid();
}

juce::String Illustrations::resolve (const Subject& s)
{
    // Each failed candidate is excluded from the next find(): at most one pass per indexed image.
    for (size_t attempt = 0; attempt <= index.size(); ++attempt)
    {
        const auto k = find (s);
        if (k.isEmpty() || usable (k)) return k;
    }
    return {};
}

juce::String Illustrations::resolveCategory (const juce::String& categoryFolder, const juce::String& categoryDisplay)
{
    for (size_t attempt = 0; attempt <= index.size(); ++attempt)
    {
        const auto k = findCategory (categoryFolder, categoryDisplay);
        if (k.isEmpty() || usable (k)) return k;
    }
    return {};
}

juce::Image Illustrations::getImage (const juce::String& key)
{
    for (size_t i = 0; i < decoded.size(); ++i)
        if (decoded[i].first == key)
        {
            auto img = decoded[i].second;
            if (i + 1 < decoded.size()) { auto item = decoded[i]; decoded.erase (decoded.begin() + (long) i); decoded.push_back (item); }
            return img;
        }

    if (failed.count (key) > 0) return {};   // known not to decode: nothing read again (paint asks 30 times a second)
    auto* e = [this, &key]() -> Entry* { for (auto& x : index) if (x.key == key) return &x; return nullptr; }();
    if (e == nullptr) return {};
    ++decodes;
    juce::Image img = e->fromUserFolder ? juce::ImageFileFormat::loadFrom (e->file)
                                        : juce::ImageFileFormat::loadFrom (e->data, e->size);
    if (! img.isValid() && e->fromUserFolder)
    {
        // A user file that replaced an embedded image but cannot be decoded: the embedded one comes back.
        for (auto& emb : embedded)
            if (normalise (emb.fileName.upToLastOccurrenceOf (".", false, false)) == key)
            {
                e->fromUserFolder = false;
                e->file = juce::File();
                e->fileName = emb.fileName;
                e->data = emb.data;
                e->size = emb.size;
                e->modTime = e->fileSize = 0;
                ++decodes;
                img = juce::ImageFileFormat::loadFrom (e->data, e->size);
                break;
            }
    }
    if (! img.isValid())
    {
        failed.insert (key);
        return {};
    }
    if (img.getWidth() > maxDecodedSide || img.getHeight() > maxDecodedSide)
    {
        const double k = juce::jmin ((double) maxDecodedSide / img.getWidth(), (double) maxDecodedSide / img.getHeight());
        img = img.rescaled (juce::jmax (1, juce::roundToInt (img.getWidth() * k)), juce::jmax (1, juce::roundToInt (img.getHeight() * k)),
                            juce::Graphics::highResamplingQuality);
    }
    verified.insert (key);
    decoded.emplace_back (key, img);
    while (decoded.size() > maxDecoded) decoded.erase (decoded.begin());
    return img;
}

juce::String Illustrations::coverKey (const juce::String& key, int w, int h, float fx, float fy, float zoom)
{
    return key + "@" + juce::String (w) + "x" + juce::String (h) + "@" + juce::String (fx, 3) + "," + juce::String (fy, 3) + "@" + juce::String (zoom, 3);
}

bool Illustrations::hasCover (const juce::String& key, int w, int h, float fx, float fy, float zoom) const
{
    return covers.count (coverKey (key, w, h, fx, fy, zoom)) > 0;
}

juce::Image Illustrations::getCover (const juce::String& key, int w, int h, float fx, float fy, float zoom)
{
    if (key.isEmpty() || w <= 0 || h <= 0) return {};
    const auto ck = coverKey (key, w, h, fx, fy, zoom);
    if (auto it = covers.find (ck); it != covers.end())
    {
        it->second.lastUse = ++coverClock;
        return it->second.image;
    }

    auto src = getImage (key);
    if (! src.isValid()) return {};

    // Crop to the target's aspect ratio around the focus point, then reduce in steps of at most 2x (each step
    // averages its pixels: no aliasing on the fine details of the keys, unlike one large bilinear jump).
    const double targetAspect = (double) w / h;
    juce::Rectangle<int> crop = src.getBounds();
    if ((double) src.getWidth() / src.getHeight() > targetAspect)
    {
        const int cw = juce::jmax (1, juce::roundToInt (src.getHeight() * targetAspect));
        const int cx = juce::jlimit (0, src.getWidth() - cw, juce::roundToInt ((double) fx * src.getWidth() - cw * 0.5));
        crop = { cx, 0, cw, src.getHeight() };
    }
    else
    {
        const int ch = juce::jmax (1, juce::roundToInt (src.getWidth() / targetAspect));
        const int cy = juce::jlimit (0, src.getHeight() - ch, juce::roundToInt ((double) fy * src.getHeight() - ch * 0.5));
        crop = { 0, cy, src.getWidth(), ch };
    }
    if (zoom > 1.0f)
    {
        const int zw = juce::jmax (1, juce::roundToInt ((float) crop.getWidth() / zoom)), zh = juce::jmax (1, juce::roundToInt ((float) crop.getHeight() / zoom));
        const int zx = juce::jlimit (crop.getX(), crop.getRight() - zw, juce::roundToInt ((double) fx * src.getWidth() - zw * 0.5));
        const int zy = juce::jlimit (crop.getY(), crop.getBottom() - zh, juce::roundToInt ((double) fy * src.getHeight() - zh * 0.5));
        crop = { zx, zy, zw, zh };
    }
    auto img = src.getClippedImage (crop).createCopy();
    while (img.getWidth() > w * 2 && img.getHeight() > h * 2)
        img = img.rescaled (img.getWidth() / 2, img.getHeight() / 2, juce::Graphics::highResamplingQuality);
    if (img.getWidth() != w || img.getHeight() != h)
        img = img.rescaled (w, h, juce::Graphics::highResamplingQuality);
    ++scales;

    // Least recently used out first (the sizes passed through during a resize), never the whole cache at once.
    const size_t bytes = (size_t) img.getWidth() * (size_t) img.getHeight() * 4;
    while (! covers.empty() && (covers.size() >= kMaxCovers || coverTotalBytes + bytes > maxCoverBytes))
    {
        auto oldest = covers.begin();
        for (auto it = covers.begin(); it != covers.end(); ++it)
            if (it->second.lastUse < oldest->second.lastUse) oldest = it;
        coverTotalBytes -= oldest->second.bytes;
        covers.erase (oldest);
    }
    covers[ck] = { img, ++coverClock, bytes };
    coverTotalBytes += bytes;
    return img;
}
}
