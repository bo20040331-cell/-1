// SPDX-License-Identifier: AGPL-3.0-only
// M6e: the cloud model tier without a network: the request AURORA sends,
// how the answer (and every kind of error) is read, and the monthly limit.

#include "aurora/agent/CloudModel.h"
#include "aurora/agent/LlmPlanPrompt.h"

#include <catch2/catch_test_macros.hpp>

using namespace aurora;
using namespace aurora::agent::cloud;
using agent::Json;

namespace
{
    CloudSettings usableSettings()
    {
        CloudSettings s;
        s.enabled = true;
        s.apiKey = "test-key";
        s.monthlyRequestLimit = 2;
        return s;
    }

    std::string header (const HttpRequest& r, const std::string& name)
    {
        for (const auto& [n, v] : r.headers)
            if (n == name)
                return v;
        return {};
    }
}

TEST_CASE ("Cloud model: the request carries only the prompt and the sentence", "[agent][cloud]")
{
    const auto settings = usableSettings();
    const auto request = buildAnthropicRequest (settings, "SYSTEM PROMPT", "把第二轨静音");

    CHECK (request.url == "https://api.anthropic.com/v1/messages");
    CHECK (header (request, "x-api-key") == "test-key");
    CHECK (header (request, "anthropic-version") == anthropicVersion);
    CHECK (header (request, "content-type") == "application/json");

    const auto body = Json::parse (request.body);
    CHECK (body["model"] == "claude-opus-5-5");
    CHECK (body["system"] == "SYSTEM PROMPT");
    REQUIRE (body["messages"].size() == 1);
    CHECK (body["messages"][0]["role"] == "user");
    CHECK (body["messages"][0]["content"] == "把第二轨静音");
    CHECK (body["output_config"]["effort"] == "low");
    CHECK (body["max_tokens"].get<int>() > 0);
    CHECK (! body.contains ("thinking"));          // always on for this model; sending "disabled" is an error

    // The key is only in the header, never in the body.
    CHECK (request.body.find ("test-key") == std::string::npos);

    // Refusal fallback for the models that take it, not for others.
    CHECK (body["fallbacks"] == "default");
    CHECK (header (request, "anthropic-beta") == "server-side-fallback-2026-07-01");

    auto haiku = settings;
    haiku.model = "claude-haiku-5-5";
    const auto other = buildAnthropicRequest (haiku, "S", "x");
    CHECK (! Json::parse (other.body).contains ("fallbacks"));
    CHECK (header (other, "anthropic-beta").empty());
}

TEST_CASE ("Cloud model: answers are read, thinking blocks skipped", "[agent][cloud]")
{
    const Json ok = {
        { "content", Json::array ({ { { "type", "thinking" }, { "thinking", "" } },
                                    { { "type", "text" }, { "text", "{\"summary\": \"Mute\", " } },
                                    { { "type", "text" }, { "text", "\"steps\": []}" } } }) },
        { "stop_reason", "end_turn" },
        { "usage", { { "input_tokens", 1200 }, { "output_tokens", 80 } } }
    };

    CloudAnswer answer;
    REQUIRE (readAnthropicResponse (200, ok.dump(), answer).wasOk());
    CHECK (answer.text == "{\"summary\": \"Mute\", \"steps\": []}");
    CHECK (answer.inputTokens == 1200);
    CHECK (answer.outputTokens == 80);

    // The text then goes through the same reader as the local model's answer.
    const Json planText = {
        { "content", Json::array ({ { { "type", "text" }, { "text",
            "{\"summary\": \"Mute track 2\", \"steps\": [{\"tool\": \"set_track_mute\", \"arguments\": {\"track\": 2, \"muted\": true}, \"explanation\": \"Mute track 2\"}]}" } } }) },
        { "stop_reason", "end_turn" }
    };
    REQUIRE (readAnthropicResponse (200, planText.dump(), answer).wasOk());
    agent::Plan plan;
    REQUIRE (agent::llm::parsePlanOutput (answer.text, "mute 2", plan).wasOk());
    CHECK (plan.steps.size() == 1);
    CHECK (plan.steps[0].tool == "set_track_mute");
}

