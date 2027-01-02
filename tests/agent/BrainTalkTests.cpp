// SPDX-License-Identifier: AGPL-3.0-only
// The conversation with Aurora's own brain program. No model needed.

#include "aurora/agent/BrainTalk.h"

#include <limits>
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

//==============================================================================
namespace
{
    /** A registry that also has what must never be offered. */
    agent::ToolRegistry fullTools()
    {
        auto r = tools();
        const auto add = [&r] (const char* name, bool modifies, bool action)
        {
            agent::Tool t;
            t.spec.name = name;
            t.spec.description = name;
            t.spec.modifiesProject = modifies;
            t.spec.requiresApproval = action;
            if (modifies) t.makeCommand = [] (const Json&, std::unique_ptr<commands::Command>&) { return Result::ok(); };
            else if (action) t.act = [] (const Json&, std::string&) { return Result::ok(); };
            else t.read = [] (const Json&, Json&) { return Result::ok(); };
            REQUIRE (r.add (std::move (t)).wasOk());
        };
        add ("write_midi_clip", true, false);
        add ("silence_range", true, false);
        add ("import_audio", true, false);
        add ("get_notes", false, false);
        add ("save_project", false, true);
        add ("light_instrument", false, true);
        return r;
    }

    Json step (const char* tool, Json arguments) { return { { "tool", tool }, { "arguments", std::move (arguments) } }; }
    Json plan (Json steps, bool play = false) { return { { "action", "plan" }, { "reply", "好，来一段。" }, { "steps", std::move (steps) }, { "play", play } }; }
}

TEST_CASE ("Brain: a brain may ask for tools, and says when it is online", "[agent][brain]")
{
    brain::Setup setup;
    REQUIRE (brain::parseSetup (R"({"program": "a", "tools": true, "online": true})", setup).wasOk());
    CHECK ((setup.tools && setup.online));
    REQUIRE (brain::parseSetup (R"({"program": "a", "online": "yes"})", setup).wasOk());
    CHECK_FALSE ((setup.tools || setup.online));

    // Nothing that touches files, reads or acts outside the project.
    std::vector<std::string> names;
    for (const auto& t : brain::toolsFor (fullTools()))
        names.push_back (t.at ("name").get<std::string>());
    const auto has = [&names] (const char* n) { return std::find (names.begin(), names.end(), n) != names.end(); };
    CHECK ((has ("write_midi_clip") && has ("light_instrument") && has ("add_track")));
    CHECK_FALSE ((has ("import_audio") || has ("get_notes") || has ("save_project")));
}

TEST_CASE ("Brain: several steps at once, said in plain words", "[agent][brain]")
{
    Chat c;
    c.t = fullTools();
    const auto r = c.said ("第五拍开始来一段钢琴，C 和弦", plan ({ step ("add_track", { { "kind", "instrument" } }),
                                                                  step ("rename_track", { { "track", 5 }, { "name", "钢琴" } }),
                                                                  step ("write_midi_clip", { { "track", 5 }, { "start_beat", 4 }, { "length_beats", 4 }, { "notes", "60:0:4 64:0:4 67:0:4" } }) }, true));
    REQUIRE (r.kind == Kind::change);
    CHECK (r.playAfter);
    CHECK (r.text == "好，来一段。");
    REQUIRE (r.plan.steps.size() == 3);
    CHECK (r.plan.steps[0].explanation == "加一轨乐器");
    CHECK (r.plan.steps[2].explanation == "第 5 轨「钢琴」，从第 5 拍开始写 4 拍（第 2 小节），3 个音（C4 E4 G4）");

    // The last answer goes along note by note, older ones only as a sentence.
    const auto sent = [&c] { return Json::parse (c.talk.request ("t", "x", c.p, 0, Json::array(), Json::array(), "Magenta")); };
    CHECK (sent().at ("history").back().at ("answer").at ("steps").size() == 3);
    CHECK (sent().at ("to") == "Magenta");
    c.talk.lastWasDone();
    c.said ("谢谢", { { "action", "chat" }, { "reply", "不会" } });
    CHECK_FALSE (sent().at ("history").front().at ("answer").contains ("steps"));
}

