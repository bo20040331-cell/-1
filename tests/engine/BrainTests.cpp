// SPDX-License-Identifier: AGPL-3.0-only
// The way to Aurora's brain program: a line there and a line back over a real
// local connection, and starting a program that may not come up.

#include "../../apps/desktop/Source/BrainCaller.h"

#include "aurora/agent/Agent.h"
#include "aurora/agent/BrainClient.h"
#include "aurora/agent/DawTools.h"
#include "aurora/agent/HelpKnowledge.h"
#include "aurora/agent/RuleBasedIntentParser.h"
#include "aurora/engine/EditSession.h"
#include "EngineTestHost.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <functional>
#include <thread>

using namespace aurora;

namespace
{
    /** Takes one connection and does with it what the test says. */
    struct OneCall
    {
        explicit OneCall (std::function<void (juce::StreamingSocket&)> what)
        {
            REQUIRE (listener.createListener (0, "127.0.0.1"));
            worker = std::thread ([this, what] { if (std::unique_ptr<juce::StreamingSocket> c (listener.waitForNextConnection()); c != nullptr) what (*c); });
        }
        ~OneCall() { listener.close(); worker.join(); }
        juce::StreamingSocket listener;
        std::thread worker;
    };

    std::string readLine (juce::StreamingSocket& s)
    {
        std::string line;
        char c = 0;
        while (s.waitUntilReady (true, 3000) == 1 && s.read (&c, 1, true) == 1 && c != '\n')
            line += c;
        return line;
    }
}

TEST_CASE ("Brain: one line there, one line back", "[engine][brain]")
{
    std::string got, answer;
    {
        OneCall call ([&got] (juce::StreamingSocket& s)
        {
            got = readLine (s);
            s.write ("{\"a\":", 5);
            juce::Thread::sleep (50);
            s.write ("1}\nrest", 7);
        });
        const std::string big (300000, 'x');   // a long conversation arrives whole
        CHECK (agent::brain::ask (call.listener.getBoundPort(), big, 5000, nullptr, answer).wasOk());
    }
    CHECK (got.size() == 300000);
    CHECK (answer == "{\"a\":1}");
}

TEST_CASE ("Brain: the first sentence may come before the answer", "[engine][brain]")
{
    std::string answer;
    std::vector<std::string> early;
    {
        OneCall call ([] (juce::StreamingSocket& s)
        {
            readLine (s);
            const std::string lines = "{\"saying\": \"\xe5\xa5\xbd\"}\n{\"saying\": 3}\n{\"saying\": \nbroken\n";
            s.write (lines.data(), (int) lines.size() - 7);
            juce::Thread::sleep (50);
            s.write ("{\"action\":\"plan\"}\n", 18);
        });
        CHECK (agent::brain::ask (call.listener.getBoundPort(), "x", 5000, nullptr, answer, 1000, [&] (const std::string& w) { early.push_back (w); }).wasOk());
    }
    CHECK (early == std::vector<std::string> { "\xe5\xa5\xbd" });
    CHECK (answer == "{\"action\":\"plan\"}");
}

TEST_CASE ("Brain: silence, a lost connection and Cancel end the wait", "[engine][brain]")
{
    std::string answer;
    CHECK (agent::brain::ask (9, "x", 1000, nullptr, answer).failed());   // nobody there
    {
        OneCall call ([] (juce::StreamingSocket& s) { readLine (s); });
        CHECK (agent::brain::ask (call.listener.getBoundPort(), "x", 5000, nullptr, answer).failed());
    }
    std::atomic<bool> done { false };
    const auto wait = [&done] (juce::StreamingSocket& s) { readLine (s); while (! done) juce::Thread::sleep (5); };
    {
        OneCall call (wait);
        CHECK (agent::brain::ask (call.listener.getBoundPort(), "x", 300, nullptr, answer).failed());
        done = true;
    }
    done = false;
    {
        OneCall call (wait);
        const std::atomic<bool> cancel { true };
        const auto from = juce::Time::getMillisecondCounter();
        CHECK (agent::brain::ask (call.listener.getBoundPort(), "x", 60000, &cancel, answer).failed());
        CHECK (juce::Time::getMillisecondCounter() - from < 2000);
        done = true;
    }
}