TEST_CASE ("Cloud model: every kind of error becomes a short message", "[agent][cloud]")
{
    CloudAnswer answer;
    answer.text = "unchanged";

    const auto failsWith = [&] (int status, const std::string& body, const std::string& part)
    {
        const auto r = readAnthropicResponse (status, body, answer);
        INFO (status << " " << body << " -> " << r.getError());
        CHECK (r.failed());
        CHECK (r.getError().find (part) != std::string::npos);
    };

    failsWith (0, "", "Could not reach");
    failsWith (401, R"({"type":"error","error":{"type":"authentication_error","message":"invalid x-api-key"}})", "API key");
    failsWith (429, "{}", "rate-limited");
    failsWith (529, "{}", "overloaded");
    failsWith (400, R"({"type":"error","error":{"type":"invalid_request_error","message":"Your credit balance is too low"}})", "credit balance");
    failsWith (500, "<html>oops</html>", "HTTP 500");
    failsWith (200, "not json", "could not be read");
    failsWith (200, R"({"content":[],"stop_reason":"refusal"})", "declined");
    failsWith (200, R"({"content":[{"type":"text","text":"{\"summ"}],"stop_reason":"max_tokens"})", "cut off");
    failsWith (200, R"({"content":[{"type":"thinking","thinking":""}],"stop_reason":"end_turn"})", "empty");

    CHECK (answer.text == "unchanged");   // a failure leaves the output alone

    // A very long provider message is shortened.
    const auto longMessage = Json { { "error", { { "message", std::string (1000, 'x') } } } }.dump();
    const auto r = readAnthropicResponse (400, longMessage, answer);
    CHECK (r.getError().size() < 300);
}

TEST_CASE ("Cloud model: the monthly limit", "[agent][cloud]")
{
    auto settings = usableSettings();   // limit 2
    CloudUsage usage;

    REQUIRE (reserveRequest (usage, settings, "2026-12").wasOk());
    REQUIRE (reserveRequest (usage, settings, "2026-12").wasOk());
    CHECK (usage.requests == 2);
    CHECK (usage.month == "2026-12");

    const auto third = reserveRequest (usage, settings, "2026-12");
    CHECK (third.failed());
    CHECK (third.getError().find ("limit") != std::string::npos);
    CHECK (usage.requests == 2);

    recordTokens (usage, 1000, 50);
    recordTokens (usage, -5, -5);   // nonsense from a provider is ignored
    CHECK (usage.inputTokens == 1000);
    CHECK (usage.outputTokens == 50);

    // A new month starts from zero.
    REQUIRE (reserveRequest (usage, settings, "2027-01").wasOk());
    CHECK (usage.month == "2027-01");
    CHECK (usage.requests == 1);
    CHECK (usage.inputTokens == 0);

    // Saved and read back.
    CloudUsage back;
    REQUIRE (CloudUsage::fromJson (Json::parse (usage.toJson().dump()), back));
    CHECK (back.month == "2027-01");
    CHECK (back.requests == 1);

    // A damaged record is refused (never read as "nothing used"), without throwing.
    for (const auto* text : { R"("junk")", R"({"month":"2027-01","requests":-3,"input_tokens":0,"output_tokens":0})",
                              R"({"month":"2027-01","requests":"5","input_tokens":0,"output_tokens":0})",
                              R"({"month":"2027-01","requests":99999999999999999999,"input_tokens":0,"output_tokens":0})",
                              R"({"month":"2027-01","requests":1e30,"input_tokens":0,"output_tokens":0})",
                              R"({"month":"2027-01","requests":3,"input_tokens":18446744073709551615,"output_tokens":0})",
                              R"({"month":7,"requests":3,"input_tokens":0,"output_tokens":0})",
                              R"({"requests":3,"input_tokens":0,"output_tokens":0})" })
    {
        INFO (text);
        CloudUsage read;
        bool ok = true;
        CHECK_NOTHROW (ok = CloudUsage::fromJson (Json::parse (text), read));
        CHECK_FALSE (ok);
    }

    // What a damaged record becomes: this month used up, whatever limit is set.
    auto damaged = CloudUsage::usedUpFor ("2027-01");
    settings.monthlyRequestLimit = CloudSettings::maxMonthlyRequestLimit;
    CHECK (reserveRequest (damaged, settings, "2027-01").failed());
    settings.monthlyRequestLimit = 2;

    // Switched off, no key, or a limit of 0: nothing is sent and nothing counted.
    CloudUsage fresh;
    settings.enabled = false;
    CHECK (reserveRequest (fresh, settings, "2026-12").failed());
    settings = usableSettings();
    settings.apiKey.clear();
    CHECK (reserveRequest (fresh, settings, "2026-12").failed());
    settings = usableSettings();
    settings.monthlyRequestLimit = 0;
    CHECK (! settings.isUsable());
    CHECK (reserveRequest (fresh, settings, "2026-12").failed());
    CHECK (fresh.requests == 0);

    CHECK (currentMonth().size() == 7);
}