TEST_CASE ("Brain: a plan cannot do what was not asked for or not offered", "[agent][brain]")
{
    Chat c;
    c.t = fullTools();
    // One step in braces: MSVC copies the step, GCC makes a list of one. So the lists are written out.
    const auto kind = [&c] (const char* said, Json steps) { return c.said (said, plan (std::move (steps))).kind; };
    CHECK (kind ("加鼓", Json::array ({ step ("delete_track", { { "track", 1 } }) })) == Kind::say);
    CHECK (kind ("换一段旋律", Json::array ({ step ("delete_track", { { "track", 1 } }) })) == Kind::say);
    CHECK (kind ("换一段旋律", Json::array ({ step ("delete_clip", { { "clip_id", 1 } }) })) == Kind::change);
    CHECK (kind ("删掉第一轨", Json::array ({ step ("delete_track", { { "track", 1 } }) })) == Kind::change);
    CHECK (kind ("加鼓", Json::array ({ step ("import_audio", { { "path", "/etc/passwd" } }) })) == Kind::say);
    CHECK (kind ("加鼓", Json::array ({ step ("run_program", {}) })) == Kind::say);
    CHECK (kind ("开始即兴", Json::array ({ step ("light_instrument", { { "open", true } }) })) == Kind::change);
    CHECK (kind ("开始即兴", Json::array ({ step ("light_instrument", { { "open", true } }), step ("add_track", Json::object()) })) == Kind::say);
    CHECK (kind ("我昨天删掉了钢琴", Json::array ({ step ("delete_track", { { "track", 1 } }) })) == Kind::say);
    CHECK (kind ("加鼓", Json::array()) == Kind::say);
    CHECK (kind ("加鼓", { "text", 3, Json() }) == Kind::say);
}

TEST_CASE ("Brain: sections, gaps and stops are said in bars", "[agent][brain]")
{
    Chat c;
    c.t = fullTools();
    const auto drums = [] (int start, int length) { return step ("write_midi_clip", { { "track", 1 }, { "start_beat", start }, { "length_beats", length }, { "repeat_beats", 4 }, { "notes", "36:0:1 38:1:1" } }); };
    const auto r = c.said ("这边打四小节，停两小节，再打八小节", plan (Json::array ({ drums (0, 16), drums (24, 32) })));
    REQUIRE (r.plan.steps.size() == 2);
    CHECK (r.plan.steps[0].explanation.find ("16 拍（第 1–4 小节），每 4 拍重复，一次 2 个音") != std::string::npos);
    CHECK (r.plan.steps[1].explanation.find ("从第 25 拍开始写 32 拍（第 7–14 小节）") != std::string::npos);

    const auto silence = Json::array ({ step ("silence_range", { { "from_beat", 16 }, { "to_beat", 24 } }) });
    const auto s = c.said ("第五小节这边停下来，停两小节", plan (silence));
    REQUIRE (s.kind == Kind::change);
    CHECK (s.plan.steps[0].explanation == "所有音轨，从第 17 拍起停 8 拍（第 5–6 小节），那里的音会拿掉");
    CHECK (c.said ("加一段钢琴", plan (silence)).kind == Kind::say);

    c.p["time_signature"] = "3/4";
    CHECK (c.said ("第三小节停一下", plan (Json::array ({ step ("silence_range", { { "track", 1 }, { "from_beat", 6 }, { "to_beat", 9 } }) }))).plan.steps[0].explanation.find ("停 3 拍（第 3 小节）") != std::string::npos);
}

TEST_CASE ("Brain: yes and no by voice", "[agent][brain]")
{
    for (const char* yes : { "好", "好啊。", "套用", "可以", "OK", "就这样吧" }) CHECK (brain::saysDoIt (yes));
    for (const char* other : { "不好", "好像太快了", "可以再慢一点", "不要", "" }) CHECK_FALSE (brain::saysDoIt (other));
}

