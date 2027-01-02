// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/OperationLog.h"

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace aurora;
using agent::Json;
using agent::OperationLog;

namespace
{
    struct SetTo final : commands::Command
    {
        SetTo (Json& w, double v, bool forgets = false) : where (w), value (v), forgetful (forgets) {}
        std::string getName() const override         { return "set"; }
        std::string getDescription() const override  { return "Set"; }
        core::Result validate() const override       { return core::Result::ok(); }
        core::Result apply() override                { old = where; where = value; return core::Result::ok(); }
        void revert() override                       { if (! forgetful) where = old; }
        Json& where; double value; bool forgetful; Json old;
    };

    struct Desk
    {
        Json project { { "tempo_bpm", 120.0 } };
        commands::CommandBus bus;
        std::vector<Json> lines;
        OperationLog log;
        Desk()
        {
            log.open ([this] (const std::string& l) { REQUIRE (l.find ('\n') == std::string::npos); lines.push_back (Json::parse (l)); },
                      [] { return std::string ("2027-01-02T16:00:00+08:00"); }, "abc", "AURORA");
            bus.addListener ([this] { log.historyMoved (bus, [this] { return project; }); });
        }
        void run (double tempo, bool forgets = false)
        {
            const auto before = project;
            const auto from = bus.getHistoryPosition();
            log.proposed ({ { "steps", 1 } });
            REQUIRE (bus.execute (std::make_unique<SetTo> (project["tempo_bpm"], tempo, forgets)).wasOk());
            agent::ExecutionReport r;
            r.succeeded = true;
            r.stepsApplied = 1;
            log.ran (r, before, project, from, bus.getHistoryPosition());
        }
    };
}

TEST_CASE ("Record: what was done, with the values before and after, and that it was taken back", "[agent][record]")
{
    Desk d;
    d.log.setBrain ("service.py 12345678");
    d.log.setTurn ("brain", "速度改成 90", { { "action", "set_tempo" }, { "trace", { { "id", "t1" }, { "ms", 900 }, { "heard", "音很密" } } } });
    d.run (90.0);
    REQUIRE (d.lines.size() == 1);
    const auto did = d.lines[0];
    CHECK (did["kind"] == "command");
    CHECK (did["ok"] == true);
    CHECK (did["check"] == "passed");
    CHECK (did["applied"] == true);
    CHECK (did["by"] == "brain");
    CHECK (did["brain"] == "service.py 12345678");
    CHECK (did["said"] == "速度改成 90");
    CHECK (did["heard"] == "音很密");
    CHECK (did["trace"]["id"] == "t1");
    CHECK_FALSE (did["answer"].contains ("trace"));
    CHECK (did["before"] == Json { { "tempo_bpm", 120.0 } });
    CHECK (did["after"] == Json { { "tempo_bpm", 90.0 } });

    REQUIRE (d.bus.undo().wasOk());
    REQUIRE (d.bus.redo().wasOk());
    REQUIRE (d.bus.undo().wasOk());
    REQUIRE (d.lines.size() == 4);
    CHECK (d.lines[1]["kind"] == "undo");
    CHECK (d.lines[1]["ref"] == did["id"]);
    CHECK (d.lines[1]["restored"] == true);
    CHECK (d.lines[1]["state_after"] == did["state_before"]);
    CHECK (d.lines[2]["kind"] == "redo");
    CHECK (d.lines[2]["ok"] == true);
    CHECK (d.lines[2]["state_after"] == did["state_after"]);
    CHECK (d.lines[3]["kind"] == "undo");
    CHECK (d.lines[3]["id"] != d.lines[1]["id"]);
}

TEST_CASE ("Record: undo that does not bring everything back is a failure; the user's own steps are not written down", "[agent][record]")
{
    Desk d;
    REQUIRE (d.bus.execute (std::make_unique<SetTo> (d.project["tempo_bpm"], 100.0)).wasOk());
    REQUIRE (d.bus.undo().wasOk());
    CHECK (d.lines.empty());

    d.log.setTurn ("aurora", "tempo 90");
    d.run (90.0, true);
    REQUIRE (d.bus.undo().wasOk());
    REQUIRE (d.lines.size() == 2);
    CHECK (d.lines[1]["ok"] == false);
    CHECK (d.lines[1]["restored"] == false);

    // Undone, then something else by hand: that is no redo of it.
    REQUIRE (d.bus.execute (std::make_unique<SetTo> (d.project["tempo_bpm"], 70.0)).wasOk());
    REQUIRE (d.bus.undo().wasOk());
    d.bus.clearHistory();
    CHECK (d.lines.size() == 2);
}

