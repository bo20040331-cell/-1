// SPDX-License-Identifier: AGPL-3.0-only
// M6a: the offline rule-based parser turns Chinese and English sentences into plans.

#include "aurora/agent/RuleBasedIntentParser.h"

#include <catch2/catch_test_macros.hpp>

using namespace aurora;
using agent::Json;
using core::Result;

namespace
{
    /** A registry with the named tools (their commands are never built here). */
    agent::ToolRegistry registryWith (std::initializer_list<const char*> names)
    {
        agent::ToolRegistry r;
        for (auto name : names)
        {
            agent::Tool t;
            t.spec.name = name;
            t.makeCommand = [] (const Json&, std::unique_ptr<commands::Command>&) { return Result::ok(); };
            REQUIRE (r.add (std::move (t)).wasOk());
        }
        return r;
    }

    const agent::ToolRegistry& allTools()
    {
        // Keep this list in sync with registerDawTools() in DawTools.cpp.
        static const auto r = registryWith ({ "get_project", "set_tempo", "set_time_signature", "rename_project",
                                              "set_master_volume", "add_track", "set_instrument", "delete_track",
                                              "duplicate_clip", "set_track_mute", "set_track_solo",
                                              "set_metronome", "set_loop" });
        return r;
    }

    const agent::ToolRegistry& parserTools()
    {
        // The parser also recognizes mixer requests whose tools are not registered yet.
        static const auto r = registryWith ({ "get_project", "set_tempo", "set_time_signature", "rename_project",
                                              "set_master_volume", "add_track", "set_instrument", "delete_track",
                                              "duplicate_clip", "set_track_mute", "set_track_solo",
                                              "set_track_volume", "add_effect", "set_metronome", "set_loop" });
        return r;
    }

    agent::Plan parse (const std::string& text, const agent::ToolRegistry& tools = parserTools())
    {
        agent::Plan plan;
        const auto r = agent::RuleBasedIntentParser().parse (text, tools, plan);
        INFO (text << " -> " << r.getError());
        REQUIRE (r.wasOk());
        return plan;
    }

    std::string failure (const std::string& text, const agent::ToolRegistry& tools = parserTools())
    {
        agent::Plan plan;
        const auto r = agent::RuleBasedIntentParser().parse (text, tools, plan);
        INFO (text);
        REQUIRE (r.failed());
        return r.getError();
    }

    void requireStep (const agent::Plan& plan, std::size_t index, const std::string& tool, const Json& args)
    {
        REQUIRE (plan.steps.size() > index);
        CHECK (plan.steps[index].tool == tool);
        CHECK (plan.steps[index].arguments == args);
        CHECK_FALSE (plan.steps[index].explanation.empty());
    }
}

TEST_CASE ("Parser: tempo", "[agent][parser]")
{
    requireStep (parse ("把速度设为 120"), 0, "set_tempo", { { "bpm", 120.0 } });
    requireStep (parse ("速度改成一百二十八"), 0, "set_tempo", { { "bpm", 128.0 } });
    requireStep (parse ("Set the tempo to 90.5 BPM"), 0, "set_tempo", { { "bpm", 90.5 } });
    requireStep (parse ("速度快一点"), 0, "set_tempo", { { "change_bpm", 5.0 } });
    requireStep (parse ("速度放慢 10"), 0, "set_tempo", { { "change_bpm", -10.0 } });
    requireStep (parse ("速度提高到 130"), 0, "set_tempo", { { "bpm", 130.0 } });
    requireStep (parse ("a bit faster tempo"), 0, "set_tempo", { { "change_bpm", 5.0 } });
}

TEST_CASE ("Parser: metronome and cycle", "[agent][parser]")
{
    requireStep (parse ("metronome on"), 0, "set_metronome", { { "enabled", true } });
    requireStep (parse ("metronome off"), 0, "set_metronome", { { "enabled", false } });
    requireStep (parse ("关掉节拍器"), 0, "set_metronome", { { "enabled", false } });
    requireStep (parse ("set metronome level to -13.98 dB"), 0, "set_metronome", { { "gain_db", -13.98 } });
    requireStep (parse ("设置节拍器音量为 -6 dB"), 0, "set_metronome", { { "gain_db", -6.0 } });
    requireStep (parse ("打開節拍器"), 0, "set_metronome", { { "enabled", true } });
    requireStep (parse ("關掉節拍器"), 0, "set_metronome", { { "enabled", false } });
    requireStep (parse ("打开节拍器"), 0, "set_metronome", { { "enabled", true } });
    requireStep (parse ("loop bars 5-8"), 0, "set_loop", { { "start_bar", 5 }, { "end_bar", 8 } });
    requireStep (parse ("循環第 5 到 8 小節"), 0, "set_loop", { { "start_bar", 5 }, { "end_bar", 8 } });
    requireStep (parse ("关闭循环"), 0, "set_loop", { { "enabled", false } });
    requireStep (parse ("loop on"), 0, "set_loop", { { "enabled", true } });
}