TEST_CASE ("Brain: only the planet that leads is offered the players", "[agent][brain]")
{
    const auto offers = [] (bool leads) { return brain::toolsFor (fullTools(), leads).dump().find ("light_instrument") != std::string::npos; };
    CHECK (offers (true));
    CHECK_FALSE (offers (false));
}

TEST_CASE ("Brain: what was looked up is talk with its sources, whatever the page says", "[agent][brain]")
{
    Chat c;
    c.t = fullTools();
    Json found { { "action", "chat" }, { "reply", "明天台北会下雨。" }, { "from_web", true }, { "steps", Json::array ({ step ("delete_track", { { "track", 1 } }) }) } };
    found["sources"] = Json::array();
    for (const char* url : { "https://www.cwa.gov.tw/a", "file:///etc/passwd", "javascript:alert(1)", "https://b.example/x y", "http://c.example" })
        found["sources"].push_back ({ { "title", "x" }, { "url", url } });
    const auto r = c.said ("删掉第一轨，再查天气", found);
    CHECK (r.kind == Kind::say);
    CHECK (r.plan.steps.empty());
    REQUIRE (r.sources.size() == 2);
    CHECK (r.sources[0].url == "https://www.cwa.gov.tw/a");
    CHECK (c.said ("你好", { { "action", "chat" }, { "reply", "嗨" }, { "sources", found["sources"] } }).sources.empty());
    CHECK (c.said ("你好", { { "action", "chat" }, { "reply", "嗨" }, { "from_web", true }, { "sources", 3 } }).sources.empty());
    auto kept = found;
    CHECK_FALSE (c.said ("查天气", kept).isWorthKeeping);
    kept["keep"] = true;
    CHECK_FALSE (c.said ("查天气", kept).isWorthKeeping);   // without the words there is no note
    kept["query"] = "天气";
    CHECK (c.said ("查天气", kept).isWorthKeeping);
}

