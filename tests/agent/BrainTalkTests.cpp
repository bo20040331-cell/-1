// SPDX-License-Identifier: AGPL-3.0-only
// The conversation with Aurora's own brain program. No model needed.

#include "aurora/agent/BrainTalk.h"

#include <catch2/catch_test_macros.hpp>

using namespace aurora;
using agent::Json;
using core::Result;
namespace brain = agent::brain;
using Kind = brain::Reply::Kind;

namespace
{
    agent::ToolRegistry tools()
    {
        agent::ToolRegistry r;
        for (const char* name : { "delete_track", "delete_clip", "set_track_volume", "set_track_pan", "set_track_mute", "set_track_solo", "set_instrument",
                                  "set_tempo", "set_time_signature", "set_master_volume", "rename_project", "add_track", "rename_track" })
        {
            agent::Tool t;
            t.spec.name = name;
            t.spec.description = name;
            t.makeCommand = [] (const Json&, std::unique_ptr<commands::Command>&) { return Result::ok(); };
            REQUIRE (r.add (std::move (t)).wasOk());
        }
        return r;
    }

    Json project (double bassDb = -6.0)
    {
        return { { "tempo_bpm", 90.0 }, { "master_volume_db", -1.0 }, { "name", "歌" },
                 { "tracks", { { { "name", "Bass" }, { "instrument", "Bass" }, { "volume_db", bassDb } },
                               { { "name", "Drums" }, { "instrument", "Drum Kit" }, { "volume_db", 0.0 } },
                               { { "name", "Verse" }, { "instrument", "Piano" }, { "volume_db", 0.0 } },
                               { { "name", "Bridge" }, { "instrument", "Piano" }, { "volume_db", 0.0 } } } } };
    }

    struct Chat
    {
        brain::Talk talk;
        agent::ToolRegistry t = tools();
        Json p = project();
        brain::Reply said (const char* words, const Json& answer) { return talk.read (answer.dump(), words, t, p); }
        Json sent (const char* words = "x") const { return Json::parse (talk.request ("t", words, p, 2)); }
    };

    Json act (const char* action, Json params = Json::object()) { return { { "action", action }, { "params", std::move (params) } }; }
}

TEST_CASE ("Brain: setup and hello files", "[agent][brain]")
{
    brain::Setup setup;
    CHECK (brain::parseSetup ("{\"program\": 3}", setup).failed());
    CHECK (brain::parseSetup ("nonsense", setup).failed());
    REQUIRE (brain::parseSetup (R"({"name": "新", "program": "a.exe", "arguments": ["b.py", 3]})", setup).wasOk());
    CHECK (setup.programs == std::vector<std::string> { "a.exe" });
    CHECK (setup.arguments == std::vector<std::string> { "b.py" });

    brain::Hello hello;
    CHECK_FALSE (brain::parseHello ("{\"port\": 80", hello));   // still being written
    CHECK_FALSE (brain::parseHello ("{\"port\": 80}", hello));
    CHECK_FALSE (brain::parseHello (R"({"port": 99999, "token": "x"})", hello));
    REQUIRE (brain::parseHello (R"({"port": 80, "token": "x"})", hello));
    CHECK (hello.port == 80);
    REQUIRE (brain::parseHello (R"({"error": "no room"})", hello));
    CHECK (hello.error == "no room");
}

TEST_CASE ("Brain: talk is talk, and broken answers change nothing", "[agent][brain]")
{
    Chat c;
    CHECK (c.said ("今天好累", { { "action", "chat" }, { "reply", "辛苦了" } }).text == "辛苦了");
    for (const char* broken : { "", "{", "[]", "3", "{\"action\": 5}", "{\"action\": \"format_disk\", \"params\": {}}", "{\"action\":\"set_tempo\"}",
                                "{\"action\":\"set_tempo\",\"params\":{\"bpm\":\"fast\"}}", "{\"action\":\"set_track_mute\",\"params\":{\"track\":99,\"on\":true}}" })
    {
        const auto r = c.talk.read (broken, "弄一下", c.t, c.p);
        INFO (broken);
        CHECK (r.kind == Kind::say);
        CHECK_FALSE (r.text.empty());
    }
}

