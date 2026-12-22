// SPDX-License-Identifier: AGPL-3.0-only
#include "../../apps/desktop/Source/AgentPlanets.h"
#include "../../apps/desktop/Source/PlanetList.h"

#include <catch2/catch_test_macros.hpp>

using namespace aurora::desktop;

TEST_CASE ("Planets: create, put an AI on it, name it, save and load", "[ui][planets]")
{
    PlanetList list;
    const auto a = list.create(), b = list.create();
    REQUIRE (a.isNotEmpty());
    REQUIRE (a != b);
    list.putIn (a, "brain");
    list.rename (a, juce::String::fromUTF8 ("  小夜  "));
    CHECK (list.find (a)->name == juce::String::fromUTF8 ("小夜"));

    list.putIn (b, "brain");   // one AI, one planet: it moves
    CHECK (list.find (a)->ai.isEmpty());
    CHECK (list.find (b)->ai == "brain");

    const auto loaded = PlanetList::fromJson (list.toJson());
    REQUIRE (loaded.get().size() == 2);
    CHECK (loaded.find (a)->name == juce::String::fromUTF8 ("小夜"));
    CHECK (loaded.find (b)->ai == "brain");
    CHECK (PlanetList::fromJson ("not json").get().empty());
    CHECK (PlanetList::fromJson (R"({"planets":[{"ai":"x"},7,{"id":"1"},{"id":"1"}]})").get().size() == 1);
}

TEST_CASE ("Planets: a connected AI gets a planet, unless the user removed it", "[ui][planets]")
{
    PlanetList list;
    CHECK (list.settle ({ "cloud" }));
    CHECK_FALSE (list.settle ({ "cloud" }));
    REQUIRE (list.get().size() == 1);

    const auto waiting = list.create();
    list.putIn (waiting, "apps");
    list.rename (waiting, "Coder");
    CHECK (list.settle ({ "cloud", "app:codex" }));   // moves in where an app was expected
    CHECK (list.get().size() == 2);
    CHECK (list.find (waiting)->ai == "app:codex");
    CHECK (list.find (waiting)->name == "Coder");

    list.remove (waiting);
    CHECK_FALSE (list.settle ({ "cloud", "app:codex" }));
    CHECK_FALSE (PlanetList (PlanetList::fromJson (list.toJson())).settle ({ "app:codex" }));

    const auto again = list.create();
    list.putIn (again, "app:codex");   // asked for again
    list.putIn (again, "");            // and taken out: it does not come back by itself
    CHECK_FALSE (list.settle ({ "app:codex" }));

    for (int i = 0; i < 100; ++i)
        (void) list.create();
    CHECK ((int) list.get().size() == PlanetList::maxPlanets);
}

TEST_CASE ("Planets: random looks that stay the same, scattered without overlap", "[ui][planets]")
{
    const auto same = [] (const juce::Image& x, const juce::Image& y)
    {
        for (int i = 0; i < x.getWidth(); ++i)
            for (int j = 0; j < x.getHeight(); ++j)
                if (x.getPixelAt (i, j) != y.getPixelAt (i, j))
                    return false;
        return true;
    };
    CHECK (same (PlanetButton::makePlanet ("one", 64), PlanetButton::makePlanet ("one", 64)));
    CHECK_FALSE (same (PlanetButton::makePlanet ("one", 64), PlanetButton::makePlanet ("two", 64)));

    const juce::ScopedJuceInitialiser_GUI gui;
    for (const auto size : { juce::Point<int> (1240, 420), juce::Point<int> (800, 170) })
        for (const int count : { 1, 5, PlanetList::maxPlanets })
        {
            AgentSky sky;
            sky.setSize (size.x, size.y);
            std::vector<AgentInfo> agents;
            for (int i = 0; i < count; ++i)
                agents.push_back ({ "planet-" + juce::String (i), {}, "p", {}, false });
            sky.setAgents (agents);
            REQUIRE ((int) sky.getPlanets().size() == count);
            int overlaps = 0, outside = 0;
            for (size_t i = 0; i < sky.getPlanets().size(); ++i)
            {
                const auto r = sky.getPlanets()[i]->getBounds();
                outside += r.isEmpty() || ! sky.getLocalBounds().contains (r);
                for (size_t j = 0; j < i; ++j)
                    overlaps += r.intersects (sky.getPlanets()[j]->getBounds());
            }
            INFO (size.x << " x " << size.y << ", " << count << " planets");
            CHECK (outside == 0);
            CHECK (overlaps == 0);
        }
}