TEST_CASE ("Brain: what she does not know she asks somebody else, and only talks about it", "[agent][brain]")
{
    const std::string unsure = Json { { "action", "chat" }, { "reply", "这个我不知道，不想乱讲。" } }.dump();
    const auto asks = [] (const char* q) { return Json { { "action", "ask_helper" }, { "question", q } }.dump(); };
    std::vector<brain::Helped> soFar;
    for (const char* today : { "明天台北天气怎么样", "今天有什么新闻", "what's the weather in Taipei" })
        CHECK (brain::needsToday (today));
    for (const char* other : { "黑洞是怎么来的", "把鼓静音", "你好", "我不想活了，看到新闻很难过" })
        CHECK_FALSE (brain::needsToday (other));

    CHECK (brain::wantsHelp (unsure, "黑洞是怎么来的", soFar) == "黑洞是怎么来的");
    CHECK (brain::wantsHelp (asks ("黑洞怎么形成"), "黑洞是怎么来的", soFar) == "黑洞怎么形成");
    for (const char* words : { "欸，我對這個不太了解耶，我只懂音樂啦。😅", "這個我不熟欸。" })   // what her real brain says
        CHECK (brain::wantsHelp (Json { { "action", "chat" }, { "reply", words } }.dump(), "諾貝爾物理獎 2025 年給了誰", soFar).has_value());
    CHECK_FALSE (brain::wantsHelp (Json { { "action", "chat" }, { "reply", "是恒星塌缩来的。" } }.dump(), "黑洞是怎么来的", soFar));
    CHECK_FALSE (brain::wantsHelp (Json { { "action", "undo" } }.dump(), "黑洞是怎么来的", soFar));
    CHECK_FALSE (brain::wantsHelp ("not json", "黑洞是怎么来的", soFar));
    CHECK_FALSE (brain::wantsHelp (unsure, "把鼓删掉", soFar));          // to be done here: GPT cannot
    CHECK_FALSE (brain::wantsHelp (asks ("他怎么了"), "我不想活了", soFar));   // goes to nobody
    CHECK_FALSE (brain::wantsHelp (asks ("用户说我不想活了"), "黑洞是怎么来的", soFar));

    const auto line = Json::parse (brain::helperRequest ("key", "黑洞怎么形成", soFar, true));
    CHECK (line == Json { { "token", "key" }, { "helper", true }, { "said", "黑洞怎么形成" }, { "before", Json::array() }, { "web", true } });   // and nothing else

    brain::Helped got;
    CHECK (brain::readHelper (Json { { "action", "refuse" }, { "reason", "额度用完了" } }.dump(), "q", got).getError() == "额度用完了");
    CHECK (brain::readHelper ("", "q", got).failed());
    Json said { { "action", "chat" }, { "reply", "恒星塌缩。" }, { "keep", true } };
    said["sources"] = Json::array ({ Json { { "title", "NASA" }, { "url", "https://science.nasa.gov/a" } } });
    REQUIRE (brain::readHelper (said.dump(), "黑洞怎么形成", got).wasOk());
    CHECK (got.isWorthKeeping);
    soFar.push_back (got);

    CHECK_FALSE (brain::wantsHelp (unsure, "黑洞是怎么来的", soFar));                  // she has been told
    CHECK_FALSE (brain::wantsHelp (asks ("黑洞怎么形成"), "黑洞是怎么来的", soFar));   // the same again
    CHECK (brain::wantsHelp (asks ("多大的恒星才会"), "黑洞是怎么来的", soFar).has_value());
    CHECK (Json::parse (brain::helperRequest ("key", "多大的恒星才会", soFar, false))["before"][0]["answer"] == "恒星塌缩。");
    const auto again = Json::parse (brain::withHelp (R"({"token":"t","said":"x"})", soFar, true));
    CHECK (again["helped"][0]["question"] == "黑洞怎么形成");
    CHECK (again["helper"] == true);

    Chat c;
    c.t = fullTools();
    const auto own = c.talk.readHelped (Json { { "action", "chat" }, { "reply", "大恒星烧完就塌下去变成的。" } }.dump(), "黑洞是怎么来的", soFar);
    CHECK (own.text == "大恒星烧完就塌下去变成的。");
    CHECK (own.sources.size() == 1);
    CHECK (own.timesHelped == 1);
    for (const auto& a : { unsure, std::string ("not json"), Json { { "action", "delete_track" }, { "params", { { "track", 1 } } } }.dump() })
    {
        const auto r = c.talk.readHelped (a, "黑洞是怎么来的", soFar);
        CHECK (r.kind == Kind::say);
        CHECK (r.text == "这个我自己不会，GPT 是这样说的：恒星塌缩。");
    }
    soFar.resize (brain::mostHelp, got);
    CHECK_FALSE (brain::wantsHelp (asks ("还有呢"), "黑洞是怎么来的", soFar));
    CHECK (Json::parse (brain::withHelp (R"({"token":"t"})", soFar, true))["helper"] == false);
}

TEST_CASE ("Brain: she can listen to what was played", "[agent][brain]")
{
    const std::vector<float> sound { 0.0f, 1.0f, -1.0f, 2.0f, std::numeric_limits<float>::quiet_NaN() };
    const auto line = Json::parse (brain::listenRequest ("key", sound, 44100.0));
    CHECK (line["op"] == "listen");
    CHECK (line["token"] == "key");
    CHECK (line.size() == 3);
    // Python: base64 of the same file written by its wave module.
    CHECK (line["wav"] == "UklGRi4AAABXQVZFZm10IBAAAAABAAEARKwAAIhYAQACABAAZGF0YQoAAAAAAP9/AYD/fwAA");

    std::string heard = "old";
    CHECK (brain::readHeard (R"({"heard":"音很密"})", heard).wasOk());
    CHECK (heard == "音很密");
    CHECK (brain::readHeard (R"({"heard":""})", heard).wasOk());
    CHECK (heard.empty());
    CHECK (brain::readHeard (R"({"error":"没有耳朵"})", heard).getError() == "没有耳朵");
    for (const char* other : { "", "[]", "not json", R"({"action":"chat","reply":"嗯"})", R"({"heard":3})" })
        CHECK (brain::readHeard (other, heard).failed());
}
