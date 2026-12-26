// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_core/juce_core.h>

#include <vector>

namespace aurora::desktop
{
/** The user's planets: which AI lives on each, and what the user calls it.
    An AI key is "cloud", "apps" (any AI app that comes) or "app:<name>";
    an empty key is an empty planet. One AI lives on one planet.
    Aurora itself is not in this list: its brain ("brain") and the helper inside
    AURORA ("local") are both the one big planet. */
class PlanetList
{
public:
    struct Planet { juce::String id, ai, name; };
    /** What lives on the big planet and never gets a small one. */
    static bool isAurora (const juce::String& ai) { return ai == "brain" || ai == "local"; }
    static constexpr int maxPlanets = 24, maxNameLength = 24;

    const std::vector<Planet>& get() const noexcept { return planets; }
    const Planet* find (const juce::String& id) const;

    /** A new, empty planet; returns its id, or an empty string when the sky is full. */
    juce::String create();
    /** Its AI stays connected, but does not get a planet again by itself. */
    void remove (const juce::String& id);
    /** Puts an AI on a planet; if it lived on another one, that one is empty now. */
    void putIn (const juce::String& id, const juce::String& ai);
    void rename (const juce::String& id, const juce::String& name);

    /** Gives every connected AI that has no planet one: a planet waiting for an
        AI app first, else a new one. Returns whether anything changed. */
    bool settle (const juce::StringArray& connectedAis);

    juce::String toJson() const;
    /** Unreadable text gives an empty list; bad entries are skipped, and so are
        the small planets older versions gave Aurora. */
    static PlanetList fromJson (const juce::String&);

private:
    Planet* findMutable (const juce::String& id);
    bool isHome (const juce::String& ai) const;

    std::vector<Planet> planets;
    juce::StringArray sentAway;   ///< AIs whose planet the user removed
};
} // namespace aurora::desktop
