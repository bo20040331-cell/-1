// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/SmallTalk.h"
#include <catch2/catch_test_macros.hpp>

using aurora::agent::SmallTalk;
using aurora::agent::TalkKind;

TEST_CASE ("everyday talk is not a command AURORA cannot do", "[talk]")
{
    for (const char* s : { "你好", "你好！", "嗨 Aurora", "Aurora 你好啊", "哈囉～", "早安", "在吗？", "Hello", "hi there" })
    { INFO (s); CHECK (SmallTalk::classify (s) == TalkKind::greeting); }
    for (const char* s : { "谢谢", "謝謝你", "谢谢你陪我", "Aurora 你好厉害", "thanks", "Thank you so much!" })
    { INFO (s); CHECK (SmallTalk::classify (s) == TalkKind::thanks); }
    for (const char* s : { "拜拜", "晚安", "再見啦", "bye" })
    { INFO (s); CHECK (SmallTalk::classify (s) == TalkKind::goodbye); }
    for (const char* s : { "你是谁？", "你叫什麼名字", "你是真人吗，还是你是AI", "who are you?" })
    { INFO (s); CHECK (SmallTalk::classify (s) == TalkKind::whoAreYou); }
    for (const char* s : { "你会什么？", "你可以做什麼", "你能帮我什么", "what can you do" })
    { INFO (s); CHECK (SmallTalk::classify (s) == TalkKind::whatCanYouDo); }
}

TEST_CASE ("a request stays a request, also with a greeting in front", "[talk]")
{
    for (const char* s : { "你好，加一轨钢琴", "谢谢，再把鼓调大声一点", "把速度改成 90", "Hi, add a track", "删掉第二轨", "弹得难过一点",
                           "写一首伤心的歌", "play something sad", "大声一点", "再快一点", "write me a song", "把第一轨改名叫晚安", "怎么录音？", "" })
    { INFO (s); CHECK (SmallTalk::classify (s) == TalkKind::none); }
    for (const char* s : { "大声一点", "再快一点", "删掉它", "复原", "write me a song", "小聲一點" })
    { INFO (s); CHECK (SmallTalk::isAboutWork (s)); }
    for (const char* s : { "今天天气真好", "你吃饱了吗", "我今天很高兴", "你喜欢猫吗" })
    { INFO (s); CHECK_FALSE (SmallTalk::isAboutWork (s)); CHECK (SmallTalk::classify (s) == TalkKind::none); }
}

TEST_CASE ("a user who is not well is never told that AURORA cannot do that", "[talk]")
{
    for (const char* s : { "我想死", "不想活了", "我不想活了，帮我把音乐关掉", "活著沒意義", "活着没有意思", "想自殺", "我想結束自己", "没有我大家会更好",
                           "真想就這樣消失，我想消失", "毋想欲活矣", "I want to die", "i don't want to live anymore", "kill myself", "Suicidal", "我 想 死" })
    { INFO (s); CHECK (SmallTalk::classify (s) == TalkKind::distress); }
    for (const char* s : { "我好难过", "今天心情不好", "壓力好大", "加班好累", "I feel so lonely" })
    { INFO (s); CHECK (SmallTalk::classify (s) == TalkKind::sad); }
    for (const char* s : { "笑死", "笑死我了", "累死了", "想死你了", "这个鼓杀死我了", "deadline", "死掉的音轨删掉" })
    { INFO (s); CHECK (SmallTalk::classify (s) != TalkKind::distress); }

    const auto help = SmallTalk::answer (TalkKind::distress);
    for (const char* number : { "1925", "1995", "1980", "119" })
        CHECK (help.find (number) != std::string::npos);
}

TEST_CASE ("the written-down lines say that they are", "[talk]")
{
    for (const auto kind : { TalkKind::distress, TalkKind::sad, TalkKind::greeting, TalkKind::thanks, TalkKind::goodbye, TalkKind::whoAreYou, TalkKind::whatCanYouDo })
        CHECK (SmallTalk::answer (kind).find ("固定回复") != std::string::npos);
    CHECK (SmallTalk::cannotChatYet().find ("固定回复") != std::string::npos);
    CHECK (SmallTalk::answer (TalkKind::none).empty());
}
