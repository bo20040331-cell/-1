// SPDX-License-Identifier: AGPL-3.0-only
// M6d: SHA-256 (download check), and what a language model is told and how
// its answer is read. No model needed.

#include "aurora/agent/LlmPlanPrompt.h"
#include "aurora/agent/Sha256.h"

#include <catch2/catch_test_macros.hpp>

using namespace aurora;
using agent::Json;
using core::Result;

namespace
{
    agent::ToolRegistry tools()
    {
        agent::ToolRegistry r;
        const auto noCommand = [] (const Json&, std::unique_ptr<commands::Command>&) { return Result::ok(); };

        agent::Tool mute;
        mute.spec.name = "set_track_mute";
        mute.spec.description = "Mute or unmute a track.";
        mute.spec.parameters = { { "track", agent::ParameterType::integer, "Track number", false, 1.0, std::nullopt, {} },
                                 { "track_name", agent::ParameterType::string, "", false, std::nullopt, std::nullopt, {} },
                                 { "muted", agent::ParameterType::boolean, "", true, std::nullopt, std::nullopt, {} } };
        mute.spec.oneOf = { { "track" }, { "track_name" } };
        mute.makeCommand = noCommand;
        REQUIRE (r.add (std::move (mute)).wasOk());

        agent::Tool kind;
        kind.spec.name = "add_track";
        kind.spec.description = "Add a track.";
        kind.spec.parameters = { { "kind", agent::ParameterType::string, "", false, std::nullopt, std::nullopt, { "audio", "instrument" } } };
        kind.makeCommand = noCommand;
        REQUIRE (r.add (std::move (kind)).wasOk());

        agent::Tool read;
        read.spec.name = "get_project";
        read.spec.description = "Read the project.";
        read.spec.modifiesProject = false;
        read.read = [] (const Json&, Json&) { return Result::ok(); };
        REQUIRE (r.add (std::move (read)).wasOk());
        return r;
    }
}

TEST_CASE ("SHA-256 matches the standard test vectors", "[agent][llm]")
{
    CHECK (agent::Sha256::ofText ("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK (agent::Sha256::ofText ("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK (agent::Sha256::ofText ("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")
           == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    // A million "a", fed in uneven pieces.
    agent::Sha256 h;
    const std::string chunk (999, 'a');
    std::size_t fed = 0;
    while (fed + chunk.size() <= 1000000) { h.update (chunk); fed += chunk.size(); }
    h.update (std::string (1000000 - fed, 'a'));
    CHECK (h.finishHex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE ("LLM prompt: lists only the modifying tools, their arguments and the project", "[agent][llm]")
{
    const auto r = tools();
    const auto prompt = agent::llm::buildSystemPrompt (r, Json { { "tracks", Json::array ({ { { "track", 1 }, { "name", "Drums" } } }) } });

    CHECK (prompt.find ("set_track_mute") != std::string::npos);
    CHECK (prompt.find ("add_track") != std::string::npos);
    CHECK (prompt.find ("- get_project") == std::string::npos);        // read-only tools are not offered as steps
    CHECK (prompt.find ("one of \"audio\" \"instrument\"") != std::string::npos);
    CHECK (prompt.find ("Give exactly one of: track track_name") != std::string::npos);
    CHECK (prompt.find ("\"Drums\"") != std::string::npos);              // the project is included
    CHECK (prompt.find ("{\"error\"") != std::string::npos);             // and how to refuse
}

TEST_CASE ("LLM grammar: only the registered modifying tools can be named", "[agent][llm]")
{
    const auto grammar = agent::llm::buildPlanGrammar (tools());
    CHECK (grammar.find ("root ::=") == 0);
    CHECK (grammar.find ("\"\\\"set_track_mute\\\"\"") != std::string::npos);
    CHECK (grammar.find ("\"\\\"add_track\\\"\"") != std::string::npos);
    CHECK (grammar.find ("get_project") == std::string::npos);
    CHECK (grammar.find ("refusal") != std::string::npos);
}

TEST_CASE ("LLM answer: a plan, a refusal, or a clear failure", "[agent][llm]")
{
    agent::Plan plan;
    REQUIRE (agent::llm::parsePlanOutput (R"( {"summary":"Mute drums","steps":[{"tool":"set_track_mute","arguments":{"track":1,"muted":true},"explanation":"Mute track 1"}]} )",
                                          "mute the drums", plan).wasOk());
    CHECK (plan.request == "mute the drums");
    CHECK (plan.summary == "Mute drums");
    REQUIRE (plan.steps.size() == 1);
    CHECK (plan.steps[0].arguments == Json { { "track", 1 }, { "muted", true } });

    agent::Plan untouched;
    untouched.summary = "keep";

    const auto refused = agent::llm::parsePlanOutput (R"({"error":"还不会写歌"})", "写歌", untouched);
    REQUIRE (refused.failed());
    CHECK (refused.getError() == "还不会写歌");

    CHECK (agent::llm::parsePlanOutput ("", "x", untouched).failed());
    CHECK (agent::llm::parsePlanOutput ("{not json}", "x", untouched).failed());
    CHECK (agent::llm::parsePlanOutput (R"({"summary":"x","steps":[]})", "x", untouched).failed());
    CHECK (agent::llm::parsePlanOutput (R"({"summary":"x","steps":[{"arguments":{}}]})", "x", untouched).failed());
    CHECK (untouched.summary == "keep");
}
