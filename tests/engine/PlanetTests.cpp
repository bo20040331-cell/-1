// SPDX-License-Identifier: AGPL-3.0-only
#include "../../apps/desktop/Source/AgentPlanets.h"
#include "../../apps/desktop/Source/HomeScreen.h"
#include "../../apps/desktop/Source/LightView.h"
#include "../../apps/desktop/Source/PlanetList.h"

#include <catch2/catch_test_macros.hpp>

#include <set>

using namespace aurora::desktop;

TEST_CASE ("Planets: create, put an AI on it, name it, save and load", "[ui][planets]")
{
    PlanetList list;
    const auto a = list.create(), b = list.create();
    REQUIRE (a.isNotEmpty());
    REQUIRE (a != b);
    list.putIn (a, "cloud");
    list.rename (a, juce::String::fromUTF8 ("  小夜  "));
    CHECK (list.find (a)->name == juce::String::fromUTF8 ("小夜"));

    list.putIn (b, "cloud");   // one AI, one planet: it moves
    CHECK (list.find (a)->ai.isEmpty());
    CHECK (list.find (b)->ai == "cloud");

    const auto loaded = PlanetList::fromJson (list.toJson());
    REQUIRE (loaded.get().size() == 2);
    CHECK (loaded.find (a)->name == juce::String::fromUTF8 ("小夜"));
    CHECK (loaded.find (b)->ai == "cloud");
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

TEST_CASE ("Planets: Aurora is the one big planet, never a small one", "[ui][planets]")
{
    // The helper inside AURORA and the brain are one Aurora to the user.
    PlanetList list;
    CHECK_FALSE (list.settle ({ "brain", "local" }));
    CHECK (list.settle ({ "brain", "local", "app:claude" }));
    REQUIRE (list.get().size() == 1);
    CHECK (list.get()[0].ai == "app:claude");
    for (const char* aurora : { "brain", "local" })
    {
        list.putIn (list.get()[0].id, aurora);
        CHECK (list.get()[0].ai == "app:claude");
    }

    // Saved by a version that made it a small planet.
    const auto old = PlanetList::fromJson (R"({"planets":[{"id":"1","ai":"brain"},{"id":"3","ai":"local","name":"x"},{"id":"2","ai":"app:claude"}]})");
    REQUIRE (old.get().size() == 1);
    CHECK (old.get()[0].ai == "app:claude");
}

TEST_CASE ("Start screen: the big planet shows whether Aurora is connected", "[ui][planets]")
{
    const juce::ScopedJuceInitialiser_GUI gui;
    HomeScreen home;
    for (const auto size : { juce::Point<int> (1400, 860), juce::Point<int> (800, 520) })
        home.setSize (size.x, size.y);
    CHECK (home.getBrainLine().contains (juce::String::fromUTF8 ("还没接上")));
    const auto dim = home.getOrb().getAlpha();
    for (const auto [p, words] : { std::pair (AuroraPresence::waking, "正在醒来"), std::pair (AuroraPresence::commandsOnly, "还不能即兴") })
    {
        home.setState (ParticleOrb::State::rest, p);
        CHECK (home.getBrainLine().contains (juce::String::fromUTF8 (words)));
        CHECK (home.getOrb().getAlpha() > dim);
    }
    CHECK (auroraPresence (false, false, false) == AuroraPresence::away);
    CHECK (auroraPresence (false, false, true) == AuroraPresence::commandsOnly);
    CHECK (auroraPresence (false, true, true) == AuroraPresence::waking);
    CHECK (auroraPresence (true, true, true) == AuroraPresence::here);
    home.setState (ParticleOrb::State::rest, AuroraPresence::here);
    CHECK (home.getBrainLine().contains (juce::String::fromUTF8 ("已接上")));
    CHECK (home.getOrb().getAlpha() > dim);
    home.setState (ParticleOrb::State::rest, AuroraPresence::away);
    CHECK (juce::exactlyEqual (home.getOrb().getAlpha(), dim));
}

TEST_CASE ("Start screen: one line says who is connected; the button is there while somebody is missing", "[ui][planets][stay]")
{
    const juce::ScopedJuceInitialiser_GUI gui;
    HomeScreen home;
    home.setVisible (true);
    int pressed = 0;
    home.onConnect = [&pressed] { ++pressed; };
    CHECK_FALSE (home.getConnectButton().isVisible());
    const auto line = juce::String::fromUTF8 ("已接上：Aurora　连不上：Magenta（这台电脑上找不到它的程式）");
    for (const auto size : { juce::Point<int> (1600, 900), juce::Point<int> (800, 520) })
    {
        home.setSize (size.x, size.y);
        home.setConnections (line, true);
        REQUIRE (home.getConnectButton().isVisible());
        CHECK (home.getConnectionLine() == line);
        CHECK (home.getLocalBounds().contains (home.getConnectButton().getBounds()));
        // Nothing lies over it: a click arrives at the button.
        CHECK (home.getComponentAt (home.getConnectButton().getBounds().getCentre()) == &home.getConnectButton());
    }
    home.getConnectButton().onClick();
    CHECK (pressed == 1);
    home.setConnections (juce::String::fromUTF8 ("都接上了：Aurora、Magenta"), false);
    CHECK_FALSE (home.getConnectButton().isVisible());
}

TEST_CASE ("Planets: random looks that stay the same, scattered without overlap", "[ui][planets]")
{
    const auto look = [] (juce::int64 seed) { return ParticleOrb::Style::planet (seed); };
    std::set<juce::uint32> colours;
    for (int i = 0; i < 40; ++i)
    {
        const auto s = look (i), again = look (i);
        CHECK (s.deep == again.deep);
        REQUIRE (s.rings.size() == again.rings.size());
        CHECK (juce::exactlyEqual (s.rings[0].roll, again.rings[0].roll));
        for (const auto& r : s.rings)
            CHECK ((r.size > 0.9f && r.size < 1.3f));   // fits the picture
        colours.insert (s.middle.getARGB());
    }
    CHECK (colours.size() > 20);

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

TEST_CASE ("Planets: a click on the globe reaches the planet, not its picture", "[ui][planets]")
{
    const juce::ScopedJuceInitialiser_GUI gui;
    AgentSky sky;
    sky.setVisible (true);
    sky.setSize (900, 400);
    sky.setAgents ({ { "one", "cloud", "One", {}, true } });
    auto& planet = *sky.getPlanets().front();
    const auto globe = planet.getBounds().withTrimmedBottom (PlanetButton::labelHeight).getCentre();
    CHECK (sky.getComponentAt (globe) == &planet);
}

TEST_CASE ("Improvisation studio: the same planets as the start screen, none on another", "[ui][planets]")
{
    const juce::ScopedJuceInitialiser_GUI gui;
    auto instrument = std::make_unique<aurora::jam::LightInstrument>();
    LightView studio (*instrument);
    HomeScreen home;
    for (const auto size : { juce::Point<int> (1456, 820), juce::Point<int> (1000, 640) })
        for (const int count : { 0, 1, 2, 3, 5, 8 })
        {
            home.setSize (size.x, size.y);
            studio.setSize (size.x, size.y);
            std::vector<AgentInfo> agents { { "off", "cloud", "off", {}, false } };
            for (int i = 0; i < count; ++i)
                agents.push_back ({ "p" + juce::String (i), "app:" + juce::String (i), "AI", {}, true });
            home.setAgents (agents);
            studio.setAgents (agents);
            INFO (size.x << " x " << size.y << ", " << count << " planets");
            REQUIRE ((int) studio.getPlanets().size() == count);
            CHECK (home.getPlanets().size() == studio.getPlanets().size());
            int overlaps = 0;
            const auto globe = [] (const juce::Component& c) { return c.getBounds().withTrimmedBottom (PlanetButton::labelHeight).reduced (6); };
            for (size_t i = 0; i < studio.getPlanets().size(); ++i)
            {
                overlaps += globe (*studio.getPlanets()[i]).intersects (studio.getOrb().getBounds().reduced (studio.getOrb().getWidth() / 6));
                for (size_t j = 0; j < i; ++j)
                    overlaps += globe (*studio.getPlanets()[i]).intersects (globe (*studio.getPlanets()[j]));
            }
            CHECK (overlaps == 0);
        }
}
