// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/HelpKnowledge.h"
#include <catch2/catch_test_macros.hpp>

TEST_CASE ("assistant separates questions from commands and answers built-in topics")
{
    using aurora::agent::AssistantIntent;
    using aurora::agent::HelpKnowledge;
    REQUIRE (HelpKnowledge::classify ("怎么录音？") == AssistantIntent::question);
    REQUIRE (HelpKnowledge::classify ("how do I export audio") == AssistantIntent::question);
    REQUIRE (HelpKnowledge::classify ("怎么混音？") == AssistantIntent::question);
    REQUIRE (HelpKnowledge::classify ("what is MIDI?") == AssistantIntent::question);
    REQUIRE (HelpKnowledge::classify ("把速度改成 90") == AssistantIntent::command);
    REQUIRE (HelpKnowledge::classify ("能不能帮我把第一轨静音") == AssistantIntent::command);
    aurora::agent::HelpAnswer answer;
    REQUIRE (HelpKnowledge::answer ("怎么录音？", answer));
    CHECK (answer.topic == "录音");
    CHECK (answer.answer.find ("输入设备") != std::string::npos);
    REQUIRE (HelpKnowledge::answer ("怎么混音？", answer));
    CHECK (answer.suggestedCommand == "总音量调小一点");
    CHECK_FALSE (HelpKnowledge::answer ("为什么月亮是圆的？", answer));
    CHECK (HelpKnowledge::topics().size() >= 9);
}

TEST_CASE ("help knows traditional characters, and whole English words only")
{
    using aurora::agent::HelpKnowledge;
    aurora::agent::HelpAnswer a;
    REQUIRE (HelpKnowledge::answer ("怎麼錄音？", a));
    CHECK (a.topic == "录音");
    CHECK (HelpKnowledge::classify ("怎麼錄音") == aurora::agent::AssistantIntent::question);
    CHECK (HelpKnowledge::asksHow ("在哪裡匯出？"));
    CHECK_FALSE (HelpKnowledge::asksHow ("你最喜歡什麼音樂？"));
    CHECK_FALSE (HelpKnowledge::answer ("What key should a sad song be in?", a));
    CHECK_FALSE (HelpKnowledge::answer ("Can you say that again?", a));
}