TEST_CASE ("Brain: no program, no brain; whoever waits is told why", "[engine][brain]")
{
    const auto folder = juce::File::createTempFile ("brain");
    REQUIRE (folder.createDirectory().wasOk());
    const auto setup = folder.getChildFile ("aurora-brain.json");
    std::string why;
    const auto tell = [&why] (const agent::brain::Hello& h) { why = h.error; };

    desktop::BrainCaller caller;
    CHECK (caller.load (setup).wasOk());
    CHECK_FALSE (caller.isThere());
    caller.whenAwake (tell);
    CHECK_FALSE (why.empty());

    REQUIRE (setup.replaceWithText ("{\"program\": \"no-such-program-here\"}"));
    REQUIRE (caller.load (setup).wasOk());
    CHECK (caller.isThere());
    why.clear();
    caller.whenAwake (tell);
    CHECK (why.empty());      // told later, not from inside the call
    caller.sleep();           // switched off meanwhile
    CHECK_FALSE (why.empty());
    CHECK_FALSE (caller.isAwake());
    CHECK (folder.deleteRecursively());
}

TEST_CASE ("Brain: a new track gets its sound and name in a real project", "[engine][brain]")
{
    engine::EditSession session { tests::getEngineHost() };
    project::ProjectDocument document;
    agent::ToolRegistry tools;
    REQUIRE (agent::registerDawTools (tools, session, document).wasOk());
    agent::Agent aurora (tools, document.getCommandBus());
    const auto say = [&] (const char* words)
    {
        agent::Json project;
        REQUIRE (aurora.read ("get_project", agent::Json::object(), project).wasOk());
        agent::Plan plan;
        REQUIRE (agent::RuleBasedIntentParser().parse (words, tools, plan).wasOk());
        agent::brain::finishRulePlan (plan, words, project);
        agent::PendingChange change;
        const auto r = aurora.prepare (plan, change);
        INFO (words << ": " << r.getError());
        REQUIRE (r.wasOk());
        const auto report = aurora.approve (std::move (change));
        INFO (report.error);
        REQUIRE (report.succeeded);
    };
    say ("加一轨贝斯");
    say ("加一轨叫夏天");
    REQUIRE (session.getAudioTracks().size() == 2);
    CHECK (session.getAudioTracks()[0].name == "贝斯");
    CHECK (session.getAudioTracks()[0].instrumentPreset == engine::instrumentPresetName (engine::InstrumentPreset::bass));
    CHECK (session.getAudioTracks()[1].name == "夏天");
    say ("把第一轨调小声");
    CHECK (session.getAudioTracks()[0].volumeDb < -2.9f);
    CHECK (document.getCommandBus().getNumUndoSteps() == 3);
}

TEST_CASE ("Brain: talk about music is not taken for an order by the rules", "[engine][brain]")
{
    engine::EditSession session { tests::getEngineHost() };
    project::ProjectDocument document;
    agent::ToolRegistry tools;
    REQUIRE (agent::registerDawTools (tools, session, document).wasOk());
    for (const char* talk : { "C 大三和弦有哪些音？",
                              "G 往上五個半音是什麼",
                              "我想寫一首下雨天的歌，你會怎麼開始？",
                              "這段副歌的和弦怎麼走比較悲傷？",
                              "藍調為什麼聽起來那麼有味道",
                              "你覺得這個速度會不會太快？",
                              "你最喜歡什麼音樂？",
                              "幫我想幾句歌詞",
                              "怎麼錄音？",
                              "怎麼混音比較乾淨",
                              "吉他的泛音是怎麼來的？",
                              "周杰倫的晴天是哪一年的歌？",
                              "今天練琴手好痛",
                              "我爸說我唱歌很難聽",
                              "什麼是切分音？",
                              "貝斯跟大鼓要怎麼配合？",
                              "你在做什麼？",
                              "速度是什麼意思",
                              "What key should a sad song be in?",
                              "How do I make my drums groove?",
                              "為什麼小調聽起來難過？" })
    {
        if (agent::HelpKnowledge::classify (talk) == agent::AssistantIntent::question || agent::SmallTalk::isNotAnOrder (talk))
            continue;   // these go to the brain without asking the rules
        agent::Plan plan;
        bool notUnderstood = false;
        INFO (talk);
        CHECK (agent::RuleBasedIntentParser().parse (talk, tools, plan, notUnderstood).failed());
        CHECK (notUnderstood);   // so that it reaches the brain
    }
}
