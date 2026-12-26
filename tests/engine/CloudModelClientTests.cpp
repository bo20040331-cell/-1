// SPDX-License-Identifier: AGPL-3.0-only
// M6e: the cloud request over a real HTTP connection, to a small server on
// 127.0.0.1 that plays the provider (no key, no internet, nothing billed).

#include "aurora/agent/CloudModelClient.h"
#include "aurora/agent/LlmPlanPrompt.h"
#include "aurora/agent/WebLookup.h"

#include <juce_core/juce_core.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <thread>

using namespace aurora;
using namespace aurora::agent::cloud;
using agent::Json;

namespace
{
    /** Answers one HTTP request with a fixed status and body and keeps what it received. */
    class FakeProvider final : private juce::Thread
    {
    public:
        FakeProvider (int statusToSend, std::string bodyToSend)
            : juce::Thread ("Fake cloud provider"), status (statusToSend), body (std::move (bodyToSend))
        {
            REQUIRE (listener.createListener (0, "127.0.0.1"));
            startThread();
        }

        ~FakeProvider() override
        {
            listener.close();
            stopThread (5000);
        }

        std::string url() const { return "http://127.0.0.1:" + std::to_string (listener.getBoundPort()) + "/v1/messages"; }

        std::string received;

    private:
        void run() override
        {
            std::unique_ptr<juce::StreamingSocket> client (listener.waitForNextConnection());
            if (client == nullptr)
                return;

            std::string data;
            char buffer[4096];

            // Read the headers, then Content-Length bytes of body.
            for (;;)
            {
                if (client->waitUntilReady (true, 5000) != 1)
                    return;
                const auto n = client->read (buffer, sizeof (buffer), false);
                if (n <= 0)
                    return;
                data.append (buffer, static_cast<size_t> (n));

                const auto headerEnd = data.find ("\r\n\r\n");
                if (headerEnd == std::string::npos)
                    continue;

                const auto lower = juce::String (data.substr (0, headerEnd)).toLowerCase().toStdString();
                const auto at = lower.find ("content-length:");
                const auto length = at == std::string::npos ? 0 : std::stoul (lower.substr (at + 15));
                if (data.size() >= headerEnd + 4 + length)
                    break;
            }

            received = data;
            const auto reply = "HTTP/1.1 " + std::to_string (status) + " X\r\nContent-Type: application/json\r\nContent-Length: "
                               + std::to_string (body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            client->write (reply.data(), static_cast<int> (reply.size()));
            juce::Thread::sleep (100);
        }

        juce::StreamingSocket listener;
        int status;
        std::string body;
    };