TEST_CASE ("Record: failures stay in it, talk does not", "[agent][record]")
{
    Desk d;
    d.log.setTurn ("brain", "今天好累", { { "action", "chat" }, { "reply", "辛苦了" }, { "trace", { { "id", "t2" } } } });
    d.log.talked();
    d.log.broke ("Too long");
    for (const auto& l : d.lines)
    {
        CHECK (l.dump().find ("好累") == std::string::npos);
        CHECK (l.dump().find ("辛苦") == std::string::npos);
    }
    CHECK (d.lines[0]["trace"]["id"] == "t2");
    CHECK (d.lines[1]["ok"] == false);

    d.log.setTurn ("brain", "删掉第九轨", { { "action", "delete_track" } });
    d.log.refused (nullptr, "No track 9");
    CHECK (d.lines.back()["check"] == "failed");
    CHECK (d.lines.back()["error"] == "No track 9");

    d.log.setTurn ("brain", "速度 90");
    d.log.proposed ({ { "steps", 1 } });
    d.log.setTurn ("aurora", "算了");
    d.log.left ("The user did not want it");
    CHECK (d.lines.back()["said"] == "速度 90");   // of the plan, not of the words that ended it
    CHECK (d.lines.back()["by"] == "brain");
    CHECK (d.lines.back()["applied"] == false);
    const auto count = d.lines.size();
    d.log.left ("again");
    CHECK (d.lines.size() == count);

    agent::ExecutionReport r;
    r.error = "Step 2 failed";
    r.failedStep = 1;
    d.log.setTurn ("brain", "速度 90 再删第九轨");
    d.log.proposed ({ { "steps", 2 } });
    d.log.ran (r, d.project, d.project, 1, 1);
    CHECK (d.lines.back()["ok"] == false);
    CHECK (d.lines.back()["failed_step"] == 2);
    CHECK (d.lines.back()["before"] == Json::object());

    d.log.setTurn ("aurora", "undo");
    d.log.pressed ("undo", core::Result::fail ("nothing there"));
    CHECK (d.lines.back()["button"] == "undo");
    CHECK (d.lines.back()["ok"] == false);

    d.log.listened ("hands", 9.5, core::Result::fail ("Too short"), {});
    CHECK (d.lines.back()["seconds"] == 9.5);
    d.log.listened ("hands", 17.0, core::Result::ok(), "音很密");
    d.log.setTurn ("brain", "大聲一點", { { "action", "x" } });
    d.log.refused (nullptr, "no");
    CHECK (d.lines.back()["heard"] == "音很密");   // also when the brain does not say so itself
    d.log.setBrain ("service.py 1");
    d.log.setTurn ("Claude", {});
    d.log.refused (nullptr, "no");
    CHECK_FALSE (d.lines.back().contains ("heard"));   // another AI did not hear it
    CHECK_FALSE (d.lines.back().contains ("brain"));
}

TEST_CASE ("Record: the difference between two readings", "[agent][record]")
{
    Json p { { "playhead_beat", 3.5 }, { "playing", true }, { "tempo_bpm", 120.0 } };
    p["tracks"] = Json::array ({ Json { { "name", "鼓" }, { "volume_db", 0.0 } }, Json { { "name", "贝斯" }, { "volume_db", -3.0 } } });
    p["midi_clips"] = Json::array ({ Json { { "clip_id", 77 }, { "track", 1 } } });
    const auto a = OperationLog::reading (p, nullptr);
    p["playhead_beat"] = 9.0;
    p["midi_clips"][0]["clip_id"] = 78;
    CHECK (OperationLog::reading (p, nullptr) == a);

    p["tracks"][1]["volume_db"] = -6.0;
    auto d = OperationLog::compare (a, OperationLog::reading (p, nullptr));
    CHECK (d.before == Json { { "tracks/2/volume_db", -3.0 } });
    CHECK (d.after == Json { { "tracks/2/volume_db", -6.0 } });

    p["tracks"].erase (1);
    d = OperationLog::compare (a, OperationLog::reading (p, nullptr));
    CHECK (d.before["tracks"].size() == 2);
    CHECK (d.after["tracks"].size() == 1);

    auto notes = Json::array();
    for (int i = 0; i < 3000; ++i) notes.push_back (Json::array ({ 60, i, 1 }));
    d = OperationLog::compare (a, OperationLog::reading (p, { { "tracks", notes } }));
    CHECK (d.after["notes"]["size"] == 3000);   // not the whole song in every line
    CHECK (d.before["notes"].is_null());
}
