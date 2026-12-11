// Presets work package: .skpreset format, UserData.json, PresetManager (list, search, user presets).
// Synthetic tests build their own library model and files in a temporary folder; nothing outside it is written
// (deleted presets are deleted directly: the tests cannot empty the user's trash. SWELL_KEYS_TEST_TRASH=1 also checks
// the real trash once, leaving one small "Delete Me" preset in it).
#include "Library/PresetManager/PresetManager.h"
#include "Library/LibraryScanner/LibraryScanner.h"
#include "Utilities/AppPaths.h"
#include "TestCommon.h"
#include <thread>

using namespace swellkeys;

namespace
{
struct ChangeCounter : juce::ChangeListener
{
    explicit ChangeCounter (juce::ChangeBroadcaster& b) : source (b) { source.addChangeListener (this); }
    ~ChangeCounter() override { source.removeChangeListener (this); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override { ++count; }
    // True when at least one change message arrived since the last call.
    bool fired() { pumpMessages (20); const bool f = count > 0; count = 0; return f; }
    juce::ChangeBroadcaster& source;
    int count = 0;
};

juce::File makeTempFolder (const juce::String& name)
{
    auto f = juce::File::getSpecialLocation (juce::File::tempDirectory)
                 .getChildFile ("swellkeys-" + name + "-" + juce::String::toHexString (juce::Random().nextInt64()));
    f.deleteRecursively();
    f.createDirectory();
    return f;
}

juce::var parseFile (const juce::File& f) { return juce::JSON::parse (f.loadFileAsString()); }

bool sameTags (const juce::StringArray& a, const juce::StringArray& b) { return a.joinIntoString ("|") == b.joinIntoString ("|"); }

int countTempFiles (const juce::File& folder)
{
    int n = 0;
    for (auto& f : folder.findChildFiles (juce::File::findFiles, true, "*", juce::File::FollowSymlinks::no))
        n += f.getFileName().endsWith (".tmp");
    return n;
}

juce::String keysOf (const std::vector<const PresetInfo*>& list)
{
    juce::StringArray s;
    for (auto* p : list) s.add (p->name);
    return s.joinIntoString (", ");
}

PresetData fullPreset()
{
    PresetData p;
    p.id = "3f2a9c4e-1111-2222-3333-444455556666";
    p.name = juce::String::fromUTF8 ("Piano \xc3\x89lectrique \xf0\x9f\x8e\xb9 \"doux\"");
    p.author = juce::String::fromUTF8 ("Se\xcc\x81vy");
    p.category = "Keys";
    p.description = "Line 1\nLine 2 \\ / \t tab";
    p.illustration = "rhodes.png";
    p.tags = { "soft", "ballad" };
    p.instrumentId = "+My Bank/Keys/Classic Rhodes";
    p.instrumentFolder = "Keys/Classic Rhodes";
    p.mapping.push_back ({ "Keys/Classic Rhodes/C5.wav", 60, 100, 2, false });
    p.mapping.push_back ({ "Keys/Classic Rhodes/rel C5.wav", 60, -1, -1, true });
    p.parameters["attack"] = 0.004f;
    p.parameters["release"] = 0.6f;
    p.parameters["gain"] = -12.5f;
    p.parameters["big"] = 123456.789f;
    p.parameters["nan"] = std::numeric_limits<float>::quiet_NaN();
    p.parameters["inf"] = std::numeric_limits<float>::infinity();
    p.createdAt = juce::Time (2026, 2, 3, 10, 20, 30, 456);
    p.modifiedAt = juce::Time (2026, 11, 30, 23, 59, 58, 7);
    p.generator = "Swell Keys 0.1.9";
    auto* fx = new juce::DynamicObject();
    fx->setProperty ("reverb", 0.25);
    fx->setProperty ("chain", juce::Array<juce::var> { "a", 2, true });
    p.unknownSections.set ("effects", juce::var (fx));
    return p;
}

//==============================================================================
void testPresetFormat (const juce::File& tmp)
{
    section ("Presets: .skpreset round trip, migration, newer versions");
    const auto file = tmp.getChildFile ("Format").getChildFile ("Deep").getChildFile ("Round trip.skpreset");
    const auto in = fullPreset();
    check (presetio::write (file, in), "write creates the missing folders and the file");
    check (countTempFiles (tmp.getChildFile ("Format")) == 0, "no temporary file left after an atomic write");

    const auto raw = parseFile (file);
    check (raw["format"].toString() == presetio::kFormatTag && (int) raw["formatVersion"] == PresetData::kFormatVersion,
           "format tag and formatVersion written");
    check (raw["createdAt"].toString().contains ("2026-03-03T") && raw["modifiedAt"].toString().contains ("T"), "dates written as ISO-8601",
           raw["createdAt"].toString());
    check (file.loadFileAsString().contains ("0.004") && ! file.loadFileAsString().contains ("0.00400000"),
           "parameters written with the shortest exact decimals");
    check (! raw["parameters"].hasProperty ("nan") && ! raw["parameters"].hasProperty ("inf"), "NaN / infinite parameters are not written");

    PresetData out;
    juce::String err;
    const bool ok = presetio::read (file, out, err);
    check (ok, "read back", err);
    check (out.id == in.id && out.name == in.name && out.author == in.author && out.category == in.category
               && out.description == in.description && out.illustration == in.illustration,
           "text fields survive (unicode, quotes, new lines)", out.name);
    check (sameTags (out.tags, in.tags), "tags survive");
    check (out.instrumentId == in.instrumentId && out.instrumentFolder == in.instrumentFolder, "instrument id and folder survive");
    bool mappingOk = out.mapping.size() == 2;
    for (size_t i = 0; mappingOk && i < 2; ++i)
        mappingOk = out.mapping[i].path == in.mapping[i].path && out.mapping[i].root == in.mapping[i].root
                    && out.mapping[i].velocity == in.mapping[i].velocity && out.mapping[i].roundRobin == in.mapping[i].roundRobin
                    && out.mapping[i].release == in.mapping[i].release;
    check (mappingOk, "sample mapping snapshot survives");
    bool paramsOk = out.parameters.size() == 4;
    for (auto& [k, v] : out.parameters) paramsOk = paramsOk && juce::exactlyEqual (in.parameters.at (k), v);
    check (paramsOk, "finite parameters survive bit for bit", juce::String ((int) out.parameters.size()) + " parameters");
    check (out.createdAt.toMilliseconds() == in.createdAt.toMilliseconds() && out.modifiedAt.toMilliseconds() == in.modifiedAt.toMilliseconds(),
           "dates survive to the millisecond");
    check (out.generator == in.generator && out.formatVersion == PresetData::kFormatVersion, "generator and version survive");
    check (out.unknownSections.contains ("effects")
               && juce::JSON::toString (out.unknownSections["effects"]) == juce::JSON::toString (in.unknownSections["effects"]),
           "unknown section read verbatim");

    // Re-save: the unknown section goes back as it was.
    const auto again = tmp.getChildFile ("Format").getChildFile ("Again.skpreset");
    presetio::write (again, out);
    check (juce::JSON::toString (parseFile (again)["effects"]) == juce::JSON::toString (in.unknownSections["effects"]),
           "unknown section written back verbatim");
    PresetData clash = out;
    clash.unknownSections.set ("name", "hijack");
    check (presetio::toVar (clash)["name"].toString() == out.name, "an 'unknown' section can never replace a known field");

    PresetData empty;
    empty.generator = {};
    check (presetio::toVar (empty)["generator"].toString() == juce::String ("Swell Keys ") + SWELL_KEYS_VERSION,
           "generator always written (current version when empty)");

    auto parse = [] (const juce::String& json, PresetData& p, juce::String& e) { return presetio::fromVar (juce::JSON::parse (json), p, e); };
    PresetData m;
    check (parse (R"({"format":"swellkeys.preset","name":"Old"})", m, err) && m.formatVersion == 1 && m.name == "Old",
           "formatVersion missing -> migrated as version 1");
    check (parse (R"({"format":"swellkeys.preset","formatVersion":0})", m, err) && m.formatVersion == 1, "formatVersion 0 -> version 1");
    check (parse (R"({"format":"swellkeys.preset","formatVersion":-3})", m, err) && m.formatVersion == 1, "negative formatVersion -> version 1");
    check (parse (R"({"format":"swellkeys.preset","formatVersion":"2"})", m, err) && m.formatVersion == 1, "non-numeric formatVersion -> version 1");

    const bool future = parse (R"({"format":"swellkeys.preset","formatVersion":7,"name":"Future","tags":["x"],
        "parameters":{"attack":0.1,"newParam":3},"modulation":{"lfo":[1,2,3]},"reverse":true})", m, err);
    check (future && m.formatVersion == 7 && m.name == "Future" && m.parameters.size() == 2, "newer version: known fields read, version kept",
           juce::String (m.formatVersion));
    check (m.unknownSections.size() == 2 && m.unknownSections.contains ("modulation") && m.unknownSections.contains ("reverse"),
           "newer version: unknown sections kept");
    check ((int) presetio::toVar (m)["formatVersion"] == PresetData::kFormatVersion && presetio::toVar (m)["reverse"].isBool(),
           "a newer preset written by this version says formatVersion 1 and keeps the sections");

