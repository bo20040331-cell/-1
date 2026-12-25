// SPDX-License-Identifier: AGPL-3.0-only
// M6d: the local language model planner on llama.cpp. The cloud check has no
// real model (1.1 GB), so it uses the small vocabulary-only Qwen2 file that
// ships with llama.cpp: the grammar must parse with the model's tokens and the
// chat prompt must be built in the model's format. If the environment variable
// AURORA_TEST_LLM_MODEL names a real GGUF model, a real plan is made as well.

#include "aurora/agent/Agent.h"
#include "aurora/agent/DawTools.h"
#include "aurora/agent/LocalLlmPlanner.h"
#include "aurora/agent/LocalModelStore.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/TrackCommands.h"
#include "EngineTestHost.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>

using namespace aurora;
using agent::Json;

namespace
{
    struct Project
    {
        engine::EditSession session { tests::getEngineHost() };
        project::ProjectDocument document;
        agent::ToolRegistry tools;

        Project() { REQUIRE (agent::registerDawTools (tools, session, document).wasOk()); }
    };
}

TEST_CASE ("Local model: the plan grammar and chat prompt work with Qwen's vocabulary", "[engine][agent][llm]")
{
    Project p;

    std::unique_ptr<agent::LocalLlmPlanner> planner;
    agent::LocalLlmPlanner::Options options;
    options.vocabOnly = true;
    REQUIRE (agent::LocalLlmPlanner::load (AURORA_TEST_LLAMA_VOCAB, planner, options).wasOk());

    CHECK (planner->checkGrammar (p.tools).wasOk());

    std::string prompt;
    REQUIRE (planner->formatPrompt ("把第二轨静音", p.tools, Json { { "tracks", Json::array() } }, prompt).wasOk());
    CHECK (prompt.find ("<|im_start|>system") != std::string::npos);
    CHECK (prompt.find ("<|im_start|>user\n把第二轨静音") != std::string::npos);
    CHECK (prompt.find ("set_track_solo") != std::string::npos);
    CHECK (prompt.rfind ("<|im_start|>assistant") != std::string::npos);

    agent::Plan plan;
    CHECK (planner->makePlan ("mute track 1", p.tools, nullptr, plan).failed());   // no weights loaded
}

TEST_CASE ("Local model: a missing or broken file fails clearly", "[engine][agent][llm]")
{
    std::unique_ptr<agent::LocalLlmPlanner> planner;
    CHECK (agent::LocalLlmPlanner::load ("no-such-model.gguf", planner).failed());

    const auto junk = juce::File::createTempFile (".gguf");
    REQUIRE (junk.replaceWithText ("not a model"));
    CHECK (agent::LocalLlmPlanner::load (junk.getFullPathName().toStdString(), planner).failed());
    junk.deleteFile();
    CHECK (planner == nullptr);
}

TEST_CASE ("Local model: a real model turns a sentence into a valid plan (only with AURORA_TEST_LLM_MODEL)", "[engine][agent][llm][.model]")
{
    const char* modelPath = std::getenv ("AURORA_TEST_LLM_MODEL");
    if (modelPath == nullptr || *modelPath == 0)
        SKIP ("Set AURORA_TEST_LLM_MODEL to a GGUF model file to run this test");

    Project p;
    REQUIRE (p.document.execute (std::make_unique<engine::AddTrackCommand> (p.session)).wasOk());
    REQUIRE (p.document.execute (std::make_unique<engine::AddTrackCommand> (p.session)).wasOk());

    std::unique_ptr<agent::LocalLlmPlanner> planner;
    REQUIRE (agent::LocalLlmPlanner::load (modelPath, planner).wasOk());

    agent::Agent agentCore (p.tools, p.document.getCommandBus());
    Json project;
    REQUIRE (agentCore.read ("get_project", Json::object(), project).wasOk());

    agent::Plan plan;
    const auto r = planner->makePlan ("please silence the second track, I don't want to hear it", p.tools, project, plan);
    INFO (r.getError());
    REQUIRE (r.wasOk());

    agent::PendingChange change;
    REQUIRE (agentCore.prepare (plan, change).wasOk());
    REQUIRE (agentCore.approve (std::move (change)).succeeded);
    CHECK (p.session.getAudioTracks()[1].muted);
}

TEST_CASE ("Own assistant: base model and adapter work together (only with AURORA_TEST_AGENT_BRAIN)", "[engine][agent][llm][.model]")
{
    const char* folder = std::getenv ("AURORA_TEST_AGENT_BRAIN");
    if (folder == nullptr || *folder == 0)
        SKIP ("Set AURORA_TEST_AGENT_BRAIN to a folder with aurora-agent.json to run this test");

    const auto brain = agent::readAssistantBrain (juce::File (juce::String::fromUTF8 (folder)));
    REQUIRE (brain.isValid());

    Project p;
    for (const char* name : { "Bass", "Drums", "Piano", "Guitar" })
    {
        REQUIRE (p.document.execute (std::make_unique<engine::AddTrackCommand> (p.session)).wasOk());
        REQUIRE (p.document.execute (std::make_unique<engine::RenameTrackCommand> (p.session, p.session.getAudioTracks().back().trackId, name)).wasOk());
    }

    agent::LocalLlmPlanner::Options options;
    options.contextTokens = 1536;
    options.maxOutputTokens = 160;
    options.adapterFile = brain.adapter.getFullPathName().toStdString();
    options.adapterPrompt = brain.systemPrompt;
    std::unique_ptr<agent::LocalLlmPlanner> planner;
    REQUIRE (agent::LocalLlmPlanner::load (brain.base.getFullPathName().toStdString(), planner, options).wasOk());

    agent::Agent agentCore (p.tools, p.document.getCommandBus());
    const auto say = [&] (const char* words)
    {
        Json project;
        REQUIRE (agentCore.read ("get_project", Json::object(), project).wasOk());
        agent::Plan plan;
        auto r = planner->makePlan (words, p.tools, project, plan);
        agent::PendingChange change;
        if (r.wasOk()) r = agentCore.prepare (plan, change);
        if (r.wasOk()) CHECK (agentCore.approve (std::move (change)).succeeded);
        WARN (words << " -> " << (r.wasOk() ? plan.toJson().dump() : r.getError()));
        return r;
    };

    CHECK (say ("把鋼琴關聲音").wasOk());
    CHECK (p.session.getAudioTracks()[2].muted);
    CHECK (say ("貝斯小聲一點").wasOk());
    CHECK (say ("貝斯再小聲一點").wasOk());
    CHECK (p.session.getAudioTracks()[0].volumeDb < -5.0f);
    CHECK (say ("吉他往左一點").wasOk());
    CHECK (p.session.getAudioTracks()[3].pan < 0.0f);
    CHECK (say ("把那個刪掉").failed());
    CHECK (say ("鼓加殘響").failed());
    CHECK (say ("幫我唱一首歌").failed());
    CHECK (p.session.getAudioTracks().size() == 4);
}
