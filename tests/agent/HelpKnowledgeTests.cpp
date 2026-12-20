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
    CHECK (answer.suggestedCommand == "把第一轨音量调小 3 dB");
    CHECK_FALSE (HelpKnowledge::answer ("为什么月亮是圆的？", answer));
    CHECK (HelpKnowledge::topics().size() >= 9);
}