    check (parse (R"({"format":"swellkeys.preset","tags":[" soft ","Soft","",3,"ballad"],
        "parameters":{"a":"x","b":true,"c":1e300,"d":2},"mapping":[{"path":""},{"root":60},5,{"path":"x.wav","root":"60"}],
        "instrument":"Keys/Wurli"})", m, err), "lenient read of odd values");
    check (sameTags (m.tags, { "soft", "ballad" }), "tags trimmed, unique ignoring case, non-strings dropped", m.tags.joinIntoString ("|"));
    check (m.parameters.size() == 1 && juce::exactlyEqual (m.parameters["d"], 2.0f), "only finite numeric parameters kept (1e300 overflows a float)");
    check (m.mapping.size() == 1 && m.mapping[0].root == -1, "mapping entries without a path dropped, bad numbers -> -1");
    check (m.instrumentId == "Keys/Wurli", "instrument given as a plain string is accepted as its id");

    struct Bad { const char* json; const char* what; };
    for (auto& b : { Bad { "[1,2,3]", "array" }, Bad { "42", "number" }, Bad { "\"text\"", "string" },
                     Bad { R"({"format":"other.preset","name":"x"})", "wrong format tag" }, Bad { R"({"name":"x"})", "missing format tag" },
                     Bad { R"({"format":3})", "non-string format tag" } })
    {
        juce::String e;
        PresetData sentinel; sentinel.name = "untouched";
        const bool accepted = parse (b.json, sentinel, e);
        check (! accepted && e.isNotEmpty() && sentinel.name == "untouched", juce::String ("rejected with a clear error: ") + b.what, e);
    }

    auto badFile = [&] (const juce::String& name, const juce::MemoryBlock& content, const juce::String& what)
    {
        const auto f = tmp.getChildFile ("Bad").getChildFile (name);
        f.getParentDirectory().createDirectory();
        f.deleteFile();
        if (content.isEmpty()) f.create();   // replaceWithData() deletes the file when there is nothing to write
        else                   f.replaceWithData (content.getData(), content.getSize());
        check (f.existsAsFile() && f.getSize() == (juce::int64) content.getSize(), "test file written: " + name);
        juce::String e;
        PresetData p;
        const bool accepted = presetio::read (f, p, e);
        check (! accepted && e.isNotEmpty(), "unreadable file rejected: " + what, e.substring (0, 90));
    };
    const auto good = file.loadFileAsString();
    juce::MemoryBlock truncated (good.toRawUTF8(), good.getNumBytesAsUTF8() / 2);
    badFile ("Truncated.skpreset", truncated, "truncated JSON");
    badFile ("Text.skpreset", juce::MemoryBlock ("hello, I am not JSON", 20), "plain text");
    badFile ("Empty.skpreset", {}, "empty file");
    juce::MemoryBlock garbage (4096);
    for (size_t i = 0; i < garbage.getSize(); ++i) garbage[i] = (char) juce::Random (42 + (int) i).nextInt (256);
    badFile ("Garbage.skpreset", garbage, "binary garbage");
    juce::MemoryBlock huge (9 * 1024 * 1024, true);
    badFile ("Huge.skpreset", huge, "9 MB file");
    juce::String e;
    PresetData p;
    check (! presetio::read (tmp.getChildFile ("Nope.skpreset"), p, e) && e.contains ("not found"), "missing file rejected", e);

