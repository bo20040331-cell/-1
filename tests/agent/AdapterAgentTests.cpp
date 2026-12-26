// SPDX-License-Identifier: AGPL-3.0-only
// What AURORA makes of its own small assistant's answers. No model needed.

#include "aurora/agent/AdapterAgent.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace aurora;
using agent::Json;
using core::Result;
namespace adapter = agent::adapter;

namespace
{
    using P = agent::ParameterType;

    agent::ToolRegistry tools()
    {
        agent::ToolRegistry r;
        const auto add = [&r] (const char* name, std::vector<agent::ToolParameter> parameters)
        {
            agent::Tool t;
            t.spec.name = name;
            t.spec.description = name;
            t.spec.parameters = std::move (parameters);
            t.makeCommand = [] (const Json&, std::unique_ptr<commands::Command>&) { return Result::ok(); };
            REQUIRE (r.add (std::move (t)).wasOk());
        };
        const agent::ToolParameter track { "track", P::integer, "", false, 1.0, std::nullopt, {} };
        const auto number = [] (const char* n, bool required) { return agent::ToolParameter { n, P::number, "", required, std::nullopt, std::nullopt, {} }; };
        add ("delete_track", { track });
        add ("delete_clip", { number ("clip", true) });
        add ("duplicate_clip", { track, number ("clip", false) });
        add ("set_track_volume", { track, number ("db", true) });
        add ("set_track_pan", { track, number ("pan", true) });
        add ("set_track_mute", { track, { "muted", P::boolean, "", true, std::nullopt, std::nullopt, {} } });
        add ("set_instrument", { track, { "instrument", P::string, "", true, std::nullopt, std::nullopt, {} } });
        add ("set_tempo", { number ("bpm", false), number ("change_bpm", false) });
        add ("set_master_volume", { number ("db", false), number ("change_db", false) });
        add ("add_track", { { "kind", P::string, "", false, std::nullopt, std::nullopt, {} } });
        add ("add_midi_clip", { track, number ("start_beat", true), number ("length_beats", true) });
        return r;
    }

    Json project()
    {
        return { { "tempo_bpm", 90.0 },
                 { "tracks", { { { "name", "GPT bass" }, { "instrument", "Bass" }, { "volume_db", -6.0 }, { "pan", -0.5 } },
                               { { "name", "Drums" }, { "instrument", "Drum Kit" }, { "volume_db", 0.0 }, { "pan", 0.0 } },
                               { { "name", "Verse" }, { "instrument", "Piano" }, { "volume_db", 0.0 }, { "pan", 0.0 } },
                               { { "name", "吉他" }, { "instrument", "" }, { "volume_db", 0.0 }, { "pan", 0.0 } } } } };
    }

    Result ask (const char* answer, const char* request, agent::Plan& plan) { return adapter::toPlan (answer, request, tools(), project(), plan); }

    Json arguments (const char* answer, const char* request)
    {
        agent::Plan plan;
        const auto r = ask (answer, request, plan);
        INFO (r.getError());
        REQUIRE (r.wasOk());
        REQUIRE (plan.steps.size() == 1);
        return plan.steps[0].arguments;
    }
}

TEST_CASE ("Own assistant: the prompt carries the real tracks and tempo", "[agent][adapter]")
{
    CHECK (adapter::fillSystemPrompt ("T:{tracks} S:{tempo}", project()) == "T:1 GPT bass、2 Drums、3 Verse、4 吉他 S:90");
    CHECK (adapter::fillSystemPrompt ("{tracks}", nullptr) == "没有音轨");
}

TEST_CASE ("Own assistant: it never guesses which track", "[agent][adapter]")
{
    agent::Plan plan;
    // The model chose track 3 for "delete that one".
    const auto r = ask (R"({"action": "delete_track", "params": {"track": 3}})", "把那個刪掉", plan);
    REQUIRE (r.failed());
    CHECK (r.getError().find ("哪一轨") != std::string::npos);
    CHECK (plan.steps.empty());
    CHECK (ask (R"({"action": "set_track_volume", "params": {"track": 1, "volume_db": -3}})", "主唱小聲一點", plan).failed());
}

TEST_CASE ("Own assistant: it asks before deleting what the user did not ask to delete", "[agent][adapter]")
{
    agent::Plan plan;
    for (const char* request : { "鼓太吵了", "drums please", "鼓" })
    {
        const auto r = ask (R"({"action": "delete_track", "params": {"track": 2}})", request, plan);
        REQUIRE (r.failed());
        CHECK (r.getError().find ("删掉") != std::string::npos);
    }
    for (const char* request : { "把鼓删掉", "刪掉鼓", "不要鼓了", "Delete the drums" })
        CHECK (arguments (R"({"action": "delete_track", "params": {"track": 1}})", request).at ("track") == 2);
    CHECK (ask (R"({"action": "delete_track", "params": {}})", "删掉那个", plan).failed());   // which one?

    // The model does not see the clips: a clip's number must be the user's own.
    CHECK (ask (R"({"action": "delete_clip", "params": {"clip": 12}})", "把那段删掉", plan).failed());
    CHECK (ask (R"({"action": "delete_clip", "params": {"clip": 12}})", "删掉片段 123", plan).failed());
    CHECK (ask (R"({"action": "delete_clip", "params": {}})", "删掉片段 12", plan).failed());
    CHECK (arguments (R"({"action": "delete_clip", "params": {"clip": 12}})", "删掉片段 12").at ("clip") == 12);
    const auto again = arguments (R"({"action": "duplicate_clip", "params": {"clip": 12}})", "把贝斯再重复一次");
    CHECK (again.at ("track") == 1);
    CHECK_FALSE (again.contains ("clip"));
}

