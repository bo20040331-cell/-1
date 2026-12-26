// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/StayConnected.h"

#include <catch2/catch_test_macros.hpp>

#include <functional>

using namespace aurora::agent;
using State = StayConnected::State;

namespace
{
    /** A player whose program behaves as the test wants, second by second. */
    struct World
    {
        StayConnected keeper { 60.0 };
        std::function<bool (double secondsSinceStart)> connects = [] (double s) { return s >= 4.0; };
        std::function<bool (double secondsSinceStart)> lives = [] (double) { return true; };
        double now = 100.0, startedAt = -1.0;
        int starts = 0;

        void run (int seconds)
        {
            for (int i = 0; i < seconds; ++i, now += 1.0)
            {
                const bool running = startedAt >= 0.0 && lives (now - startedAt);
                if (keeper.update (now, running && connects (now - startedAt), running))
                {
                    ++starts;
                    startedAt = now;
                }
            }
        }
    };
}

TEST_CASE ("A player is started once and left alone while it is here", "[agent][stay]")
{
    World w;
    w.run (3);
    CHECK (w.keeper.getState() == State::connecting);
    w.run (3600);
    CHECK (w.keeper.getState() == State::here);
    CHECK (w.starts == 1);
}

TEST_CASE ("A player that ends comes back by itself", "[agent][stay]")
{
    World w;
    w.run (100);
    w.startedAt = -1.0;   // its program ended
    w.run (12);           // soon, not after a long wait
    CHECK (w.keeper.getState() == State::here);
    CHECK (w.starts == 2);
}

TEST_CASE ("A player started by hand gets time to come back before AURORA starts another", "[agent][stay]")
{
    StayConnected keeper (60.0);
    CHECK_FALSE (keeper.update (0.0, true, false));
    for (int s = 1; s < 14; ++s)
        CHECK_FALSE (keeper.update (s, false, false));
    CHECK_FALSE (keeper.update (14.0, true, false));
    int starts = 0;
    for (int s = 15; s < 40; ++s)
        starts += keeper.update (s, false, starts > 0) ? 1 : 0;
    CHECK (starts == 1);
}

TEST_CASE ("A player that reconnects by itself is not started twice", "[agent][stay]")
{
    World w;
    w.run (100);
    const auto lost = w.now;
    w.connects = [&w, lost] (double) { return w.now > lost + 30.0; };
    w.run (20);
    CHECK (w.keeper.getState() == State::connecting);
    w.run (100);
    CHECK (w.keeper.getState() == State::here);
    CHECK (w.starts == 1);
}

TEST_CASE ("A player that runs but never connects is started again, and the user hears of it", "[agent][stay]")
{
    World w;
    w.connects = [] (double) { return false; };
    w.run (62);
    CHECK (w.starts == 2);
    CHECK (w.keeper.getState() == State::connecting);
    w.run (200);
    CHECK (w.keeper.getState() == State::failing);
    w.connects = [] (double s) { return s >= 1.0; };
    w.run (120);
    CHECK (w.keeper.getState() == State::here);
}

TEST_CASE ("A program that ends at once is tried less and less often, but never given up", "[agent][stay]")
{
    World w;
    w.lives = [] (double s) { return s < 1.0; };
    w.run (120);
    CHECK (w.keeper.getState() == State::failing);
    CHECK (w.starts >= 4);
    CHECK (w.starts <= 7);
    const auto before = w.starts;
    w.run (3600);
    CHECK (w.starts > before + 5);
    CHECK (w.starts < before + 20);
}

TEST_CASE ("A program that connects for a moment and ends again does not start in a circle", "[agent][stay]")
{
    World w;
    w.connects = [] (double s) { return s >= 1.0; };
    w.lives = [] (double s) { return s < 5.0; };
    w.run (600);
    CHECK (w.starts <= 30);
}

TEST_CASE ("Connect now: at once after failures, but nothing is thrown away that is just starting", "[agent][stay]")
{
    World w;
    w.lives = [] (double s) { return s < 1.0; };
    w.run (300);
    const auto before = w.starts;
    w.lives = [] (double) { return true; };
    w.startedAt = -1.0;   // the last one has ended; from now on they live
    w.keeper.connectNow (w.now);
    w.run (2);
    CHECK (w.starts == before + 1);
    CHECK (w.keeper.getState() == State::connecting);
    for (int i = 0; i < 3; ++i)
    {
        w.keeper.connectNow (w.now);   // an impatient user
        w.run (1);
    }
    CHECK (w.starts == before + 1);
    w.run (10);
    CHECK (w.keeper.getState() == State::here);
    w.keeper.connectNow (w.now);
    w.run (5);
    CHECK (w.starts == before + 1);
}

TEST_CASE ("Connect now ends a program that hangs", "[agent][stay]")
{
    World w;
    w.connects = [] (double) { return false; };
    w.run (40);
    CHECK (w.starts == 1);
    w.keeper.connectNow (w.now);
    w.run (1);
    CHECK (w.starts == 2);
}

TEST_CASE ("Switched off nobody is started; switched on again they get their time", "[agent][stay]")
{
    World w;
    w.run (100);
    w.keeper.switchOff();
    CHECK (w.keeper.getState() == State::off);
    w.keeper.connectNow (w.now);
    CHECK (w.keeper.getState() == State::off);
    w.now += 1000.0;
    const auto on = w.now;
    w.connects = [&w, on] (double) { return w.now > on + 5.0; };   // the program was running all along
    w.run (30);
    CHECK (w.keeper.getState() == State::here);
    CHECK (w.starts == 1);
}

TEST_CASE ("The band's line says who is here, who is coming and who is not, and why", "[agent][stay]")
{
    CHECK (describeBand ({}).empty());
    CHECK (describeBand ({ { "Aurora", State::here, {} }, { "Magenta", State::here, "old news" } }) == "都接上了：Aurora、Magenta");
    CHECK (describeBand ({ { "Aurora", State::here, {} }, { "Magenta", State::connecting, {} }, { "史丹佛", State::failing, "找不到程式" } })
           == "已接上：Aurora　正在连：Magenta　连不上：史丹佛（找不到程式）");
    CHECK (describeBand ({ { "Magenta", State::off, "AI 连线关着" } }) == "没有连：Magenta（AI 连线关着）");
}
