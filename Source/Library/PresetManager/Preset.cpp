#include "Preset.h"
#include "SwellLang.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace swellkeys::presetio
{
namespace
{
// Presets are a few KB; anything bigger is not a preset and must not be loaded into memory.
constexpr juce::int64 kMaxFileBytes = 8 * 1024 * 1024;

const juce::StringArray& knownKeys()
{
    static const juce::StringArray keys { "format", "formatVersion", "id", "name", "author", "category", "description",
                                          "illustration", "tags", "instrument", "mapping", "parameters", "createdAt",
                                          "modifiedAt", "generator" };
    return keys;
}

juce::String defaultGenerator() { return juce::String ("Swell Keys ") + SWELL_KEYS_VERSION; }

juce::String stringProp (const juce::var& obj, const char* key)
{
    const auto& v = obj[key];
    return v.isString() ? v.toString() : juce::String();
}

int intProp (const juce::var& obj, const char* key, int fallback)
{
    const auto& v = obj[key];
    if (v.isInt() || v.isInt64() || v.isDouble())
    {
        const double d = (double) v;
        if (std::isfinite (d) && d >= (double) std::numeric_limits<int>::min() && d <= (double) std::numeric_limits<int>::max())
            return (int) d;
    }
    return fallback;
}

bool isNumber (const juce::var& v) { return v.isInt() || v.isInt64() || v.isDouble(); }

// The float written with the fewest digits that still reads back identically ("0.004", not "0.0040000001899").
juce::var shortestFloat (float value)
{
    for (int digits = 6; digits <= 9; ++digits)
    {
        char buffer[48];
        std::snprintf (buffer, sizeof (buffer), "%.*g", digits, (double) value);
        const double d = std::strtod (buffer, nullptr);
        if (juce::exactlyEqual ((float) d, value))
            return d;
    }
    return (double) value;
}

juce::String isoDate (juce::Time t) { return t.toISO8601 (true); }

juce::Time parseDate (const juce::var& v)
{
    return v.isString() ? juce::Time::fromISO8601 (v.toString()) : juce::Time();
}

juce::StringArray cleanTags (const juce::var& v)
{
    juce::StringArray out;
    if (auto* arr = v.getArray())
        for (auto& t : *arr)
            if (t.isString())
            {
                auto s = t.toString().trim();
                if (s.isNotEmpty() && ! out.contains (s, true))
                    out.add (s);
            }
    return out;
}

bool isWindowsReserved (const juce::String& name)
{
    // Windows refuses these names whatever the extension ("CON.skpreset" is still CON).
    const auto stem = name.upToFirstOccurrenceOf (".", false, false).trimEnd().toUpperCase();
    static const juce::StringArray reserved { "CON", "PRN", "AUX", "NUL",
                                              "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
                                              "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" };
    return reserved.contains (stem);
}

juce::String trimDotsAndSpaces (const juce::String& s)
{
    auto isJunk = [] (juce::juce_wchar c) { return c == '.' || juce::CharacterFunctions::isWhitespace (c); };
    int start = 0, end = s.length();
    while (start < end && isJunk (s[start])) ++start;
    while (end > start && isJunk (s[end - 1])) --end;
    return s.substring (start, end);
}
}

juce::var toVar (const PresetData& p)
{
    auto* obj = new juce::DynamicObject();
    juce::var result (obj);
    obj->setProperty ("format", kFormatTag);
    obj->setProperty ("formatVersion", PresetData::kFormatVersion);
    obj->setProperty ("id", p.id);
    obj->setProperty ("name", p.name);
    obj->setProperty ("author", p.author);
    obj->setProperty ("category", p.category);
    obj->setProperty ("description", p.description);
    obj->setProperty ("illustration", p.illustration);

    juce::Array<juce::var> tags;
    for (auto& t : p.tags) tags.add (t);
    obj->setProperty ("tags", tags);

    auto* inst = new juce::DynamicObject();
    inst->setProperty ("id", p.instrumentId);
    inst->setProperty ("folder", p.instrumentFolder);
    obj->setProperty ("instrument", juce::var (inst));

    juce::Array<juce::var> mapping;
    for (auto& m : p.mapping)
    {
        auto* s = new juce::DynamicObject();
        s->setProperty ("path", m.path);
        s->setProperty ("root", m.root);
        s->setProperty ("velocity", m.velocity);
        s->setProperty ("roundRobin", m.roundRobin);
        s->setProperty ("release", m.release);
        mapping.add (juce::var (s));
    }
    obj->setProperty ("mapping", mapping);

    auto* params = new juce::DynamicObject();
    for (auto& [id, value] : p.parameters)
        if (id.isNotEmpty() && std::isfinite (value))
            params->setProperty (id, shortestFloat (value));
    obj->setProperty ("parameters", juce::var (params));

    obj->setProperty ("createdAt", isoDate (p.createdAt));
    obj->setProperty ("modifiedAt", isoDate (p.modifiedAt));
    obj->setProperty ("generator", p.generator.isNotEmpty() ? p.generator : defaultGenerator());

    // Sections written by a newer version go back untouched, but never replace a field this version owns.
    for (auto& nv : p.unknownSections)
        if (! knownKeys().contains (nv.name.toString()))
            obj->setProperty (nv.name, nv.value);
    return result;
}

bool fromVar (const juce::var& v, PresetData& out, juce::String& error)
{
    auto* obj = v.getDynamicObject();
    if (obj == nullptr)
    {
        error = swell::tr ("not a Swell Keys preset (the file is not a JSON object)", "ce n'est pas un preset Swell Keys (le fichier n'est pas un objet JSON)", "no es un preset de Swell Keys (el archivo no es un objeto JSON)");
        return false;
    }
    const auto& tag = v["format"];
    if (! tag.isString() || tag.toString() != kFormatTag)
    {
        error = tag.isVoid() ? swell::tr ("not a Swell Keys preset (no \"format\" tag)", "ce n'est pas un preset Swell Keys (pas de champ \"format\")", "no es un preset de Swell Keys (sin campo \"format\")")
                             : swell::tr ("not a Swell Keys preset (format \"", "ce n'est pas un preset Swell Keys (format \"", "no es un preset de Swell Keys (formato \"") + tag.toString() + "\")";
        return false;
    }

    PresetData p;
    // Missing or 0 = files written before the version field existed: read as version 1.
    p.formatVersion = juce::jmax (1, intProp (v, "formatVersion", 1));
    p.id = stringProp (v, "id").trim();
    p.name = stringProp (v, "name");
    p.author = stringProp (v, "author");
    p.category = stringProp (v, "category");
    p.description = stringProp (v, "description");
    p.illustration = stringProp (v, "illustration");
    p.tags = cleanTags (v["tags"]);

    const auto& inst = v["instrument"];
    if (inst.isString())
        p.instrumentId = inst.toString();
    else if (inst.isObject())
    {
        p.instrumentId = stringProp (inst, "id");
        p.instrumentFolder = stringProp (inst, "folder");
    }

    if (auto* arr = v["mapping"].getArray())
        for (auto& m : *arr)
        {
            if (! m.isObject()) continue;
            PresetData::MappedSample s;
            s.path = stringProp (m, "path");
            if (s.path.isEmpty()) continue;
            s.root = intProp (m, "root", -1);
            s.velocity = intProp (m, "velocity", -1);
            s.roundRobin = intProp (m, "roundRobin", -1);
            s.release = m["release"].isBool() ? (bool) m["release"] : false;
            p.mapping.push_back (s);
        }

    if (auto* params = v["parameters"].getDynamicObject())
        for (auto& nv : params->getProperties())
        {
            if (! isNumber (nv.value)) continue;
            const float f = (float) (double) nv.value;
            if (std::isfinite (f) && nv.name.toString().isNotEmpty())
                p.parameters[nv.name.toString()] = f;
        }

    p.createdAt = parseDate (v["createdAt"]);
    p.modifiedAt = parseDate (v["modifiedAt"]);
    p.generator = stringProp (v, "generator");

    for (auto& nv : obj->getProperties())
        if (! knownKeys().contains (nv.name.toString()))
            p.unknownSections.set (nv.name, nv.value);

    out = std::move (p);
    error.clear();
    return true;
}

bool read (const juce::File& file, PresetData& out, juce::String& error)
{
    if (! file.existsAsFile())
    {
        error = swell::tr ("file not found: ", "fichier introuvable : ", "archivo no encontrado: ") + file.getFullPathName();
        return false;
    }
    if (file.getSize() > kMaxFileBytes)
    {
        error = swell::tr ("file too large to be a preset: ", "fichier trop gros pour être un preset : ", "archivo demasiado grande para ser un preset: ") + file.getFileName();
        return false;
    }
    juce::var parsed;
    const auto result = juce::JSON::parse (file.loadFileAsString(), parsed);
    if (result.failed())
    {
        error = file.getFileName() + swell::tr (": invalid JSON (", " : JSON non valide (", ": JSON no válido (") + result.getErrorMessage() + ")";
        return false;
    }
    if (! fromVar (parsed, out, error))
    {
        error = file.getFileName() + ": " + error;
        return false;
    }
    return true;
}

bool writeAtomically (const juce::File& file, const juce::String& text)
{
    const auto folder = file.getParentDirectory();
    if (! folder.createDirectory().wasOk())
        return false;
    // Unique hidden temporary in the same folder, so the final rename stays on one volume (atomic) and a crash never
    // leaves a half-written preset or a stray file the user preset scan would pick up.
    const auto tmp = folder.getChildFile ("." + file.getFileName() + "." + juce::String::toHexString (juce::Random().nextInt64()) + ".tmp");
    if (tmp.replaceWithText (text, false, false, "\n") && tmp.replaceFileIn (file))
        return true;
    tmp.deleteFile();
    return false;
}

bool write (const juce::File& file, const PresetData& data)
{
    return writeAtomically (file, juce::JSON::toString (toVar (data)));
}

juce::String safeFileName (const juce::String& presetName)
{
    constexpr int kMaxChars = 100, kMaxBytes = 200;   // well under the 255-byte limit, room for " 99.skpreset"
    juce::String s;
    for (auto p = presetName.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        if (c < 0x20 || c == 0x7f || juce::String ("/\\:*?\"<>|").containsChar (c))
            continue;
        s << juce::String::charToString (c);
    }
    s = trimDotsAndSpaces (s);

    if (s.length() > kMaxChars)
        s = s.substring (0, kMaxChars);
    // Cut whole characters (never inside a UTF-8 sequence) until the name fits in kMaxBytes.
    while (s.getNumBytesAsUTF8() > (size_t) kMaxBytes)
        s = s.dropLastCharacters (1);
    s = trimDotsAndSpaces (s);

    if (s.isEmpty())
        return "Preset";
    if (isWindowsReserved (s))
    {
        // "CON" -> "CON_", "nul.txt" -> "nul_.txt": the part before the first dot must change.
        const int dot = s.indexOfChar ('.');
        s = dot < 0 ? s + "_" : s.substring (0, dot).trimEnd() + "_" + s.substring (dot);
    }
    return s;
}
}