    CloudSettings settings()
    {
        CloudSettings s;
        s.enabled = true;
        s.apiKey = "test-key-123";
        return s;
    }
}

TEST_CASE ("Cloud model: a plan comes back over HTTP", "[engine][agent][cloud]")
{
    const Json answer = {
        { "content", Json::array ({ { { "type", "text" }, { "text",
            "{\"summary\": \"Mute track 2\", \"steps\": [{\"tool\": \"set_track_mute\", \"arguments\": {\"track\": 2, \"muted\": true}, \"explanation\": \"Mute track 2\"}]}" } } }) },
        { "stop_reason", "end_turn" },
        { "usage", { { "input_tokens", 900 }, { "output_tokens", 60 } } }
    };

    FakeProvider provider (200, answer.dump());

    CloudAnswer got;
    REQUIRE (askForPlan (settings(), "SYSTEM", "mute track 2", nullptr, got, provider.url()).wasOk());
    CHECK (got.inputTokens == 900);

    agent::Plan plan;
    REQUIRE (agent::llm::parsePlanOutput (got.text, "mute track 2", plan).wasOk());
    CHECK (plan.steps.at (0).tool == "set_track_mute");

    // What went over the wire: a POST with the key in a header and the sentence in the body.
    CHECK (provider.received.rfind ("POST /v1/messages", 0) == 0);
    const auto lower = juce::String (provider.received).toLowerCase().toStdString();
    CHECK (lower.find ("x-api-key: test-key-123") != std::string::npos);
    CHECK (lower.find ("anthropic-version: 2026-10-21") != std::string::npos);
    const auto body = Json::parse (provider.received.substr (provider.received.find ("\r\n\r\n") + 4));
    CHECK (body["messages"][0]["content"] == "mute track 2");
}

TEST_CASE ("Cloud model: an HTTP error keeps the provider's reason", "[engine][agent][cloud]")
{
    FakeProvider provider (400, R"({"type":"error","error":{"type":"invalid_request_error","message":"Your credit balance is too low"}})");

    CloudAnswer got;
    const auto r = askForPlan (settings(), "SYSTEM", "x", nullptr, got, provider.url());
    REQUIRE (r.failed());
    CHECK (r.getError().find ("credit balance") != std::string::npos);
}

TEST_CASE ("Cloud model: no server answers", "[engine][agent][cloud]")
{
    int port = 0;
    {
        juce::StreamingSocket s;   // a port that was free a moment ago
        REQUIRE (s.createListener (0, "127.0.0.1"));
        port = s.getBoundPort();
    }

    CloudAnswer got;
    const auto r = askForPlan (settings(), "SYSTEM", "x", nullptr, got, "http://127.0.0.1:" + std::to_string (port) + "/v1/messages");
    REQUIRE (r.failed());
    CHECK (r.getError().find ("Could not reach") != std::string::npos);

    std::atomic<bool> cancelled { true };
    CHECK (askForPlan (settings(), "SYSTEM", "x", &cancelled, got, "http://127.0.0.1:" + std::to_string (port) + "/v1/messages").failed());
}

TEST_CASE ("Cloud model: Cancel stops a request the server never answers", "[engine][agent][cloud]")
{
    // A server that takes the connection and the request, then says nothing.
    juce::StreamingSocket listener;
    REQUIRE (listener.createListener (0, "127.0.0.1"));
    std::atomic<bool> stop { false };
    std::thread server ([&]
    {
        std::unique_ptr<juce::StreamingSocket> client (listener.waitForNextConnection());
        char buffer[4096];
        while (! stop && client != nullptr)
            if (client->waitUntilReady (true, 50) == 1 && client->read (buffer, sizeof (buffer), false) <= 0)
                break;
    });

    std::atomic<bool> cancel { false };
    std::thread canceller ([&] { juce::Thread::sleep (500); cancel = true; });

    CloudAnswer got;
    const auto started = std::chrono::steady_clock::now();
    const auto r = askForPlan (settings(), "SYSTEM", "x", &cancel, got,
                               "http://127.0.0.1:" + std::to_string (listener.getBoundPort()) + "/v1/messages");
    const auto took = std::chrono::steady_clock::now() - started;

    canceller.join();
    stop = true;
    listener.close();
    server.join();

    CHECK (r.failed());
    CHECK (r.getError() == "Cancelled");
    CHECK (took < std::chrono::seconds (5));   // not the 120 s timeout
}

TEST_CASE ("Looking up: one GET with the words and nothing else, and its answer", "[engine][agent][lookup]")
{
    FakeProvider wiki (200, R"({"query":{"pages":[{"pageid":42,"index":1,"title":"Blues","extract":"A music genre."}]}})");
    const auto address = wiki.url();
    int status = 0;
    std::string body;
    REQUIRE (getText (agent::WebLookup::request ("蓝调 & 爵士", address.substr (0, address.find ("/v1"))), 5000, nullptr, status, body).wasOk());
    CHECK (status == 200);
    CHECK (agent::WebLookup::answer ("蓝调", status, body).text.find ("A music genre.") != std::string::npos);
    CHECK (wiki.received.starts_with ("GET /w/api.php?action=query&"));
    CHECK (wiki.received.find ("gsrsearch=%E8%93%9D%E8%B0%83%20%26%20%E7%88%B5%E5%A3%AB&") != std::string::npos);
    CHECK (wiki.received.find ("User-Agent: AURORA-DAW") != std::string::npos);
    CHECK (wiki.received.ends_with ("\r\n\r\n"));
}
