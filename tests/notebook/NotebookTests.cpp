// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/notebook/Notebook.h"

#include <catch2/catch_test_macros.hpp>

using namespace aurora::notebook;

namespace
{
    Note note (std::string asked, std::string text) { return { 0, std::move (asked), std::move (text), "2026-12-28", "GPT", { { "page", "https://a.example/x" } } }; }
}

TEST_CASE ("Notebook: finds what fits the question and nothing else", "[notebook]")
{
    Notebook b;
    CHECK (b.find ("富士山多高").empty());
    const auto fuji = b.add (note ("富士山有多高？", "富士山高 3776 公尺。"));
    const auto amp = b.add (note ("Who designed the Fender Bassman?", "Leo Fender and Freddie Tavares."));
    const auto rice = b.add (note ("台中有哪些好吃的滷肉飯", "三家有名的店。"));
    REQUIRE ((fuji > 0 && amp > 0 && rice > 0));

    REQUIRE (b.find ("富士山多高").size() == 1);
    CHECK (b.find ("富士山多高")[0].id == fuji);
    CHECK (b.find ("tell me about the fender bassman").at (0).id == amp);
    CHECK (b.find ("Freddie Tavares").at (0).id == amp);
    for (const char* other : { "你好", "加一轨钢琴", "玉山有多高啊，是台湾最高的吗", "what is the", "", "，。！", "a" })
    {
        INFO (other);
        CHECK (b.find (other).empty());
    }
}

TEST_CASE ("Notebook: the same question replaces, what has no source stays out, deleting is really deleting", "[notebook]")
{
    Notebook b;
    (void) b.add (note ("新专辑哪天出", "三月。"));
    const auto newer = b.add (note ("新专辑哪天出", "延到四月。"));
    REQUIRE (b.all().size() == 1);
    CHECK (b.all()[0].text == "延到四月。");

    auto bare = note ("x y", "z");
    bare.sources = { { "file", "file:///etc/passwd" } };
    CHECK (b.add (bare) == 0);
    CHECK (b.add (note ("", "z")) == 0);
    CHECK (b.add (note ("z", "")) == 0);

    CHECK (b.remove (newer));
    CHECK_FALSE (b.remove (newer));
    CHECK (b.toJson().find ("四月") == std::string::npos);

    for (std::size_t i = 0; i < Notebook::maxNotes + 5; ++i)
        (void) b.add (note ("question " + std::to_string (i), "x"));
    CHECK (b.all().size() == Notebook::maxNotes);
    CHECK (b.all().front().asked == "question 5");
}

TEST_CASE ("Notebook: survives a file, long text is cut between characters, and a broken file changes nothing", "[notebook]")
{
    Notebook b;
    std::string text;
    while (text.size() < 3 * Notebook::maxText)
        text += "蓝";
    (void) b.add (note ("蓝调", text));
    CHECK (b.all()[0].text.size() <= Notebook::maxText);
    CHECK (b.all()[0].text.size() % 3 == 0);
    (void) b.add (note ("引号 \"", "换行\n和 \\"));

    Notebook c;
    REQUIRE (c.fromJson (b.toJson()));
    REQUIRE (c.all().size() == 2);
    CHECK (c.all()[1].text == "换行\n和 \\");
    CHECK (c.all()[1].sources[0].url == "https://a.example/x");
    CHECK (c.all()[1].date == "2026-12-28");

    for (const char* broken : { "", "{", "[]", "{\"notes\": 3}" })
        CHECK_FALSE (c.fromJson (broken));
    CHECK (c.all().size() == 2);
    CHECK (c.fromJson ("{\"notes\": [3, {\"asked\": 5}, null]}"));
    CHECK (c.all().empty());
}