    // A write that cannot happen: the parent "folder" is a file.
    const auto blocker = tmp.getChildFile ("Blocker");
    blocker.replaceWithText ("x");
    check (! presetio::write (blocker.getChildFile ("x.skpreset"), in), "write into an impossible folder fails cleanly");
    check (! presetio::writeAtomically (tmp.getChildFile ("Bad"), "x") && tmp.getChildFile ("Bad").isDirectory()
               && countTempFiles (tmp) == 0, "replacing a folder fails, the folder stays and the temporary file is removed");
}

void testSafeFileName (const juce::File& tmp)
{
    section ("Presets: file names valid on macOS and Windows");
    struct Case { juce::String in, expected; };
    const juce::String emoji = juce::String::fromUTF8 ("\xf0\x9f\x8e\xb9");
    for (auto& c : { Case { "Soft Rhodes", "Soft Rhodes" }, Case { "a/b\\c:d*e?f\"g<h>i|j", "abcdefghij" },
                     Case { "  ..Hello.. ", "Hello" }, Case { "", "Preset" }, Case { "...", "Preset" }, Case { " / : ", "Preset" },
                     Case { "CON", "CON_" }, Case { "com1", "com1_" }, Case { "nul.txt", "nul_.txt" }, Case { "Lpt9 ", "Lpt9_" },
                     Case { "CONSOLE", "CONSOLE" }, Case { "a\tb\nc\x7f" "d", "abcd" },
                     Case { juce::String::fromUTF8 ("Piano \xc3\x89lectrique ") + emoji, juce::String::fromUTF8 ("Piano \xc3\x89lectrique ") + emoji } })
        check (presetio::safeFileName (c.in) == c.expected, "safeFileName(\"" + c.in.replace ("\n", "\\n").replace ("\t", "\\t") + "\")",
               presetio::safeFileName (c.in));

    const auto longName = presetio::safeFileName (juce::String::repeatedString ("x", 300));
    check (longName.length() == 100, "long names cut to 100 characters", juce::String (longName.length()));
    const auto emojis = presetio::safeFileName (juce::String::repeatedString (emoji, 150));
    check (emojis.getNumBytesAsUTF8() <= 200 && emojis.length() == 50 && juce::String::fromUTF8 (emojis.toRawUTF8()) == emojis,
           "4-byte characters cut on character boundaries (<= 200 bytes)", juce::String ((int) emojis.getNumBytesAsUTF8()) + " bytes");
    const auto trailing = presetio::safeFileName (juce::String::repeatedString ("a", 99) + " bbbb");
    check (trailing == juce::String::repeatedString ("a", 99), "no trailing space left by the cut");

    bool allCreatable = true;
    for (auto& name : { longName, emojis, trailing, presetio::safeFileName ("CON"), presetio::safeFileName ("a/b") })
    {
        const auto f = tmp.getChildFile ("Names").getChildFile (name + " 99" + presetio::kExtension);
        allCreatable = allCreatable && presetio::write (f, PresetData()) && f.existsAsFile();
    }
    check (allCreatable, "every safe name can be created on disk (with \" 99.skpreset\")");
}

//==============================================================================
void testUserData (const juce::File& tmp)
{
    section ("Presets: UserData.json (favourites, recents, tags)");
    check (UserData().getFile() == paths::supportFolder().getChildFile ("UserData.json"), "default file in the support folder");

    const auto file = tmp.getChildFile ("UD").getChildFile ("UserData.json");
    {
        UserData missing (file);
        check (missing.favourites().isEmpty() && missing.recents().isEmpty() && ! file.exists(), "missing file: empty, nothing written");
    }
    {
        UserData d (file);
        d.setFavourite ("inst:Keys/A", true);
        d.setFavourite ("inst:Keys/B", true);
        d.setFavourite ("inst:Keys/A", true);
        d.setFavourite ("inst:Keys/B", false);
        d.setFavourite ("", true);
        check (d.favourites() == juce::StringArray { "inst:Keys/A" }, "favourites: add, no duplicate, remove, empty key ignored");
        for (int i = 0; i < 40; ++i) d.pushRecent ("k" + juce::String (i));
        d.pushRecent ("k35");
        auto r = d.recents();
        check (r.size() == UserData::kMaxRecents && r[0] == "k35" && r[1] == "k39" && r[2] == "k38" && ! r.contains ("k9"),
               "recents: most recent first, unique, capped at 30", r[0] + ", " + r[1] + " ... " + r[r.size() - 1]);
        d.setTags ("user:x", { " soft ", "Soft", "", "  ", "ballad", "BALLAD" });
        check (sameTags (d.tagsFor ("user:x"), { "soft", "ballad" }), "tags trimmed, unique ignoring case, empty removed",
               d.tagsFor ("user:x").joinIntoString ("|"));
        d.setTags ("user:y", { "a" });
        d.setTags ("user:y", { " ", "" });
        check (d.tagsFor ("user:y").isEmpty() && ! parseFile (file)["tags"].hasProperty ("user:y"), "setting no tag removes the entry");
    }
    {
        UserData d (file);
        check (d.isFavourite ("inst:Keys/A") && d.recents()[0] == "k35" && d.tagsFor ("user:x").size() == 2, "persisted: a new object reads it all");
        check ((int) parseFile (file)["formatVersion"] == UserData::kFormatVersion, "formatVersion written");
        d.setFavourite ("user:old", true);
        d.pushRecent ("user:old");
        d.setTags ("user:old", { "mine" });
        d.renameKey ("user:old", "user:new");
        check (d.isFavourite ("user:new") && ! d.isFavourite ("user:old") && d.recents()[0] == "user:new" && ! d.recents().contains ("user:old")
                   && d.tagsFor ("user:new") == juce::StringArray { "mine" } && d.tagsFor ("user:old").isEmpty(),
               "renameKey moves favourite, recent (same place) and tags");
        d.forgetKey ("user:new");
        check (! d.isFavourite ("user:new") && ! d.recents().contains ("user:new") && d.tagsFor ("user:new").isEmpty(), "forgetKey removes everything");
    }
    {
        // Two instances (two hosts) on one file: each change re-reads first, so nothing is lost.
        const auto shared = tmp.getChildFile ("UD").getChildFile ("Shared.json");
        UserData a (shared), b (shared);
        a.setFavourite ("fa", true);
        b.setFavourite ("fb", true);
        a.pushRecent ("ra");
        b.pushRecent ("rb");
        a.setTags ("t", { "from a" });
        b.setTags ("u", { "from b" });
        a.setFavourite ("fa2", true);
        UserData c (shared);
        check (c.isFavourite ("fa") && c.isFavourite ("fb") && c.isFavourite ("fa2") && c.recents() == juce::StringArray { "rb", "ra" }
                   && c.tagsFor ("t").size() == 1 && c.tagsFor ("u").size() == 1,
               "two UserData on one file never lose each other's changes");
        a.reload();   // a's cached view is stale until it reloads or changes something
        check (a.isFavourite ("fb") && a.tagsFor ("u").size() == 1, "reload() sees the other instance's changes");

        // Threads, each with its own object (several plug-in instances in one host).
        const auto threaded = tmp.getChildFile ("UD").getChildFile ("Threads.json");
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t)
            threads.emplace_back ([threaded, t]
            {
                UserData own (threaded);
                for (int i = 0; i < 25; ++i) own.setFavourite ("t" + juce::String (t) + "-" + juce::String (i), true);
            });
        for (auto& th : threads) th.join();
        check (UserData (threaded).favourites().size() == 100, "4 threads x 25 favourites on one file: all 100 kept",
               juce::String (UserData (threaded).favourites().size()));
    }
    {
        const auto corrupt = tmp.getChildFile ("UD").getChildFile ("Corrupt.json");
        corrupt.replaceWithText ("{ \"favourites\": [ \"a\", ");
        UserData d (corrupt);
        check (d.favourites().isEmpty() && corrupt.loadFileAsString().startsWith ("{ \"favourites\""), "corrupt file: starts empty, file left untouched");
        d.reload();
        check (corrupt.loadFileAsString().startsWith ("{ \"favourites\": [ \"a\", "), "reading never rewrites a corrupt file");
        d.setFavourite ("x", true);
        check (parseFile (corrupt).isObject() && UserData (corrupt).isFavourite ("x"), "next change saves a valid file");
        check (corrupt.getSiblingFile ("Corrupt.json.corrupt").loadFileAsString().startsWith ("{ \"favourites\": [ \"a\", "),
               "the unreadable content is kept aside (.corrupt)");
        const auto notObject = tmp.getChildFile ("UD").getChildFile ("Array.json");
        notObject.replaceWithText ("[1,2,3]");
        check (UserData (notObject).favourites().isEmpty(), "valid JSON that is not an object: empty");
    }
    {
        const auto future = tmp.getChildFile ("UD").getChildFile ("Future.json");
        future.replaceWithText (R"({"formatVersion":5,"favourites":["a","a",3,""],"recents":["r"],"tags":{"k":["x"," X "],"e":[]},"cloudSync":{"on":true}})");
        UserData d (future);
        check (d.favourites() == juce::StringArray { "a" } && d.recents() == juce::StringArray { "r" } && d.tagsFor ("k") == juce::StringArray { "x" },
               "newer UserData: known fields read and cleaned");
        d.setFavourite ("b", true);
        check ((bool) parseFile (future)["cloudSync"]["on"], "newer UserData: unknown keys written back");
    }
}

//==============================================================================
struct SyntheticLibrary
{
    juce::File folder, bank;
    std::shared_ptr<LibraryModel> model;
};

InstrumentEntry instrument (const juce::String& id, const juce::String& display, const juce::String& catFolder,
                            const juce::String& catDisplay, int rootIndex, const juce::File& root, juce::StringArray tags = {})
{
    InstrumentEntry e;
    e.id = id;
    e.folderName = id.fromLastOccurrenceOf ("/", false, false);
    e.displayName = display;
    e.categoryFolder = catFolder;
    e.categoryDisplay = catDisplay;
    e.tags = tags;
    e.description = display + " description";
    e.rootIndex = rootIndex;
    e.libraryRoot = root;
    const auto folder = id.startsWithChar ('+') ? id.fromFirstOccurrenceOf ("/", false, false) : id;   // without "+Label/"
    for (int n : { 48, 60, 72 })
    {
        SampleEntry s;
        s.relativePath = folder + "/" + juce::String (n) + ".wav";
        s.rootNote = n;
        e.samples.push_back (s);
    }
    return e;
}