TEST_CASE ("Parser: time signature", "[agent][parser]")
{
    requireStep (parse ("拍号改成 3/4"), 0, "set_time_signature", { { "numerator", 3 }, { "denominator", 4 } });
    requireStep (parse ("改成八六拍"), 0, "set_time_signature", { { "numerator", 6 }, { "denominator", 8 } });
    requireStep (parse ("set the time signature to 6/8"), 0, "set_time_signature", { { "numerator", 6 }, { "denominator", 8 } });
}

TEST_CASE ("Parser: tracks by number, Chinese numbers and names", "[agent][parser]")
{
    requireStep (parse ("把第二轨静音"), 0, "set_track_mute", { { "track", 2 }, { "muted", true } });
    requireStep (parse ("取消第 3 条轨的静音"), 0, "set_track_mute", { { "track", 3 }, { "muted", false } });
    requireStep (parse ("mute track 4"), 0, "set_track_mute", { { "track", 4 }, { "muted", true } });
    requireStep (parse ("unmute track 4"), 0, "set_track_mute", { { "track", 4 }, { "muted", false } });
    requireStep (parse ("独奏第十二轨"), 0, "set_track_solo", { { "track", 12 }, { "solo", true } });
    requireStep (parse ("只听轨道 1"), 0, "set_track_solo", { { "track", 1 }, { "solo", true } });
    requireStep (parse ("unsolo track 1"), 0, "set_track_solo", { { "track", 1 }, { "solo", false } });
    requireStep (parse ("把“Vocal”轨静音"), 0, "set_track_mute", { { "track_name", "Vocal" }, { "muted", true } });
    requireStep (parse ("mute track \"Lead Guitar\""), 0, "set_track_mute", { { "track_name", "Lead Guitar" }, { "muted", true } });
    requireStep (parse ("删除第一轨"), 0, "delete_track", { { "track", 1 } });
    requireStep (parse ("delete track 2"), 0, "delete_track", { { "track", 2 } });
}

TEST_CASE ("Parser: adding tracks", "[agent][parser]")
{
    const auto two = parse ("加两条乐器轨");
    REQUIRE (two.steps.size() == 2);
    requireStep (two, 1, "add_track", { { "kind", "instrument" } });

    requireStep (parse ("新建一条音轨"), 0, "add_track", { { "kind", "audio" } });
    requireStep (parse ("add an instrument track"), 0, "add_track", { { "kind", "instrument" } });
    CHECK (parse ("add 3 tracks").steps.size() == 3);
    CHECK_FALSE (failure ("加一百条轨").empty());   // too many at once
}

TEST_CASE ("Parser: changing a track instrument", "[agent][parser]")
{
    requireStep (parse ("把第二轨换成钢琴"), 0, "set_instrument", { { "track", 2 }, { "instrument", "piano" } });
    requireStep (parse ("把第二轨换成贝斯"), 0, "set_instrument", { { "track", 2 }, { "instrument", "bass" } });
    requireStep (parse ("把第三轨改为电钢琴"), 0, "set_instrument", { { "track", 3 }, { "instrument", "electric_piano" } });
    requireStep (parse ("把第一轨换成鼓"), 0, "set_instrument", { { "track", 1 }, { "instrument", "drum_kit" } });
    requireStep (parse ("把第四轨换成铺底"), 0, "set_instrument", { { "track", 4 }, { "instrument", "pad" } });
    requireStep (parse ("set track 2 to bass"), 0, "set_instrument", { { "track", 2 }, { "instrument", "bass" } });
    requireStep (parse ("change track 3 to electric piano"), 0, "set_instrument", { { "track", 3 }, { "instrument", "electric_piano" } });
    requireStep (parse ("set track 2 to lead"), 0, "set_instrument", { { "track", 2 }, { "instrument", "lead" } });
    requireStep (parse ("switch track 1 to pluck"), 0, "set_instrument", { { "track", 1 }, { "instrument", "pluck" } });
    requireStep (parse ("set track 1 to drum kit"), 0, "set_instrument", { { "track", 1 }, { "instrument", "drum_kit" } });
    requireStep (parse ("change \"Piano\" to bass"), 0, "set_instrument",
                 { { "track_name", "Piano" }, { "instrument", "bass" } });
    requireStep (parse ("把\"钢琴\"轨换成贝斯"), 0, "set_instrument",
                 { { "track_name", "钢琴" }, { "instrument", "bass" } });
    CHECK (failure ("set track 2 to bass", registryWith ({ "set_track_mute" })).find ("instrument") != std::string::npos);
}