TEST_CASE ("Brain: an order becomes a plan for the right track", "[agent][brain]")
{
    Chat c;
    auto r = c.said ("貝斯小聲 2 dB", act ("set_track_volume", { { "track", 1 }, { "db", -8 } }));
    REQUIRE (r.kind == Kind::change);
    CHECK (r.plan.steps[0].arguments == Json ({ { "track", 1 }, { "db", -8.0 } }));

    // The model says another track than the user did.
    CHECK (c.said ("貝斯靜音", act ("set_track_mute", { { "track", 2 }, { "on", true } })).kind == Kind::say);
    // Two pianos: it must not just pick one; the user's next word decides.
    CHECK (c.said ("鋼琴靜音", act ("set_track_mute", { { "track", 3 }, { "on", true } })).kind == Kind::say);
    r = c.said ("第四軌", act ("set_track_mute", { { "track", 4 }, { "on", true } }));
    REQUIRE (r.kind == Kind::change);
    CHECK (r.plan.steps[0].arguments.at ("track") == 4);

    r = c.said ("貝斯和鼓都靜音", act ("set_track_mute", { { "track", { 1, 2 } }, { "on", true } }));
    REQUIRE (r.kind == Kind::change);
    CHECK (r.plan.steps.size() == 2);
    CHECK (c.said ("貝斯和鼓都刪掉", act ("delete_track", { { "track", { 1, 2 } } })).kind == Kind::say);
}

TEST_CASE ("Brain: nothing is deleted or changed without the user's word", "[agent][brain]")
{
    Chat c;
    const auto wish = act ("delete_track", { { "track", 1 } });
    CHECK (c.said ("貝斯好吵", wish).kind == Kind::say);
    CHECK (c.said ("我昨天把貝斯刪掉了", wish).kind == Kind::say);
    CHECK (c.said ("刪掉貝斯會怎樣？", wish).kind == Kind::say);
    CHECK (c.said ("刪掉貝斯", wish).kind == Kind::change);

    Chat d;   // "I want to delete a track" - "Which?" - "the first"
    d.said ("我想刪一軌", { { "action", "ask" }, { "question", "哪一軌？" } });
    CHECK (d.said ("第一軌", wish).kind == Kind::change);
}

TEST_CASE ("Brain: other orders", "[agent][brain]")
{
    Chat c;
    const auto first = [&c] (const char* words, const Json& answer) { const auto r = c.said (words, answer); INFO (words << ": " << r.text); REQUIRE (r.kind == Kind::change); return r.plan.steps[0].arguments; };
    CHECK (first ("速度調到 118", act ("set_tempo", { { "bpm", 118 } })) == Json { { "bpm", 118.0 } });
    CHECK (first ("改成 3/4 拍", act ("set_time_signature", { { "value", "?" } })) == Json ({ { "numerator", 3 }, { "denominator", 4 } }));
    CHECK (c.said ("改拍號", act ("set_time_signature", { { "value", "7/5" } })).kind == Kind::say);
    CHECK (first ("貝斯往左 30", act ("set_track_pan", { { "track", 1 }, { "value", 30 } })).at ("pan") == -0.3);
    CHECK (first ("貝斯全右", act ("set_track_pan", { { "track", 1 } })).at ("pan") == 1.0);
    CHECK (c.said ("貝斯移一下", act ("set_track_pan", { { "track", 1 }, { "value", 30 } })).kind == Kind::say);
    CHECK (first ("第三軌換成鋪底", act ("set_instrument", { { "track", 3 }, { "instrument", "鋪底" } })).at ("instrument") == "pad");
    CHECK (first ("把第三軌換成貝斯的聲音", act ("set_instrument", { { "track", 3 }, { "instrument", "貝斯" } })).at ("track") == 3);
    CHECK (c.said ("第三軌換成笛子", act ("set_instrument", { { "track", 3 }, { "instrument", "笛子" } })).kind == Kind::say);
    CHECK (c.said ("退回去好了", act ("undo")).kind == Kind::undo);

    const auto r = c.said ("開一軌貝斯", act ("add_track", { { "name", "貝斯" } }));
    REQUIRE (r.plan.steps.size() == 3);
    CHECK (r.plan.steps[1].arguments == Json ({ { "track", 5 }, { "instrument", "bass" } }));
    CHECK (r.plan.steps[2].arguments == Json ({ { "track", 5 }, { "name", "貝斯" } }));
    CHECK (c.said ("開一軌主唱", act ("add_track", { { "name", "主唱" } })).plan.steps[0].arguments.at ("kind") == "audio");
}