SyntheticLibrary makeLibrary (const juce::File& tmp)
{
    SyntheticLibrary lib;
    lib.folder = tmp.getChildFile ("Library");
    lib.bank = tmp.getChildFile ("Bank");
    auto m = std::make_shared<LibraryModel>();
    m->root = lib.folder;
    m->roots.push_back ({ lib.folder, "", true });
    m->roots.push_back ({ lib.bank, "My Bank", true });

    const auto e = juce::String::fromUTF8 ("\xc3\x89");
    m->instruments.push_back (instrument ("Keys/Classic Rhodes", "Classic Rhodes", "Keys", "Keys", 0, lib.folder, { "soft", "electric" }));
    m->instruments.push_back (instrument ("Keys/Wurli", "Wurli " + e + "lectrique", "Keys", "Keys", 0, lib.folder, { "electric" }));
    m->instruments.push_back (instrument ("Piano/Piano 10", "Piano 10", "Piano", "Piano", 0, lib.folder));
    m->instruments.push_back (instrument ("Piano/Piano 2", "Piano 2", "Piano", "Piano", 0, lib.folder));
    m->instruments.push_back (instrument ("Percusive/Marimba", "Marimba", "Percusive", "Percussive", 0, lib.folder, { "mallet" }));
    m->instruments.push_back (instrument ("+My Bank/Keys/Wurli", "Wurli", "Keys", "Keys", 1, lib.bank));
    // Library order: categories by display name, instruments by display name.
    m->categories.push_back ({ "Keys", "Keys", { 0, 5, 1 } });
    m->categories.push_back ({ "Percusive", "Percussive", { 4 } });
    m->categories.push_back ({ "Piano", "Piano", { 3, 2 } });

    // Preset files shipped in the libraries (read only for the manager).
    PresetData soft;
    soft.name = "Soft";
    soft.instrumentId = "Keys/Classic Rhodes";
    soft.tags = { "ballad" };
    presetio::write (lib.folder.getChildFile ("Keys/Classic Rhodes/Soft.skpreset"), soft);
    PresetData bright;
    bright.name = "Bright";
    bright.instrumentId = "+My Bank/Keys/Wurli";
    bright.category = "keys";   // matched to the library category ignoring case
    presetio::write (lib.bank.getChildFile ("Keys/Wurli/Bright.skpreset"), bright);
    lib.folder.getChildFile ("Keys/Classic Rhodes/Broken.skpreset").replaceWithText ("{ broken");
    m->presetFiles.push_back ({ 0, "Keys/Classic Rhodes/Soft.skpreset", lib.folder.getChildFile ("Keys/Classic Rhodes/Soft.skpreset") });
    m->presetFiles.push_back ({ 1, "Keys/Wurli/Bright.skpreset", lib.bank.getChildFile ("Keys/Wurli/Bright.skpreset") });
    m->presetFiles.push_back ({ 0, "Keys/Classic Rhodes/Broken.skpreset", lib.folder.getChildFile ("Keys/Classic Rhodes/Broken.skpreset") });
    m->presetFiles.push_back ({ 7, "Ghost.skpreset", {} });
    lib.model = m;
    return lib;
}

