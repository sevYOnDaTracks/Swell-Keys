#pragma once
#include <juce_graphics/juce_graphics.h>
#include <map>
#include <vector>

namespace swellkeys::ui
{
// The instrument artwork (Resources/Illustrations, embedded in the plug-in) plus the user's own images.
//
// Images are found by their file name, never by a list in the code:
//   "Category - <category folder>.jpg"                    image of a whole category ("Category - Piano.jpg")
//   "<category folder> - <instrument name>.jpg"           image of one instrument ("Keys - Classic Rhodes.jpg")
// Names are compared without case, accents or extra spaces ("keys -  classic rhodes.PNG" matches too).
// The user folder (~/Music/Swell Audio/Swell Keys/Illustrations, jpg / jpeg / png, same names) adds images or
// replaces embedded ones, without a rebuild; it is re-listed when its contents change (rescanIfChanged).
//
// Decoding is lazy (first use), decoded images and their scaled / cropped versions are cached, so paint() only draws
// a ready image. Message thread only (one instance per process through juce::SharedResourcePointer, or a private
// instance in the tests).
class Illustrations
{
public:
    struct EmbeddedImage
    {
        juce::String fileName;          // original file name, e.g. "Category - Keys.jpg"
        const void* data = nullptr;
        size_t size = 0;
    };

    // One indexed image, as parsed from its file name.
    struct Entry
    {
        juce::String key;               // normalised name (lookup key), e.g. "keys - classic rhodes"
        juce::String fileName;          // as found
        juce::String group, subject;    // "Keys" / "Classic Rhodes", or "Category" / "Piano"; group empty without " - "
        bool isCategory = false;        // group is "Category"
        bool fromUserFolder = false;
        juce::File file;                // user folder images
        const void* data = nullptr;     // embedded images
        size_t size = 0;
        juce::int64 modTime = 0, fileSize = 0;
    };

    // What a preset shows, in priority order: its own illustration (preset field), the instrument's image (display
    // name, then folder name), the category's image (folder name, then display name). Empty fields are skipped.
    struct Subject
    {
        juce::String presetIllustration;
        juce::String categoryFolder, categoryDisplay;
        juce::String instrumentName, instrumentFolder;
    };

    Illustrations();   // the embedded images + userFolder()
    Illustrations (std::vector<EmbeddedImage> embedded, const juce::File& userFolder);   // tests

    // ~/Music/Swell Audio/Swell Keys/Illustrations, or the override (tests: never the real folder).
    static juce::File defaultUserFolder();
    static void setUserFolderOverride (const juce::File&);   // empty = default; used by instances created afterwards
    static std::vector<EmbeddedImage> embeddedImages();      // every image compiled into the plug-in
    juce::File getUserFolder() const { return userFolder; }

    void rescan();               // re-lists the user folder now
    bool rescanIfChanged();      // re-lists it when the folder or one of its images changed; true if the index changed
    int generation() const noexcept { return indexGeneration; }   // changes whenever the index changes

    static juce::String normalise (const juce::String& name);
    const std::vector<Entry>& entries() const noexcept { return index; }
    const Entry* entry (const juce::String& key) const;
    juce::String find (const Subject&) const;                         // key of the image to show, "" = none
    juce::String findCategory (const juce::String& categoryFolder, const juce::String& categoryDisplay = {}) const;

    // Decoded image (invalid when the key is unknown or the file cannot be decoded).
    juce::Image getImage (const juce::String& key);
    // 'w' x 'h' pixels: the image scaled to cover the size, cropped around (focusX, focusY) (0..1 of the image);
    // 'zoom' > 1 crops closer around the focus (thumbnails).
    juce::Image getCover (const juce::String& key, int w, int h, float focusX = 0.5f, float focusY = 0.5f, float zoom = 1.0f);
    bool hasCover (const juce::String& key, int w, int h, float focusX = 0.5f, float focusY = 0.5f, float zoom = 1.0f) const;

    int decodeCount() const noexcept { return decodes; }    // tests: images decoded since construction
    int scaleCount() const noexcept { return scales; }      // tests: scaled versions made since construction

private:
    void buildIndex();
    void clearCaches();
    static juce::String coverKey (const juce::String& key, int w, int h, float fx, float fy, float zoom);
    juce::String lookup (const juce::String& name) const;

    std::vector<EmbeddedImage> embedded;
    juce::File userFolder;
    std::vector<Entry> index;
    juce::String userSignature;     // file names, sizes and dates of the user folder at the last scan
    int indexGeneration = 0, decodes = 0, scales = 0;

    // Decoded images: a few at most (they are only needed to make scaled versions).
    std::vector<std::pair<juce::String, juce::Image>> decoded;
    std::map<juce::String, juce::Image> covers;

    JUCE_DECLARE_NON_COPYABLE (Illustrations)
};
}