TEST_CASE ("Brain: the next request knows what was said, and how things are now", "[agent][brain]")
{
    Chat c;
    c.said ("貝斯調到 -10", act ("set_track_volume", { { "track", 1 }, { "db", -10 } }));
    CHECK (c.sent().at ("history")[0].at ("answer").at ("params").at ("db") == -10);   // only shown: "two less" is less than this
    c.talk.lastWasDone();
    c.p = project (-3.0);   // the user moved the fader since then
    auto line = c.sent ("再小 2 dB");
    CHECK (line.at ("token") == "t");
    CHECK (line.at ("project").at ("selected_track") == 2);
    CHECK (line.at ("history")[0].at ("said") == "貝斯調到 -10");
    CHECK (line.at ("history")[0].at ("answer").at ("params") == Json ({ { "track", "Bass" }, { "track_number", 1 }, { "db", -3.0 } }));
    CHECK (c.talk.request ("t", "兩\n行", c.p, 0).find ('\n') == std::string::npos);

    c.talk.lastWasNotDone();   // the applied one stays
    CHECK (c.sent().at ("history")[0].at ("answer").at ("action") == "set_track_volume");
    c.said ("速度 100", act ("set_tempo", { { "bpm", 100 } }));
    c.talk.lastWasNotDone();
    CHECK (c.sent().at ("history")[1].at ("answer").at ("action") == "chat");
    c.said ("速度 101", act ("set_tempo", { { "bpm", 101 } }));   // shown, neither applied nor refused
    c.talk.remember ("嗨", "嗨");
    CHECK (c.sent().at ("history")[2].at ("answer").at ("action") == "chat");

    agent::Plan byRules;
    byRules.steps.push_back ({ "set_track_mute", { { "track", 2 }, { "muted", true } }, "" });
    c.talk.remember ("把第二轨静音", byRules, c.p);
    CHECK (c.sent().at ("history")[4].at ("answer") == act ("set_track_mute", { { "on", true }, { "track", "Drums" }, { "track_number", 2 } }));

    for (int i = 0; i < 100; ++i)
        c.talk.remember ("嗨", "嗨");
    CHECK (c.sent().at ("history").size() == 40);
}

TEST_CASE ("Brain: whole lines that are a button, and leaving a preview", "[agent][brain]")
{
    CHECK (brain::buttonFor ("存檔！") == Kind::save);
    CHECK (brain::buttonFor ("幫我存檔一下") == Kind::save);
    CHECK (brain::buttonFor ("Undo") == Kind::undo);
    CHECK (brain::buttonFor ("播放") == Kind::play);
    CHECK (brain::buttonFor ("停") == Kind::stop);
    CHECK_FALSE (brain::buttonFor ("我昨天有存檔嗎"));
    CHECK_FALSE (brain::buttonFor ("停車好難"));
    CHECK_FALSE (brain::buttonFor (""));
    CHECK (brain::saysLeaveIt ("算了"));
    CHECK (brain::saysLeaveIt ("取消。"));
    CHECK_FALSE (brain::saysLeaveIt ("不要鼓"));
}

TEST_CASE ("Brain: the rules' plans get what only the project knows", "[agent][brain]")
{
    const auto finish = [] (const char* said, agent::PlanStep step)
    {
        agent::Plan plan;
        plan.steps.push_back (std::move (step));
        brain::finishRulePlan (plan, said, project());
        return plan.steps;
    };
    const agent::PlanStep add { "add_track", { { "kind", "audio" } }, "" };
    auto steps = finish ("加一轨钢琴", add);
    REQUIRE (steps.size() == 2);
    CHECK (steps[0].arguments.at ("kind") == "instrument");
    CHECK (steps[1].arguments == Json ({ { "track", 5 }, { "name", "钢琴" } }));
    CHECK (finish ("加一軌叫「夏天」吧", add).back().arguments.at ("name") == "夏天");
    CHECK (finish ("加一轨", add).size() == 1);
    CHECK (finish ("把第一轨调小声", { "set_track_volume", { { "track", 1 }, { "change_db", -3.0 } }, "" })[0].arguments == Json ({ { "track", 1 }, { "db", -9.0 } }));
    CHECK (finish ("x", { "set_track_volume", { { "track_name", "Drums" }, { "change_db", 30.0 } }, "" })[0].arguments.at ("db") == 6.0);
}