void testPresetManager (const juce::File& tmp)
{
    section ("Presets: PresetManager list (instrument, library and user presets)");
    const auto lib = makeLibrary (tmp);
    const auto userFolder = tmp.getChildFile ("User Presets");
    const auto runTag = juce::String::toHexString (juce::Random().nextInt());

    PresetManager pm;
    ChangeCounter changes (pm);
    pm.userData().setFile (tmp.getChildFile ("PM-UserData.json"));
    pm.setUserPresetFolderOverride (userFolder);
    check (pm.userPresetFolder() == userFolder && pm.count() == 0 && ! userFolder.exists(), "missing user folder: empty list, folder not created");
    pm.setUserPresetFolderOverride ({});
    check (pm.userPresetFolder() == juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                                       .getChildFile ("Swell Audio/Swell Keys/User Presets"), "default user folder in ~/Music/Swell Audio/Swell Keys");
    pm.setUserPresetFolderOverride (userFolder);
    changes.fired();

    pm.setLibraryModel (lib.model);
    check (changes.fired(), "change message after setLibraryModel");
    check (pm.count() == 6 + 2, "one preset per instrument + the readable library preset files", juce::String (pm.count()));
    check (pm.problems().size() == 2 && pm.problems()[0].contains ("Broken") && pm.problems()[1].contains ("Ghost"),
           "unreadable / unknown-root library presets skipped and listed", pm.problems().joinIntoString ("; "));

    const auto* rhodes = pm.find ("inst:Keys/Classic Rhodes");
    check (rhodes != nullptr && rhodes->name == "Classic Rhodes" && rhodes->source == PresetSource::instrument
               && rhodes->categoryDisplay == "Keys" && rhodes->description == "Classic Rhodes description" && rhodes->instrumentAvailable
               && rhodes->tags.contains ("soft"), "instrument preset: name, category, tags, description");
    check (pm.find ("inst:+My Bank/Keys/Wurli") != nullptr, "instrument of an imported library: key inst:+Label/...");
    const auto* soft = pm.find ("lib:/Keys/Classic Rhodes/Soft.skpreset");
    const auto* bright = pm.find ("lib:+My Bank/Keys/Wurli/Bright.skpreset");
    check (soft != nullptr && soft->source == PresetSource::library && soft->categoryDisplay == "Keys" && soft->instrumentAvailable,
           "library preset key lib:/<path>, category from its instrument");
    check (bright != nullptr && bright->categoryFolder == "Keys", "library preset of an imported root: lib:+Label/<path>, category matched");
    check (pm.categories() == juce::StringArray { "Keys", "Percussive", "Piano" }, "categories in library order (display names)",
           pm.categories().joinIntoString (", "));

    section ("Presets: saving user presets");
    PresetData d;
    d.name = "My Preset";
    d.instrumentId = "Keys/Classic Rhodes";
    d.parameters["attack"] = 0.25f;
    d.tags = { "warm" };
    const auto before = juce::Time::getCurrentTime() - juce::RelativeTime::seconds (1);
    const auto k1 = pm.saveNew (d);
    check (k1.startsWith ("user:") && juce::Uuid (k1.fromFirstOccurrenceOf (":", false, false)).toDashedString() == k1.substring (5),
           "saveNew returns user:<uuid>", k1);
    check (changes.fired(), "change message after saveNew");
    const auto f1 = userFolder.getChildFile ("My Preset.skpreset");
    check (f1.existsAsFile() && pm.find (k1) != nullptr && pm.find (k1)->file == f1, "user folder created, file named after the preset");
    PresetData back;
    juce::String err;
    check (pm.load (k1, back, err) && back.name == "My Preset" && juce::exactlyEqual (back.parameters["attack"], 0.25f)
               && back.generator == juce::String ("Swell Keys ") + SWELL_KEYS_VERSION && back.createdAt >= before
               && back.createdAt == back.modifiedAt && back.id == k1.substring (5),
           "saved preset loads back (id, generator, dates)", err);
    const auto k2 = pm.saveNew (d);
    check (k2 != k1 && userFolder.getChildFile ("My Preset 2.skpreset").existsAsFile(), "same name again: new UUID, file \"My Preset 2\"");
    d.name = "A/B: ok?";
    const auto kSlash = pm.saveNew (d);
    check (userFolder.getChildFile ("AB ok.skpreset").existsAsFile() && pm.find (kSlash)->name == "A/B: ok?",
           "unsafe characters removed from the file name only");
    d.name = juce::String::fromUTF8 ("Piano \xc3\x89lectrique \xf0\x9f\x8e\xb9");
    const auto kUni = pm.saveNew (d);
    check (pm.find (kUni) != nullptr && pm.find (kUni)->file.getFileNameWithoutExtension() == d.name, "unicode name kept in the file name");
    d.name = "   ";
    const auto kEmpty = pm.saveNew (d);
    check (pm.find (kEmpty) != nullptr && pm.find (kEmpty)->name == "Preset", "empty name saved as \"Preset\"");
    PresetData orphan;
    orphan.name = "Moog Lead";
    orphan.instrumentId = "Synth/Moog";
    orphan.category = "Synth";
    const auto kOrphan = pm.saveNew (orphan);
    const auto* orphanInfo = pm.find (kOrphan);
    check (orphanInfo != nullptr && ! orphanInfo->instrumentAvailable && orphanInfo->categoryDisplay == "Synth",
           "user preset of an instrument that is not installed: instrumentAvailable false");
    check (pm.categories() == juce::StringArray { "Keys", "Percussive", "Piano", "Synth" }, "categories only found in presets come after",
           pm.categories().joinIntoString (", "));
    const auto* rhodesUser = pm.find (k1);
    check (rhodesUser != nullptr && rhodesUser->categoryDisplay == "Keys" && rhodesUser->instrumentAvailable,
           "user preset without category takes its instrument's category");
    check (countTempFiles (userFolder) == 0, "no temporary file left in the user folder");

    section ("Presets: search, filters, sorting");
    using F = PresetManager::Filter;
    using V = PresetManager::View;
    auto q = [&] (V view, juce::String text = {}, juce::String category = {}, juce::StringArray tags = {})
    {
        F f;
        f.view = view; f.text = text; f.category = category; f.tags = tags;
        return pm.query (f);
    };
    check ((int) q (V::library).size() == 8, "library view: instrument + library presets", keysOf (q (V::library)));
    check ((int) q (V::user).size() == 6, "user view: user presets only", keysOf (q (V::user)));
    auto names = [] (const std::vector<const PresetInfo*>& l) { juce::StringArray s; for (auto* p : l) s.add (p->name); return s; };
    check (names (q (V::library, "electrique")) == juce::StringArray { juce::String::fromUTF8 ("Wurli \xc3\x89lectrique") },
           juce::String::fromUTF8 ("search ignores accents (\"electrique\" finds \"\xc3\x89lectrique\")"), keysOf (q (V::library, "electrique")));
    check (names (q (V::library, juce::String::fromUTF8 ("\xc3\x89LECTRIQUE"))).size() == 1, "search ignores case and accents in the query");
    check (names (q (V::library, "classic soft")) == juce::StringArray { "Classic Rhodes", "Soft" },
           "every word must match (name, instrument id, tags)", keysOf (q (V::library, "classic soft")));
    check (q (V::library, "rhodes zzz").empty(), "a word found nowhere: no result");
    check (names (q (V::library, "percussive")) == juce::StringArray { "Marimba" }, "search in the category display name");
    check (names (q (V::library, "mallet")) == juce::StringArray { "Marimba" }, "search in tags");
    check (names (q (V::library, "  piano   2  ")).contains ("Piano 2"), "extra spaces ignored");
    check (names (q (V::library, {}, "Piano")) == juce::StringArray { "Piano 2", "Piano 10" }, "category filter + natural sort (2 before 10)");
    check (names (q (V::library, {}, "percussive")).size() == 1, "category filter ignores case");
    check (names (q (V::library, {}, {}, { "soft", "ELECTRIC" })) == juce::StringArray { "Classic Rhodes" }, "tags: all must match, ignoring case");
    check (q (V::library, {}, {}, { "soft", "nope" }).empty(), "tags: one missing tag excludes");
    const auto lib8 = names (q (V::library));
    check (lib8 == juce::StringArray { "Bright", "Classic Rhodes", "Marimba", "Piano 2", "Piano 10", "Soft", "Wurli",
                                       juce::String::fromUTF8 ("Wurli \xc3\x89lectrique") },
           "library view sorted by name (case / accent insensitive, natural)", lib8.joinIntoString (", "));
    auto twinA = q (V::user, "my preset");
    check (twinA.size() == 2 && twinA[0]->key < twinA[1]->key, "same name: ties broken by key (stable)");
    d.name = juce::String::fromUTF8 ("\xc3\xa9t\xc3\xa9");
    pm.saveNew (d);
    d.name = "Ete 2";
    pm.saveNew (d);
    d.name = "zulu";
    pm.saveNew (d);
    const auto userNames = names (q (V::user));
    check (userNames.indexOf (juce::String::fromUTF8 ("\xc3\xa9t\xc3\xa9")) < userNames.indexOf ("Ete 2")
               && userNames.indexOf ("Ete 2") < userNames.indexOf ("Moog Lead") && userNames[userNames.size() - 1] == "zulu",
           "accented and lower-case names sort with the others", userNames.joinIntoString (", "));

    pm.setFavourite ("inst:Piano/Piano 10", true);
    check (changes.fired(), "change message after setFavourite");
    pm.setFavourite (k1, true);
    check (pm.isFavourite (k1) && names (q (V::favourites)) == juce::StringArray { "My Preset", "Piano 10" }, "favourites view (sorted)");
    check (names (q (V::favourites, "piano")) == juce::StringArray { "Piano 10" }, "favourites view + search");
    pm.pushRecent ("inst:Keys/Wurli");
    pm.pushRecent ("user:does-not-exist");
    pm.pushRecent (k1);
    pm.pushRecent ("inst:Percusive/Marimba");
    check (changes.fired(), "change message after pushRecent");
    check (names (q (V::recent)) == juce::StringArray { "Marimba", "My Preset", juce::String::fromUTF8 ("Wurli \xc3\x89lectrique") },
           "recent view: most recent first, unknown keys skipped", keysOf (q (V::recent)));
    check (pm.recents()[2] == "user:does-not-exist", "recents keep unknown keys (preset may come back)");
    check (names (q (V::recent, {}, "Keys")) == juce::StringArray { "My Preset", juce::String::fromUTF8 ("Wurli \xc3\x89lectrique") },
           "recent view + category keeps the recent order");

    pm.setUserTags ("inst:Keys/Classic Rhodes", { "Mine", " soft " });
    check (changes.fired(), "change message after setUserTags");
    const auto* r2 = pm.find ("inst:Keys/Classic Rhodes");
    check (r2 != nullptr && sameTags (r2->tags, { "soft", "electric", "Mine" }) && pm.userTags ("inst:Keys/Classic Rhodes").size() == 2,
           "user tags merged with the preset's tags (unique)", r2 != nullptr ? r2->tags.joinIntoString ("|") : "");
    check (names (q (V::library, {}, {}, { "mine" })) == juce::StringArray { "Classic Rhodes" } && names (q (V::library, "mine")).size() == 1,
           "user tags are searchable and filterable");
    const auto tags = pm.allTags();
    check (tags.contains ("Mine") && tags.contains ("warm") && tags.contains ("ballad") && tags.indexOf ("ballad") < tags.indexOf ("Mine"),
           "allTags: unique, sorted ignoring case", tags.joinIntoString (", "));

    section ("Presets: previous / next / random");
    F piano; piano.category = "Piano";
    check (pm.relative ("inst:Piano/Piano 2", 1, piano) == "inst:Piano/Piano 10", "next inside the filtered list");
    check (pm.relative ("inst:Piano/Piano 10", 1, piano) == "inst:Piano/Piano 2", "next wraps around");
    check (pm.relative ("inst:Piano/Piano 2", -1, piano) == "inst:Piano/Piano 10", "previous wraps around");
    check (pm.relative ("inst:Piano/Piano 2", 5, piano) == "inst:Piano/Piano 10" && pm.relative ("inst:Piano/Piano 2", -6, piano) == "inst:Piano/Piano 2",
           "large steps wrap too");
    check (pm.relative ("inst:Keys/Wurli", 1, piano) == "inst:Piano/Piano 2" && pm.relative ("nope", -1, piano) == "inst:Piano/Piano 10",
           "current key outside the list: first (next) or last (previous)");
    F none; none.text = "zzzz";
    juce::Random rng (1234);
    check (pm.relative ("inst:Piano/Piano 2", 1, none).isEmpty() && pm.random ("x", none, rng).isEmpty(), "empty list: empty key");
    F all;
    bool repeated = false;
    std::set<juce::String> seen;
    auto current = pm.random ({}, all, rng);
    for (int i = 0; i < 200; ++i)
    {
        const auto next = pm.random (current, all, rng);
        repeated |= next == current || next.isEmpty();
        seen.insert (next);
        current = next;
    }
    check (! repeated, "random never returns the current preset (200 draws)");
    check ((int) seen.size() == (int) q (V::library).size(), "random reaches every preset of the list", juce::String ((int) seen.size()));
    bool pianoOnly = true;
    for (int i = 0; i < 50; ++i) pianoOnly &= pm.find (pm.random ("inst:Piano/Piano 2", piano, rng))->key == "inst:Piano/Piano 10";
    check (pianoOnly, "random follows the filter (2 entries: always the other one)");
    F single; single.text = "marimba";
    check (pm.random ("inst:Percusive/Marimba", single, rng) == "inst:Percusive/Marimba", "single entry: that entry");

    section ("Presets: load");
    PresetData inst;
    check (pm.load ("inst:Keys/Classic Rhodes", inst, err) && inst.name == "Classic Rhodes" && inst.instrumentId == "Keys/Classic Rhodes"
               && inst.category == "Keys" && sameTags (inst.tags, { "soft", "electric" }) && inst.parameters.empty() && inst.mapping.size() == 3,
           "instrument preset: instrument, category, tags, default parameters, sample snapshot", err);
    check (pm.load ("inst:+My Bank/Keys/Wurli", inst, err) && inst.instrumentFolder == "Keys/Wurli", "imported instrument: folder without the label");
    check (pm.load ("lib:/Keys/Classic Rhodes/Soft.skpreset", inst, err) && inst.name == "Soft" && sameTags (inst.tags, { "ballad" }),
           "library preset file parsed");
    check (! pm.load ("user:nope", inst, err) && err.isNotEmpty(), "unknown key: false + error", err);

    section ("Presets: overwrite, rename, remove");
    PresetData orig;
    pm.load (k1, orig, err);
    juce::Thread::sleep (5);
    auto edited = orig;
    edited.parameters["attack"] = 0.5f;
    edited.unknownSections.clear();
    check (pm.overwrite (k1, edited) == k1, "overwrite keeps the key");
    check (changes.fired(), "change message after overwrite");
    PresetData after;
    pm.load (k1, after, err);
    check (after.id == orig.id && after.createdAt == orig.createdAt && after.modifiedAt > orig.modifiedAt
               && juce::exactlyEqual (after.parameters["attack"], 0.5f) && f1.existsAsFile(),
           "overwrite: same UUID and creation date, newer modification date, same file");
    check (pm.overwrite ("inst:Keys/Wurli", edited).isEmpty() && pm.lastError().isNotEmpty(), "overwrite refuses non-user presets", pm.lastError());

    pm.pushRecent (k1);
    pm.setUserTags (k1, { "fav-tag" });
    edited.name = "Renamed By Overwrite";
    check (pm.overwrite (k1, edited) == k1 && ! f1.exists() && userFolder.getChildFile ("Renamed By Overwrite.skpreset").existsAsFile(),
           "overwrite with a new name renames the file");
    check (pm.find (k1)->name == "Renamed By Overwrite", "the list follows");

    check (pm.rename (k1, "  Final Name ") && userFolder.getChildFile ("Final Name.skpreset").existsAsFile()
               && ! userFolder.getChildFile ("Renamed By Overwrite.skpreset").exists(), "rename updates the name and the file name");
    check (changes.fired(), "change message after rename");
    check (pm.isFavourite (k1) && pm.recents()[0] == k1 && pm.find (k1)->tags.contains ("fav-tag") && pm.find (k1)->name == "Final Name",
           "favourite, recent and user tags survive rename (keys are UUID based)");
    check (pm.rename (k1, "My Preset 2") && userFolder.getChildFile ("My Preset 2 2.skpreset").existsAsFile(),
           "rename onto a name already used by another file: unique file name", pm.find (k1)->file.getFileName());
    check (pm.rename (k1, "final name") && pm.rename (k1, "FINAL NAME") && pm.find (k1)->name == "FINAL NAME", "rename changing only the case");
    int exactCase = 0, oldCase = 0;
    for (auto& f : userFolder.findChildFiles (juce::File::findFiles, false, "*"))
    {
        exactCase += f.getFileName() == "FINAL NAME.skpreset";
        oldCase += f.getFileName() == "final name.skpreset";
    }
    check (exactCase == 1 && oldCase == 0, "the file name takes the new case exactly");
    check (! pm.rename (k1, "  ") && ! pm.rename ("inst:Keys/Wurli", "x") && ! pm.rename ("user:nope", "x"), "rename refuses empty names / other keys");

    // Remove. The product moves the file to the trash; the tests delete it unless asked to try the real trash.
    const bool realTrash = juce::SystemStats::getEnvironmentVariable ("SWELL_KEYS_TEST_TRASH", {}) == "1";
    pm.setMoveToTrash (realTrash);
    d.name = "Delete Me " + runTag;
    const auto kDel = pm.saveNew (d);
    const auto delFile = pm.find (kDel)->file;
    pm.setFavourite (kDel, true);
    pm.pushRecent (kDel);
    pm.setUserTags (kDel, { "gone" });
    changes.fired();
    check (pm.remove (kDel) && ! delFile.exists() && pm.find (kDel) == nullptr, realTrash ? "remove moves the file to the trash" : "remove deletes the file (trash disabled for the test)");
    check (changes.fired(), "change message after remove");
    check (! pm.isFavourite (kDel) && ! pm.recents().contains (kDel) && pm.userTags (kDel).isEmpty() && ! pm.allTags().contains ("gone"),
           "favourite, recent and tags of a deleted preset are forgotten");
    check (! pm.remove (kDel) && ! pm.remove ("inst:Keys/Wurli"), "remove twice / non-user preset: false");

    section ("Presets: import");
    const auto outside = tmp.getChildFile ("Outside");
    PresetData ext;
    ext.id = juce::Uuid().toDashedString();
    ext.name = "Imported";
    ext.instrumentId = "Keys/Wurli";
    ext.unknownSections.set ("effects", "keep me");
    const auto extFile = outside.getChildFile ("Some file.skpreset");
    presetio::write (extFile, ext);
    const auto extRaw = extFile.loadFileAsString();
    const auto kImp = pm.importFile (extFile);
    check (kImp == "user:" + ext.id && pm.find (kImp)->file.getParentDirectory() == userFolder && pm.find (kImp)->file.getFileName() == "Imported.skpreset",
           "import copies the file into the user folder (named after the preset), id kept", kImp);
    check (changes.fired(), "change message after import");
    check (extFile.loadFileAsString() == extRaw && pm.find (kImp)->file.loadFileAsString() == extRaw, "source untouched, copy identical");
    const auto kImp2 = pm.importFile (extFile);
    PresetData imp2;
    pm.load (kImp2, imp2, err);
    check (kImp2.isNotEmpty() && kImp2 != kImp && imp2.id != ext.id && pm.find (kImp2)->file.getFileName() == "Imported 2.skpreset",
           "importing it again: id collision -> new UUID in the copy, unique file name", kImp2);
    check (imp2.name == "Imported" && imp2.unknownSections["effects"].toString() == "keep me", "the rest of the copy is unchanged");
    PresetData noId;
    noId.name = "";
    const auto noIdFile = outside.getChildFile ("Nameless thing.skpreset");
    presetio::write (noIdFile, noId);
    const auto kNoId = pm.importFile (noIdFile);
    PresetData noIdBack;
    check (kNoId.isNotEmpty() && pm.load (kNoId, noIdBack, err) && noIdBack.id.isNotEmpty() && kNoId == "user:" + noIdBack.id
               && pm.find (kNoId)->name == "Nameless thing", "import of a file without id: new UUID, name from the file name");
    const auto futureFile = outside.getChildFile ("Future.skpreset");
    futureFile.replaceWithText (R"({"format":"swellkeys.preset","formatVersion":9,"name":"From The Future","modulation":{"x":1}})");
    const auto kFuture = pm.importFile (futureFile);
    const auto futureCopy = pm.find (kFuture) != nullptr ? pm.find (kFuture)->file : juce::File();
    check (kFuture.isNotEmpty() && (int) parseFile (futureCopy)["formatVersion"] == 9 && parseFile (futureCopy)["modulation"].isObject(),
           "import of a newer preset: the copy keeps its version and sections (only the id is added)");
    const auto futureBefore = futureCopy.loadFileAsString();
    check (pm.overwrite (kFuture, PresetData()).isEmpty() && ! pm.rename (kFuture, "Downgraded") && futureCopy.loadFileAsString() == futureBefore,
           "a newer preset is never overwritten or renamed (Save As only)", pm.lastError());
    const auto corruptFile = outside.getChildFile ("Corrupt.skpreset");
    corruptFile.replaceWithText ("{\"format\":\"swellkeys.preset\",");
    const int beforeCount = pm.count();
    check (pm.importFile (corruptFile).isEmpty() && pm.lastError().isNotEmpty() && pm.count() == beforeCount, "corrupt file not imported", pm.lastError());
    check (pm.importFile (outside.getChildFile ("missing.skpreset")).isEmpty(), "missing file not imported");

    section ("Presets: user folder contents, stable keys");
    PresetData raw;
    raw.name = "No Id";
    raw.instrumentId = "Keys/Wurli";
    presetio::write (userFolder.getChildFile ("Sub/Deep/No Id.skpreset"), raw);   // id "" : written by hand
    presetio::write (userFolder.getChildFile ("._No Id.skpreset"), raw);
    presetio::write (userFolder.getChildFile (".hidden.skpreset"), raw);
    presetio::write (userFolder.getChildFile (".git/x.skpreset"), raw);
    raw.name = "Upper";
    presetio::write (userFolder.getChildFile ("UPPER.SKPRESET"), raw);
    userFolder.getChildFile ("notes.txt").replaceWithText ("not a preset");
    userFolder.getChildFile ("Broken.skpreset").replaceWithText ("nope");
    const auto origFile = pm.find (kUni)->file;
    origFile.copyFileTo (userFolder.getChildFile ("Copy of it.skpreset"));   // duplicated id
    pm.rescanUserPresets();
    check (changes.fired(), "change message after rescanUserPresets");
    auto userNow = q (V::user);
    int noIdCount = 0, upper = 0, uniCount = 0;
    std::set<juce::String> keys;
    for (auto* p : userNow)
    {
        keys.insert (p->key);
        noIdCount += p->name == "No Id";
        upper += p->name == "Upper";
        uniCount += p->name == pm.find (kUni)->name;
    }
    check (noIdCount == 1 && upper == 1, "subfolders and upper-case extensions found; AppleDouble, hidden files and folders ignored");
    check ((int) keys.size() == (int) userNow.size() && uniCount == 2, "copied file with the same id: both listed with unique keys");
    check (pm.problems().joinIntoString ("|").contains ("Broken.skpreset"), "unreadable user preset listed in problems");
    juce::String noIdKey;
    for (auto* p : userNow) if (p->name == "No Id") noIdKey = p->key;
    check (noIdKey.startsWith ("user:file-") && userFolder.getChildFile ("Sub/Deep/No Id.skpreset").loadFileAsString().contains ("\"id\": \"\""),
           "file without id: key from its path, file not rewritten", noIdKey);
    {
        PresetManager other;
        other.userData().setFile (tmp.getChildFile ("PM-UserData.json"));
        other.setUserPresetFolderOverride (userFolder);
        other.setLibraryModel (lib.model);
        bool same = other.count() == pm.count();
        for (auto& p : pm.all()) same = same && other.find (p.key) != nullptr;
        check (same, "keys are the same after a restart (no id, duplicated ids)");
        check (other.isFavourite (k1) && other.find (k1)->tags.contains ("fav-tag"), "another manager shares favourites and tags");
    }
    pm.setFavourite (noIdKey, true);
    PresetData noIdData;
    pm.load (noIdKey, noIdData, err);
    noIdData.parameters["attack"] = 1.0f;
    const auto newKey = pm.overwrite (noIdKey, noIdData);
    check (newKey.startsWith ("user:") && newKey != noIdKey && pm.find (noIdKey) == nullptr
               && pm.keyForFile (userFolder.getChildFile ("Sub/Deep/No Id.skpreset")) == newKey && pm.isFavourite (newKey) && ! pm.isFavourite (noIdKey),
           "overwriting a file without id gives it a UUID; the favourite follows; keyForFile finds it", newKey);
    // Two files with the same id: the one with the derived key gets its own UUID when it is renamed.
    juce::String dupKey;
    for (auto& p : pm.all()) if (p.source == PresetSource::user && p.key.startsWith (kUni + "-")) dupKey = p.key;
    check (dupKey.isNotEmpty() && pm.find (kUni) != nullptr, "duplicated id: one plain key, one derived key", dupKey);
    if (dupKey.isNotEmpty())
    {
        pm.setFavourite (dupKey, true);
        const auto dupFile = pm.find (dupKey)->file;
        check (pm.rename (dupKey, "Twin Renamed"), "rename the duplicate", pm.lastError());
        const auto renamedKey = pm.keyForFile (dupFile.getSiblingFile ("Twin Renamed.skpreset"));
        PresetData twin;
        check (renamedKey.startsWith ("user:") && ! renamedKey.startsWith (kUni) && pm.load (renamedKey, twin, err) && renamedKey == "user:" + twin.id
                   && pm.isFavourite (renamedKey) && pm.find (kUni) != nullptr && pm.find (dupKey) == nullptr,
               "renaming one of two files with the same id gives it its own UUID; favourite follows", renamedKey);
    }
    std::set<juce::String> unique;
    for (auto& p : pm.all()) unique.insert (p.key);
    check ((int) unique.size() == pm.count(), "all keys unique");

    // A copy sharing the id of a preset that is then overwritten / removed: favourites and tags stay with their file.
    const auto origFile2 = pm.find (k2)->file;
    const auto copyFile = userFolder.getChildFile ("Shared Copy.skpreset");
    pm.setFavourite (k2, true);
    origFile2.copyFileTo (copyFile);
    pm.rescanUserPresets();
    const auto origKey = pm.keyForFile (origFile2), copyKey = pm.keyForFile (copyFile);
    check (origKey.isNotEmpty() && copyKey.isNotEmpty() && origKey != copyKey && pm.isFavourite (origKey) && ! pm.isFavourite (copyKey),
           "a new copy never takes the favourite of its original", origKey + " / " + copyKey);
    pm.setUserTags (copyKey, { "copy-tag" });
    PresetData e2;
    pm.load (origKey, e2, err);
    e2.parameters["attack"] = 0.75f;
    const auto origNew = pm.overwrite (origKey, e2);
    check (origNew.isNotEmpty() && origNew != origKey && origNew != copyKey && pm.keyForFile (origFile2) == origNew && pm.isFavourite (origNew),
           "overwriting a preset whose id is shared: own UUID, favourite follows", origNew);
    const auto copyNow = pm.keyForFile (copyFile);
    check (pm.find (copyNow) != nullptr && pm.userTags (copyNow) == juce::StringArray { "copy-tag" } && ! pm.isFavourite (copyNow),
           "the copy keeps its own tags, not the original's favourite", copyNow);
    const auto secondCopy = userFolder.getChildFile ("Second Copy.skpreset");
    copyFile.copyFileTo (secondCopy);
    pm.rescanUserPresets();
    const auto ka = pm.keyForFile (copyFile), kb = pm.keyForFile (secondCopy);
    pm.setFavourite (kb, true);
    pm.setUserTags (ka, { "a-tag" });
    check (ka != kb && pm.remove (ka), "remove one of two files sharing an id");
    const auto kbNow = pm.keyForFile (secondCopy);
    check (pm.isFavourite (kbNow) && ! pm.userTags (kbNow).contains ("a-tag") && ! pm.allTags().contains ("a-tag"),
           "the remaining file keeps its favourite even if its key changed; the removed one's tags are gone", kb + " -> " + kbNow);
    check (countTempFiles (userFolder) == 0, "no temporary file left after all operations");

    // The library folders were only read.
    check (lib.folder.getChildFile ("Keys/Classic Rhodes/Broken.skpreset").loadFileAsString() == "{ broken", "library preset files never modified");
}

