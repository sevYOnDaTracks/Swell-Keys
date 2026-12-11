#include "DisplayNames.h"
#include "BinaryData.h"

namespace swellkeys
{
juce::String titleCase (const juce::String& s)
{
    auto words = juce::StringArray::fromTokens (s, " ", "");
    for (auto& w : words)
        if (w.isNotEmpty() && juce::CharacterFunctions::isLowerCase (w[0]))
            w = w.substring (0, 1).toUpperCase() + w.substring (1);
    return words.joinIntoString (" ");
}

void DisplayNames::merge (const juce::var& json)
{
    if (auto* c = json.getProperty ("categories", {}).getDynamicObject())
        for (auto& p : c->getProperties()) categories.set (p.name.toString(), p.value.toString());
    if (auto* c = json.getProperty ("instruments", {}).getDynamicObject())
        for (auto& p : c->getProperties()) instruments.set (p.name.toString(), p.value.toString());
    if (auto* c = json.getProperty ("descriptions", {}).getDynamicObject())
        for (auto& p : c->getProperties()) descriptions.set (p.name.toString(), p.value.toString());
    if (auto* c = json.getProperty ("tags", {}).getDynamicObject())
        for (auto& p : c->getProperties())
        {
            juce::StringArray t;
            if (auto* arr = p.value.getArray()) for (auto& v : *arr) t.add (v.toString());
            tagMap[p.name.toString()] = t;
        }
}

void DisplayNames::loadBuiltIn()
{
    merge (juce::JSON::parse (juce::String::createStringFromData (BinaryData::display_names_json, BinaryData::display_names_jsonSize)));
}

void DisplayNames::loadOverrides (const juce::File& root)
{
    auto f = root.getChildFile ("swellkeys_metadata.json");
    if (f.existsAsFile())
        merge (juce::JSON::parse (f));
}

juce::String DisplayNames::category (const juce::String& folder) const
{
    auto v = categories[folder];
    return v.isNotEmpty() ? v : titleCase (folder);
}

juce::String DisplayNames::instrument (const juce::String& id, const juce::String& folder) const
{
    auto v = instruments[id];
    return v.isNotEmpty() ? v : titleCase (folder);
}

juce::StringArray DisplayNames::tags (const juce::String& id) const
{
    auto it = tagMap.find (id);
    return it != tagMap.end() ? it->second : juce::StringArray();
}

juce::String DisplayNames::description (const juce::String& id) const { return descriptions[id]; }
}