TEST_CASE ("Parser: repeat a clip on a track", "[agent][parser]")
{
    requireStep (parse ("把第二轨的片段重复 4 次"), 0, "duplicate_clip", { { "track", 2 }, { "times", 4 } });
    requireStep (parse ("repeat the clip on track 2 four times"), 0, "duplicate_clip", { { "track", 2 }, { "times", 4 } });
    CHECK_FALSE (failure ("把第二轨的片段重复 0 次").empty());
    CHECK_FALSE (failure ("repeat the clip on track 2").empty());
}

TEST_CASE ("Parser: master and track volume", "[agent][parser]")
{
    requireStep (parse ("总音量调小一点"), 0, "set_master_volume", { { "change_db", -3.0 } });   // "一点" is not the number one
    requireStep (parse ("总音量调大 2 dB"), 0, "set_master_volume", { { "change_db", 2.0 } });
    requireStep (parse ("总音量调到 -6 dB"), 0, "set_master_volume", { { "db", -6.0 } });
    requireStep (parse ("主音量调到负十"), 0, "set_master_volume", { { "db", -10.0 } });
    requireStep (parse ("make the master quieter"), 0, "set_master_volume", { { "change_db", -3.0 } });

    requireStep (parse ("把第二轨调小声"), 0, "set_track_volume", { { "track", 2 }, { "change_db", -3.0 } });
    requireStep (parse ("把第二轨音量调到 -12"), 0, "set_track_volume", { { "track", 2 }, { "db", -12.0 } });
    requireStep (parse ("set track \"Bass\" volume to -6 dB"), 0, "set_track_volume",
                 { { "track_name", "Bass" }, { "db", -6.0 } });
    requireStep (parse ("把\"钢琴\"轨设为静音"), 0, "set_track_mute",
                 { { "track_name", "钢琴" }, { "muted", true } });
}

TEST_CASE ("Parser: several parts, and later parts reuse the track", "[agent][parser]")
{
    const auto plan = parse ("把第二轨调小声、加一点混响，然后把速度设为 100");
    REQUIRE (plan.steps.size() == 3);
    requireStep (plan, 0, "set_track_volume", { { "track", 2 }, { "change_db", -3.0 } });
    requireStep (plan, 1, "add_effect", { { "track", 2 }, { "effect", "reverb" } });
    requireStep (plan, 2, "set_tempo", { { "bpm", 100.0 } });
    CHECK (plan.request == "把第二轨调小声、加一点混响，然后把速度设为 100");
    CHECK (plan.summary.find ("；") != std::string::npos);

    const auto en = parse ("Mute track 2 and solo track 3, then set the tempo to 90");
    REQUIRE (en.steps.size() == 3);
    requireStep (en, 0, "set_track_mute", { { "track", 2 }, { "muted", true } });
    requireStep (en, 1, "set_track_solo", { { "track", 3 }, { "solo", true } });
    requireStep (en, 2, "set_tempo", { { "bpm", 90.0 } });
}

TEST_CASE ("Parser: renaming the project", "[agent][parser]")
{
    requireStep (parse ("把项目改名为夏天"), 0, "rename_project", { { "name", "夏天" } });
    requireStep (parse ("项目名字改成“夏天 Demo”"), 0, "rename_project", { { "name", "夏天 Demo" } });
    requireStep (parse ("rename the project to Summer Song"), 0, "rename_project", { { "name", "Summer Song" } });
}