TEST_CASE ("Own assistant: the named track wins over the model's number", "[agent][adapter]")
{
    agent::Plan plan;
    REQUIRE (ask (R"({"action": "set_track_pan", "params": {"track": 3, "pan": -20}})", "吉他往左一點", plan).wasOk());
    CHECK (plan.steps[0].arguments.at ("track") == 4);
    CHECK (std::abs (plan.steps[0].arguments.at ("pan").get<double>() + 0.2) < 1.0e-9);
    CHECK (plan.steps[0].explanation == "第 4 轨 吉他，照你说的名字，pan -0.2");

    CHECK (arguments (R"({"action": "delete_track", "params": {"track": 1}})", "把第二軌刪掉").at ("track") == 2);
    CHECK (arguments (R"({"action": "delete_track", "params": {"track": 2}})", "delete track 2").at ("track") == 2);
    CHECK (arguments (R"({"action": "set_track_mute", "params": {"track": 1}})", "鋼琴靜音") == Json { { "track", 3 }, { "muted", true } });
}

TEST_CASE ("Own assistant: a bit quieter starts from the level now", "[agent][adapter]")
{
    CHECK (arguments (R"({"action": "set_track_volume", "params": {"track": 1, "volume_db": -3}})", "把貝斯小聲一點").at ("db") == -9.0);
    CHECK (arguments (R"({"action": "set_track_volume", "params": {"track": 1, "volume_db": -3}})", "貝斯調到 -3 dB").at ("db") == -3.0);
    CHECK (arguments (R"({"action": "set_track_pan", "params": {"track": 1, "pan": 100}})", "貝斯移到最右邊").at ("pan") == 1.0);
    CHECK (arguments (R"({"action": "set_track_pan", "params": {"track": 1, "pan": 20}})", "把貝斯弄到最右邊去啦").at ("pan") == 1.0);
    CHECK (arguments (R"({"action": "set_master_volume", "params": {"volume_db": 3}})", "調大聲") == Json { { "change_db", 3 } });
    CHECK (arguments (R"({"action": "set_tempo", "params": {"bpm": 110}})", "速度快一點") == Json { { "change_bpm", 5 } });
    CHECK (arguments (R"({"action": "set_tempo", "params": {"bpm": 95}})", "速度改 95") == Json { { "bpm", 95 } });
}

TEST_CASE ("Own assistant: it looks again after a change", "[agent][adapter]")
{
    std::string found;
    CHECK (adapter::lookBack ({ "set_track_pan", { { "track", 1 }, { "pan", -0.5 } }, "" }, project(), found).wasOk());
    CHECK (found == "第 1 轨 GPT bass：声像 -0.5");
    const auto wrong = adapter::lookBack ({ "set_track_pan", { { "track", 1 }, { "pan", 1.0 } }, "" }, project(), found);
    CHECK (wrong.failed());
    CHECK (wrong.getError().find ("-0.5") != std::string::npos);
    CHECK (found.empty());
    CHECK (adapter::lookBack ({ "set_tempo", { { "bpm", 90 } }, "" }, project(), found).wasOk());
    CHECK (found == "速度 90");
    // A track that is gone, and steps it cannot compare.
    CHECK (adapter::lookBack ({ "set_track_mute", { { "track", 9 }, { "muted", true } }, "" }, project(), found).failed());
    CHECK (adapter::lookBack ({ "set_tempo", { { "change_bpm", 5 } }, "" }, project(), found).wasOk());
    CHECK (found.empty());
    CHECK (adapter::lookBack ({ "delete_track", { { "track", 1 } }, "" }, nullptr, found).wasOk());
}

TEST_CASE ("Own assistant: other parameters and forms", "[agent][adapter]")
{
    CHECK (arguments (R"({"action": "add_track", "params": {"track": 1}})", "幫我加一軌").empty());
    CHECK (arguments (R"({"action": "set_instrument", "params": {"track": 3, "instrument": "電鋼琴"}})", "第三軌換成電鋼琴").at ("instrument") == "electric_piano");

    agent::Plan plan;
    CHECK (ask (R"({"action": "ask", "question": "哪一軌？"})", "靜音", plan).getError() == "哪一軌？");
    CHECK (ask (R"({"action": "refuse", "reason": "不會"})", "唱歌", plan).getError() == "不會");
    // A clip without its length, an unknown action, and a broken answer.
    CHECK (ask (R"({"action": "add_midi_clip", "params": {"track": 2}})", "鼓加殘響", plan).failed());
    CHECK (ask (R"({"action": "format_disk", "params": {}})", "x", plan).failed());
    CHECK (ask (R"({"action": "delete_track", "params": {"track")", "鼓", plan).failed());
    CHECK (ask ("[]", "鼓", plan).failed());
    CHECK (plan.steps.empty());
}
