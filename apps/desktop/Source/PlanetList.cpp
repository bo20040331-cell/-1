// SPDX-License-Identifier: AGPL-3.0-only
#include "PlanetList.h"

#include <algorithm>

namespace aurora::desktop
{
PlanetList::Planet* PlanetList::findMutable (const juce::String& id)
{
    const auto it = std::find_if (planets.begin(), planets.end(), [&] (const Planet& p) { return p.id == id; });
    return it != planets.end() ? &*it : nullptr;
}

const PlanetList::Planet* PlanetList::find (const juce::String& id) const
{
    return const_cast<PlanetList*> (this)->findMutable (id);
}

bool PlanetList::isHome (const juce::String& ai) const
{
    return std::any_of (planets.begin(), planets.end(), [&] (const Planet& p) { return p.ai == ai; });
}

juce::String PlanetList::create()
{
    if ((int) planets.size() >= maxPlanets)
        return {};
    planets.push_back ({ juce::Uuid().toString(), {}, {} });
    return planets.back().id;
}

void PlanetList::remove (const juce::String& id)
{
    if (const auto* p = find (id))
    {
        if (p->ai.isNotEmpty())
            sentAway.addIfNotAlreadyThere (p->ai);
        std::erase_if (planets, [&] (const Planet& other) { return other.id == id; });
    }
}

void PlanetList::putIn (const juce::String& id, const juce::String& ai)
{
    auto* planet = findMutable (id);
    if (planet == nullptr || planet->ai == ai || isAurora (ai))
        return;
    if (planet->ai.isNotEmpty())
        sentAway.addIfNotAlreadyThere (planet->ai);
    if (ai.isNotEmpty())
    {
        for (auto& other : planets)
            if (other.ai == ai && ai != "apps")
                other.ai = {};
        sentAway.removeString (ai);
    }
    planet->ai = ai;
}

void PlanetList::rename (const juce::String& id, const juce::String& name)
{
    if (auto* p = findMutable (id))
        p->name = name.trim().substring (0, maxNameLength);
}

bool PlanetList::settle (const juce::StringArray& connectedAis)
{
    bool changed = false;
    for (const auto& ai : connectedAis)
    {
        if (ai.isEmpty() || isAurora (ai) || isHome (ai))
            continue;

        const auto waiting = std::find_if (planets.begin(), planets.end(), [] (const Planet& p) { return p.ai == "apps"; });
        if (ai.startsWith ("app:") && waiting != planets.end())
        {
            waiting->ai = ai;
            sentAway.removeString (ai);
            changed = true;
        }
        else if (! sentAway.contains (ai))
        {
            if (const auto id = create(); id.isNotEmpty())
            {
                findMutable (id)->ai = ai;
                changed = true;
            }
        }
    }
    return changed;
}

juce::String PlanetList::toJson() const
{
    juce::Array<juce::var> list, away;
    for (const auto& p : planets)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", p.id);
        o->setProperty ("ai", p.ai);
        o->setProperty ("name", p.name);
        list.add (juce::var (o));
    }
    for (const auto& ai : sentAway)
        away.add (ai);
    auto* root = new juce::DynamicObject();
    root->setProperty ("planets", list);
    root->setProperty ("sentAway", away);
    return juce::JSON::toString (juce::var (root), true);
}

PlanetList PlanetList::fromJson (const juce::String& text)
{
    PlanetList result;
    const auto root = juce::JSON::parse (text);
    if (const auto* list = root["planets"].getArray())
        for (const auto& v : *list)
        {
            Planet p { v["id"].toString(), v["ai"].toString(), v["name"].toString().substring (0, maxNameLength) };
            if (p.id.isEmpty() || isAurora (p.ai) || result.find (p.id) != nullptr || (int) result.planets.size() >= maxPlanets)
                continue;
            if (p.ai != "apps" && p.ai.isNotEmpty() && result.isHome (p.ai))
                p.ai = {};
            result.planets.push_back (std::move (p));
        }
    if (const auto* away = root["sentAway"].getArray())
        for (const auto& v : *away)
            result.sentAway.addIfNotAlreadyThere (v.toString());
    return result;
}
} // namespace aurora::desktop