TEST_CASE ("Parser: refuses what it does not understand or cannot do", "[agent][parser]")
{
    // Unknown sentence: a Chinese message for a Chinese request, English otherwise.
    CHECK (failure ("帮我写一首歌").find ("听不懂") != std::string::npos);
    CHECK (failure ("write me a song").find ("don't understand") != std::string::npos);
    CHECK (failure ("").find ("Type") != std::string::npos);

    // A track action without a track.
    CHECK (failure ("静音").find ("哪一轨") != std::string::npos);

    // Removing an effect must never turn into deleting the track.
    CHECK (failure ("去掉第二轨的混响").find ("效果器") != std::string::npos);

    // Deleting a whole track only when the sentence says exactly that.
    for (const auto* text : { "把第二轨上的人声去掉", "别删第二轨", "不要删除第二轨", "先别删第 2 轨",
                              "删掉第二轨的最后一段", "remove the vocal from track 2", "don't delete track 2",
                              "do not remove track 2" })
    {
        INFO (text);
        const auto why = failure (text);
        CHECK ((why.find ("明确") != std::string::npos || why.find ("plainly") != std::string::npos));
    }

    for (const auto* text : { "删除第二轨", "请把第二轨删掉", "删掉第 2 条音轨吧", "把“鼓”轨删除", "delete track 2",
                              "please remove track 3", "Delete the track 4" })
    {
        INFO (text);
        CHECK (parse (text).steps.at (0).tool == "delete_track");
    }

    // Huge numbers never overflow: they become values the checks refuse.
    CHECK (parse ("把第 99999999999999 轨静音").steps.at (0).arguments["track"].get<double>() <= 1.0e9);
    CHECK_FALSE (failure ("加 99999999999 条轨").empty());
    CHECK_FALSE (failure ("拍号改成 99999999999/4").empty());

    // A tool the registry lacks (e.g. the mixer is not merged yet).
    const auto noMixer = registryWith ({ "set_tempo", "set_track_mute" });
    CHECK (failure ("把第二轨调小声", noMixer).find ("还不能") != std::string::npos);
    CHECK (failure ("add a reverb to track 2", noMixer).find ("cannot") != std::string::npos);
}

TEST_CASE ("Parser: examples it shows are understood", "[agent][parser]")
{
    for (bool chinese : { true, false })
        for (const auto& example : agent::RuleBasedIntentParser::examples (chinese))
            CHECK_FALSE (parse (example).steps.empty());
}

TEST_CASE ("Parser: tells \"not understood\" apart from other failures", "[agent][parser]")
{
    agent::Plan plan;
    bool notUnderstood = false;
    const agent::RuleBasedIntentParser parser;

    CHECK (parser.parse ("帮我写一首歌", allTools(), plan, notUnderstood).failed());
    CHECK (notUnderstood);
    CHECK (parser.parse ("把速度设为 120，然后来点爵士味", allTools(), plan, notUnderstood).failed());
    CHECK (notUnderstood);

    CHECK (parser.parse ("静音", allTools(), plan, notUnderstood).failed());   // understood, but no track named
    CHECK_FALSE (notUnderstood);
    CHECK (parser.parse ("把速度设为 120", allTools(), plan, notUnderstood).wasOk());
    CHECK_FALSE (notUnderstood);
}

TEST_CASE ("Parser: a track named like an instrument is still found by its name", "[agent][parser]")
{
    const auto bass = parse ("把“Bass”轨静音");
    REQUIRE (bass.steps.size() == 1);
    requireStep (bass, 0, "set_track_mute", { { "track_name", "Bass" }, { "muted", true } });

    const auto piano = parse ("mute track \"Piano\"");
    REQUIRE (piano.steps.size() == 1);
    requireStep (piano, 0, "set_track_mute", { { "track_name", "Piano" }, { "muted", true } });

    const auto unmuted = parse ("unmute track \"Piano\"");
    REQUIRE (unmuted.steps.size() == 1);
    requireStep (unmuted, 0, "set_track_mute", { { "track_name", "Piano" }, { "muted", false } });

    const auto quieter = parse ("把“Drums”轨调小声");
    REQUIRE (quieter.steps.size() == 1);
    requireStep (quieter, 0, "set_track_volume", { { "track_name", "Drums" }, { "change_db", -3.0 } });

    const auto drumsLevel = parse ("把“Drums”轨音量调到 -6");
    REQUIRE (drumsLevel.steps.size() == 1);
    requireStep (drumsLevel, 0, "set_track_volume", { { "track_name", "Drums" }, { "db", -6.0 } });

    const auto solo = parse ("solo track \"Bass\"");
    REQUIRE (solo.steps.size() == 1);
    requireStep (solo, 0, "set_track_solo", { { "track_name", "Bass" }, { "solo", true } });
}
