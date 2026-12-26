// SPDX-License-Identifier: AGPL-3.0-only
// Reading a goal ("four bars of C G Am F with drums") and planning it.

#include "aurora/agent/PartWork.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace aurora;
using namespace aurora::agent;
using theory::ChordQuality;

namespace
{
    Json project (const char* signature = "4/4", const char* key = "")
    {
        return { { "time_signature", signature }, { "key", key }, { "tracks", Json::array ({ { { "track", 1 } }, { { "track", 2 } } }) } };
    }
    parts::Goal goalOf (const std::string& text, const Json& p = project())
    {
        const auto r = parts::read (text, p);
        INFO (text << " -> " << r.question);
        REQUIRE (r.goal);
        return *r.goal;
    }
    bool mine (const std::string& text)     { return parts::read (text, project()).isForMe(); }
    std::string asks (const std::string& text, const Json& p = project())
    {
        const auto r = parts::read (text, p);
        INFO (text);
        CHECK_FALSE (r.goal);
        return r.question;
    }
}

TEST_CASE ("A wish for chords and drums is read as a goal", "[agent][parts]")
{
    const auto g = goalOf ("帮我写八小节 C G Am F 的和弦，加上鼓");
    CHECK (g.chordsWanted);
    CHECK (g.drumsWanted);
    CHECK (g.bars == 8);
    CHECK (g.chords == std::vector<parts::Chord> { { 0, ChordQuality::major }, { 7, ChordQuality::major }, { 9, ChordQuality::minor }, { 5, ChordQuality::major } });
    CHECK_FALSE (g.chordsChosenHere);

    CHECK (goalOf ("寫一段 Dm7-G7-Cmaj7 和弦").chords
           == std::vector<parts::Chord> { { 2, ChordQuality::minor7 }, { 7, ChordQuality::dominant7 }, { 0, ChordQuality::major7 } });
    CHECK (goalOf ("写和弦 CGAmF").chords.size() == 4);
    CHECK (goalOf ("write 4 bars of Bb F Gm Eb chords").chords[0] == parts::Chord { 10, ChordQuality::major });
    CHECK (goalOf ("写降E大调的和弦").key.tonic == 3);
    CHECK (goalOf ("写 G 大调 1645 的和弦").chords[1] == parts::Chord { 4, ChordQuality::minor });
    CHECK (goalOf ("写A小调的和弦").chords[0] == parts::Chord { 9, ChordQuality::minor });
    CHECK (goalOf ("write chords in D").chords[0] == parts::Chord { 2, ChordQuality::major });
    CHECK (goalOf ("写两小节 C G Am F 和弦").chordsPerBar == 2);
    CHECK (goalOf ("写 C G Am F 的和弦，速度 90").tempo == 90.0);
    CHECK (goalOf ("写一段爵士和弦").chords[0].quality == ChordQuality::minor7);
    CHECK (goalOf ("用电钢琴写一段和弦").instrument == "electric_piano");
    CHECK (goalOf ("写一段和弦", project ("4/4", "G major")).chords[0].root == 7);
    CHECK (goalOf ("写一段和弦").chordsChosenHere);
    CHECK (goalOf ("写一段伴奏").drumsWanted);

    const auto drums = goalOf ("来一段舞曲的鼓");
    CHECK_FALSE (drums.chordsWanted);
    CHECK (drums.groove == parts::Groove::fourOnTheFloor);
    CHECK_FALSE (goalOf ("write A drum beat").chordsWanted);
    CHECK (goalOf ("你能帮我写一段鼓吗？").drumsWanted);
    CHECK (goalOf ("写一段鼓", project ("6/8")).beatsPerBar == Catch::Approx (3.0));
}

TEST_CASE ("What is no wish for a part is left alone", "[agent][parts]")
{
    for (const auto* text : { "你好", "加一轨鼓", "写一首歌", "写一段旋律", "怎么写和弦？", "你会写和弦吗", "我昨天写了一段和弦", "不要写鼓", "别写和弦", "删掉写好的和弦",
                              "把第二轨的鼓静音", "写得不错，鼓励一下", "编辑和弦", "what chords can you write", "how do I write drums", "delete the chords", "", "C", "写 C",
                              "把鼓换成钢琴", "我写了鼓", "写贝斯" })
    {
        INFO (text);
        CHECK_FALSE (mine (text));
    }
}

TEST_CASE ("What cannot be done is said instead of done wrongly", "[agent][parts]")
{
    CHECK (asks ("写 Cdim G 的和弦").find ("Cdim") != std::string::npos);
    CHECK (asks ("写 Csus4 C 的和弦").find ("Csus4") != std::string::npos);
    CHECK (asks ("写 C/E F 的和弦").find ("C/E") != std::string::npos);
    CHECK (asks ("写 C9 F 的和弦").find ("C9") != std::string::npos);
    CHECK_FALSE (asks ("写 C 大调 1745 的和弦").empty());
    CHECK_FALSE (asks ("写 100 小节的鼓").empty());
    CHECK_FALSE (asks ("写 99999999999999 小节的鼓").empty());
    CHECK_FALSE (asks ("写 0 小节的鼓").empty());
    CHECK_FALSE (asks ("写三小节 C G Am F 的和弦").empty());
    CHECK_FALSE (asks ("写两小节 C G Am F 的和弦", project ("3/4")).empty());
    CHECK_FALSE (asks ("写一段爵士鼓").empty());
    CHECK_FALSE (asks ("用吉他写一段和弦").empty());
    CHECK_FALSE (asks ("写一段鼓，速度 10").empty());
}

TEST_CASE ("The plan touches new tracks only, in every attempt", "[agent][parts]")
{
    const auto g = goalOf ("写 C G Am F 的和弦加鼓，速度 100");
    for (int attempt = 0; attempt < parts::maxAttempts; ++attempt)
    {
        const auto p = parts::plan (g, project(), attempt);
        REQUIRE (p.steps.size() == 11);
        CHECK (p.steps[0].tool == "set_tempo");
        for (const auto& s : p.steps)
            if (s.arguments.contains ("track"))
                CHECK (s.arguments.at ("track").get<int>() >= 3);
    }
    CHECK (parts::plan (g, project(), 0).toJson() != parts::plan (g, project(), 1).toJson());
}