//==============================================================================
void testRealLibrary (const juce::File& root, const juce::File& tmp)
{
    section ("Presets: real library (" + root.getFullPathName() + ")");
    DisplayNames names;
    names.loadBuiltIn();
    auto model = std::make_shared<LibraryModel> (LibraryScanner::scan (root, names));
    PresetManager pm;
    pm.userData().setFile (tmp.getChildFile ("Real-UserData.json"));
    pm.setUserPresetFolderOverride (tmp.getChildFile ("Real User Presets"));
    pm.setLibraryModel (model);

    const int instruments = (int) model->instruments.size();
    const int files = (int) model->presetFiles.size();
    check (instruments > 0, "instruments found on disk", juce::String (instruments));
    check (pm.count() == instruments + files, "preset count = instruments + preset files of the library",
           juce::String (pm.count()) + " = " + juce::String (instruments) + " + " + juce::String (files)
               + (pm.problems().isEmpty() ? juce::String() : " (problems: " + pm.problems().joinIntoString ("; ").substring (0, 200) + ")"));
    bool allCategories = true;
    const auto cats = pm.categories();
    for (auto& c : model->categories) allCategories &= cats.contains (c.display);
    check (allCategories && cats.size() >= (int) model->categories.size(), "every category of the library is listed", cats.joinIntoString (", "));
    int missing = 0;
    for (auto& i : model->instruments)
    {
        const auto* p = pm.find ("inst:" + i.id);
        missing += p == nullptr || p->name != i.displayName || p->categoryDisplay != i.categoryDisplay;
    }
    check (missing == 0, "every instrument has its inst: preset (name and category)", juce::String (missing) + " missing");

    PresetManager::Filter all;
    check ((int) pm.query (all).size() == pm.count(), "library view lists them all");
    for (auto& c : cats)
    {
        PresetManager::Filter f;
        f.category = c;
        int expected = 0;
        for (auto& p : pm.all()) expected += p.categoryDisplay.equalsIgnoreCase (c);
        check ((int) pm.query (f).size() == expected && expected > 0, "category filter: " + c, juce::String (expected));
    }
    const auto first = pm.query (all).front()->key;
    PresetData d;
    juce::String err;
    check (pm.load (first, d, err) && d.instrumentId.isNotEmpty(), "first preset loads", first);
    juce::Random rng (7);
    bool noRepeat = true;
    for (int i = 0; i < 200; ++i) noRepeat &= pm.random (first, all, rng) != first;
    check (noRepeat || pm.count() < 2, "random over the whole library never repeats the current preset");
    juce::String k = first;
    for (int i = 0; i < pm.count(); ++i) k = pm.relative (k, 1, all);
    check (k == first, "next x count comes back to the start");
}
}

// A preset shipped in an imported library names its instrument portably ("Keys/Wurli", the folder inside the pack):
// it must load the instrument of its own library, not the main library's instrument with the same folder.
void testImportedLibraryPresetResolution (const juce::File& tmp)
{
    section ("Presets: a preset shipped in an imported library uses that library's instrument");
    const auto lib = makeLibrary (tmp.getChildFile ("own-root"));
    auto m = std::make_shared<LibraryModel> (*lib.model);
    m->instruments.push_back (instrument ("+My Bank/Pads/Air", "Air", "Pads", "Pads", 1, lib.bank));
    PresetData portable;
    portable.name = "Portable Wurli";
    portable.instrumentId = "Keys/Wurli";       // also the id of the main library's Wurli
    portable.instrumentFolder = "Keys/Wurli";
    presetio::write (lib.bank.getChildFile ("Keys/Wurli/Portable.skpreset"), portable);
    PresetData byFolder;
    byFolder.name = "Air Pad";
    byFolder.instrumentId = "Pads/Air";         // nothing with this id in the main library
    presetio::write (lib.bank.getChildFile ("Pads/Air/Air Pad.skpreset"), byFolder);
    PresetData explicitMain;
    explicitMain.name = "Main Rhodes";
    explicitMain.instrumentId = "Keys/Classic Rhodes";   // not in the bank: stays the main library's
    presetio::write (lib.bank.getChildFile ("Keys/Main Rhodes.skpreset"), explicitMain);
    m->presetFiles.push_back ({ 1, "Keys/Wurli/Portable.skpreset", lib.bank.getChildFile ("Keys/Wurli/Portable.skpreset") });
    m->presetFiles.push_back ({ 1, "Pads/Air/Air Pad.skpreset", lib.bank.getChildFile ("Pads/Air/Air Pad.skpreset") });
    m->presetFiles.push_back ({ 1, "Keys/Main Rhodes.skpreset", lib.bank.getChildFile ("Keys/Main Rhodes.skpreset") });

    PresetManager pm;
    pm.userData().setFile (tmp.getChildFile ("own-root/UserData.json"));
    pm.setUserPresetFolderOverride (tmp.getChildFile ("own-root/User Presets"));
    pm.setLibraryModel (m);
    const auto* p1 = pm.find ("lib:+My Bank/Keys/Wurli/Portable.skpreset");
    const auto* p2 = pm.find ("lib:+My Bank/Pads/Air/Air Pad.skpreset");
    const auto* p3 = pm.find ("lib:+My Bank/Keys/Main Rhodes.skpreset");
    PresetData d1, d2, d3;
    juce::String err;
    const bool loaded = p1 != nullptr && p2 != nullptr && p3 != nullptr
                        && pm.load (p1->key, d1, err) && pm.load (p2->key, d2, err) && pm.load (p3->key, d3, err);
    check (loaded && p1->instrumentId == "+My Bank/Keys/Wurli" && d1.instrumentId == "+My Bank/Keys/Wurli",
           "same folder in both libraries: the preset's own library wins (listed and loaded)", p1 != nullptr ? p1->instrumentId : juce::String());
    check (loaded && p2->instrumentId == "+My Bank/Pads/Air" && p2->instrumentAvailable && d2.instrumentId == "+My Bank/Pads/Air",
           "instrument only in its own library: available, loads it", p2 != nullptr ? p2->instrumentId : juce::String());
    check (loaded && p3->instrumentId == "Keys/Classic Rhodes" && d3.instrumentId == "Keys/Classic Rhodes",
           "instrument not in its own library: the id is used as written");
}

void runPresetTests (const juce::File& libraryRoot, bool quick)
{
    juce::ignoreUnused (quick);   // every synthetic test is fast; the library test needs a full scan anyway
    const auto tmp = makeTempFolder ("preset-tests");
    testPresetFormat (tmp);
    testSafeFileName (tmp);
    testUserData (tmp);
    testPresetManager (tmp);
    testImportedLibraryPresetResolution (tmp);
    if (libraryRoot.isDirectory())
        testRealLibrary (libraryRoot, tmp);
    tmp.deleteRecursively();
}
