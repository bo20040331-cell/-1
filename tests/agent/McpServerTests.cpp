// SPDX-License-Identifier: AGPL-3.0-only
// M6c: the MCP server (JSON-RPC in, JSON-RPC out) with test tools, and the
// aurora-mcp bridge's answer when AURORA cannot be reached.

#include "aurora/agent/McpServer.h"
#include "McpBridge.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <sstream>

using namespace aurora;
using agent::Json;
using core::Result;

namespace
{
    class SetValueCommand final : public commands::Command
    {
    public:
        SetValueCommand (int& t, int v) : target (t), value (v) {}
        std::string getName() const override        { return "set_value"; }
        std::string getDescription() const override { return "Set Value to " + std::to_string (value); }
        Result validate() const override            { return value < 0 ? Result::fail ("negative value") : Result::ok(); }
        Result apply() override                     { old = target; target = value; return Result::ok(); }
        void revert() override                      { target = old; }
    private:
        int& target;
        int value, old = 0;
    };

    /** Keeps the last request; the test approves or declines it. */
    struct FakeApprovals final : agent::ApprovalHandler
    {
        std::optional<agent::PendingChange> pending;
        std::function<void (const agent::ExecutionReport&)> done;
        std::string client;
        int requests = 0;
        std::uint64_t ticket = 0;
        std::vector<std::string> withdrawn;
        bool autoApprove = false;
        agent::Agent* agentToApprove = nullptr;

        void requestApproval (std::uint64_t t, agent::PendingChange change, const std::string& clientName,
                              std::function<void (const agent::ExecutionReport&)> callback) override
        {
            ticket = t;
            pending = std::move (change);
            done = std::move (callback);
            client = clientName;
            ++requests;
            if (autoApprove && agentToApprove != nullptr)
            {
                auto report = agentToApprove->approve (std::move (*pending));
                pending.reset();
                std::exchange (done, nullptr) (report);
            }
        }

        void withdrawApproval (std::uint64_t t, const std::string& reason) override
        {
            if (t != ticket || ! done)
                return;
            withdrawn.push_back (reason);
            pending.reset();
            agent::ExecutionReport report;
            report.error = reason;
            std::exchange (done, nullptr) (report);
        }
    };

    struct Fixture
    {
        int value = 0;
        agent::ToolRegistry tools;
        commands::CommandBus bus;
        agent::Agent agentCore { tools, bus };
        FakeApprovals approvals;
        agent::McpServer server { agentCore, approvals, "1.2.3" };
        std::vector<Json> replies;

        Fixture()
        {
            agent::Tool set;
            set.spec.name = "set_value";
            set.spec.description = "Set the value.";
            set.spec.parameters = { { "value", agent::ParameterType::integer, "", true, -10.0, 10.0, {} } };
            set.makeCommand = [this] (const Json& args, std::unique_ptr<commands::Command>& c)
            {
                c = std::make_unique<SetValueCommand> (value, args.at ("value").get<int>());
                return Result::ok();
            };
            REQUIRE (tools.add (std::move (set)).wasOk());

            agent::Tool get;
            get.spec.name = "get_value";
            get.spec.description = "Read the value.";
            get.spec.modifiesProject = false;
            get.read = [this] (const Json&, Json& answer) { answer = { { "value", value } }; return Result::ok(); };
            REQUIRE (tools.add (std::move (get)).wasOk());
            approvals.agentToApprove = &agentCore;
        }

        void send (const Json& message, std::uint64_t session = 0)
        {
            server.handle (message, [this] (const Json& r) { replies.push_back (r); }, session);
        }

        void sendLine (const std::string& line)
        {
            server.handleLine (line, [this] (const Json& r) { replies.push_back (r); });
        }

        Json call (const Json& id, const std::string& tool, const Json& args)
        {
            return { { "jsonrpc", "2.0" }, { "id", id }, { "method", "tools/call" }, { "params", { { "name", tool }, { "arguments", args } } } };
        }

        std::string lastText() const   { return replies.back()["result"]["content"][0]["text"].get<std::string>(); }
        bool lastIsError() const       { return replies.back()["result"]["isError"].get<bool>(); }
    };
}

TEST_CASE ("MCP: playtest auto-approval executes and reports through normal approval", "[agent][mcp]")
{
    Fixture f;
    f.approvals.autoApprove = true;
    f.send (f.call (9, "set_value", { { "value", 7 } }));
    REQUIRE (f.replies.size() == 1);
    CHECK_FALSE (f.lastIsError());
    CHECK (f.lastText().find ("Applied") != std::string::npos);
    CHECK (f.value == 7);
    CHECK (f.bus.getNumUndoSteps() == 1);
    CHECK_FALSE (f.approvals.pending.has_value());
}

TEST_CASE ("MCP: initialize negotiates the version and remembers the client", "[agent][mcp]")
{
    Fixture f;
    f.send ({ { "jsonrpc", "2.0" }, { "id", 1 }, { "method", "initialize" },
              { "params", { { "protocolVersion", "2025-03-26" }, { "capabilities", Json::object() },
                            { "clientInfo", { { "name", "opencode" }, { "version", "1" } } } } } });
    REQUIRE (f.replies.size() == 1);
    const auto& r = f.replies[0];
    CHECK (r["id"] == 1);
    CHECK (r["result"]["protocolVersion"] == "2025-03-26");
    CHECK (r["result"]["serverInfo"]["name"] == "AURORA");
    CHECK (r["result"]["serverInfo"]["version"] == "1.2.3");
    CHECK (r["result"]["capabilities"].contains ("tools"));
    CHECK (f.server.getClientName() == "opencode");

    // An unknown version gets our newest one.
    f.send ({ { "jsonrpc", "2.0" }, { "id", "x" }, { "method", "initialize" }, { "params", { { "protocolVersion", "1999-01-01" } } } });
    CHECK (f.replies.back()["id"] == "x");
    CHECK (f.replies.back()["result"]["protocolVersion"] == agent::McpServer::supportedProtocolVersions().front());

    // Notifications get no answer; ping gets an empty result.
    f.send ({ { "jsonrpc", "2.0" }, { "method", "notifications/initialized" } });
    CHECK (f.replies.size() == 2);
    f.send ({ { "jsonrpc", "2.0" }, { "id", 3 }, { "method", "ping" } });
    CHECK (f.replies.back()["result"] == Json::object());
}

TEST_CASE ("MCP: tools/list offers every tool and propose_change", "[agent][mcp]")
{
    Fixture f;
    f.send ({ { "jsonrpc", "2.0" }, { "id", 1 }, { "method", "tools/list" } });
    const auto tools = f.replies.back()["result"]["tools"];
    REQUIRE (tools.size() == 4);
    CHECK (tools[3]["name"] == "studio_talk");
    CHECK (tools[0]["name"] == "set_value");
    CHECK (tools[0]["inputSchema"]["properties"]["value"]["type"] == "integer");
    CHECK (tools[0]["description"].get<std::string>().find ("Apply") != std::string::npos);   // says the user must approve
    CHECK (tools[1]["name"] == "get_value");
    CHECK (tools[2]["name"] == "propose_change");
    CHECK (tools[2]["inputSchema"]["required"] == Json::array ({ "steps" }));
}

TEST_CASE ("MCP: read-only tools answer at once, without approval", "[agent][mcp]")
{
    Fixture f;
    f.value = 4;
    f.send (f.call (1, "get_value", Json::object()));
    CHECK_FALSE (f.lastIsError());
    CHECK (Json::parse (f.lastText()) == Json { { "value", 4 } });
    CHECK (f.approvals.requests == 0);
}

TEST_CASE ("MCP: a change waits for the user's approval", "[agent][mcp]")
{
    Fixture f;
    f.send ({ { "jsonrpc", "2.0" }, { "id", 0 }, { "method", "initialize" },
              { "params", { { "protocolVersion", "2025-06-18" }, { "clientInfo", { { "name", "Claude" } } } } } });
    f.replies.clear();

    f.send (f.call (7, "set_value", { { "value", 5 } }));
    CHECK (f.replies.empty());            // no answer before the user decides
    CHECK (f.value == 0);                 // and nothing changed
    REQUIRE (f.approvals.pending.has_value());
    CHECK (f.approvals.client == "Claude");
    CHECK (f.approvals.pending->getPlan().request == "From Claude");

    // The user presses Apply.
    std::exchange (f.approvals.done, nullptr) (f.agentCore.approve (std::move (*f.approvals.pending)));
    REQUIRE (f.replies.size() == 1);
    CHECK (f.replies[0]["id"] == 7);
    CHECK_FALSE (f.lastIsError());
    CHECK (f.lastText().find ("Applied") != std::string::npos);
    CHECK (f.lastText().find ("Set Value to 5") != std::string::npos);
    CHECK (f.value == 5);
    CHECK (f.bus.getNumUndoSteps() == 1);

    // The user presses Cancel.
    f.send (f.call (8, "set_value", { { "value", 6 } }));
    agent::ExecutionReport declined;
    declined.error = "The user cancelled";
    std::exchange (f.approvals.done, nullptr) (declined);
    CHECK (f.lastIsError());
    CHECK (f.lastText().find ("cancelled") != std::string::npos);
    CHECK (f.value == 5);
}

TEST_CASE ("MCP: propose_change runs several steps as one undo step", "[agent][mcp]")
{
    Fixture f;
    f.send (f.call (1, "propose_change", { { "summary", "Two values" },
                                           { "steps", { { { "tool", "set_value" }, { "arguments", { { "value", 1 } } } },
                                                        { { "tool", "set_value" }, { "arguments", { { "value", 2 } } }, { "explanation", "把值设为 2" } } } } }));
    REQUIRE (f.approvals.pending.has_value());
    // The preview shows the real commands; the client's wording is kept apart.
    CHECK (f.approvals.pending->describeSteps() == std::vector<std::string> { "Set Value to 1", "Set Value to 2" });
    CHECK (f.approvals.pending->getExplanation (1) == "把值设为 2");;

    f.approvals.done (f.agentCore.approve (std::move (*f.approvals.pending)));
    CHECK_FALSE (f.lastIsError());
    CHECK (f.value == 2);
    CHECK (f.bus.getNumUndoSteps() == 1);
    CHECK (f.bus.getUndoDescription() == "AI: Two values");
}

TEST_CASE ("MCP: bad calls are refused before the user sees anything", "[agent][mcp]")
{
    Fixture f;

    f.send (f.call (1, "set_value", { { "value", 50 } }));                 // out of range
    CHECK (f.lastIsError());
    f.send (f.call (2, "set_value", { { "value", -1 } }));                 // fails validate()
    CHECK (f.lastIsError());
    f.send (f.call (3, "propose_change", { { "steps", "nope" } }));        // malformed plan
    CHECK (f.lastIsError());
    f.send (f.call (4, "propose_change", { { "steps", { { { "tool", "get_value" } } } } }));   // read-only tool in a change
    CHECK (f.lastIsError());
    CHECK (f.approvals.requests == 0);

    f.send (f.call (5, "no_such_tool", Json::object()));
    CHECK (f.replies.back()["error"]["code"] == -32602);

    f.send ({ { "jsonrpc", "2.0" }, { "id", 6 }, { "method", "resources/list" } });
    CHECK (f.replies.back()["error"]["code"] == -32601);

    f.send ({ { "id", 7 }, { "method", "ping" } });                         // no "jsonrpc": "2.0"
    CHECK (f.replies.back()["error"]["code"] == -32600);

    f.server.handleLine ("{not json", [&f] (const Json& r) { f.replies.push_back (r); });
    CHECK (f.replies.back()["error"]["code"] == -32700);
    CHECK (f.replies.back()["id"].is_null());

    CHECK (f.value == 0);
}

TEST_CASE ("MCP: fields of the wrong type are refused, never thrown", "[agent][mcp]")
{
    Fixture f;
    const auto lines = {
        R"({"jsonrpc":2,"id":1,"method":"ping"})",
        R"({"jsonrpc":"2.0","id":2,"method":5})",
        R"({"jsonrpc":"2.0","id":3,"method":"initialize","params":{"protocolVersion":5}})",
        R"({"jsonrpc":"2.0","id":4,"method":"initialize","params":{}})",
        R"({"jsonrpc":"2.0","id":5,"method":"initialize"})",
        R"({"jsonrpc":"2.0","id":6,"method":"tools/list","params":[]})",
        R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"set_value","arguments":"x"}})",
        R"({"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":7}})",
        R"({"jsonrpc":"2.0","id":1.5,"method":"ping"})",
        R"({"jsonrpc":"2.0","id":9,"method":"initialize","params":{"protocolVersion":"2025-06-18","clientInfo":{"name":3}}})",
        R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":{"x":1}}})",
        R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":"x"})",
        R"([1,2])",
        R"("text")",
        R"(null)" };

    for (const auto* line : lines)
    {
        INFO (line);
        const auto before = f.replies.size();
        REQUIRE_NOTHROW (f.sendLine (line));
        REQUIRE (f.replies.size() <= before + 1);
    }

    CHECK (f.replies.size() == 13);   // the two notifications get no answer
    for (std::size_t i = 0; i + 1 < f.replies.size(); ++i)
    {
        if (f.replies[i].contains ("result"))
            continue;
        CHECK (f.replies[i]["error"]["code"].get<int>() < 0);
    }

    // id 3, 4 and 5: initialize without a string protocolVersion is an invalid-params error.
    CHECK (f.replies[2]["id"] == 3);
    CHECK (f.replies[2]["error"]["code"] == -32602);
    CHECK (f.replies[3]["error"]["code"] == -32602);
    CHECK (f.replies[4]["error"]["code"] == -32602);
    CHECK (f.replies[6]["error"]["code"] == -32602);   // arguments not an object
    CHECK (f.replies[8]["id"].is_null());              // 1.5 is not a valid id
    CHECK (f.replies[9]["result"]["serverInfo"]["name"] == "AURORA");   // a bad clientInfo is ignored
    CHECK (f.approvals.requests == 0);
    CHECK (f.value == 0);
}

TEST_CASE ("MCP: notifications/cancelled withdraws a change still waiting", "[agent][mcp]")
{
    Fixture f;
    f.send (f.call (7, "set_value", { { "value", 5 } }), 1);
    REQUIRE (f.approvals.pending.has_value());
    CHECK (f.server.getNumWaiting() == 1);

    // The same id from another client (session) does not cancel it.
    f.send ({ { "jsonrpc", "2.0" }, { "method", "notifications/cancelled" }, { "params", { { "requestId", 7 } } } }, 2);
    CHECK (f.approvals.withdrawn.empty());

    f.send ({ { "jsonrpc", "2.0" }, { "method", "notifications/cancelled" }, { "params", { { "requestId", 7 }, { "reason", "user stopped" } } } }, 1);
    REQUIRE (f.approvals.withdrawn.size() == 1);
    CHECK_FALSE (f.approvals.pending.has_value());   // the proposal is gone from AURORA
    CHECK (f.replies.empty());                       // and no answer for a cancelled request (MCP)
    CHECK (f.server.getNumWaiting() == 0);
    CHECK (f.value == 0);

    // Cancelling again, or a request that was already answered, does nothing.
    f.send ({ { "jsonrpc", "2.0" }, { "method", "notifications/cancelled" }, { "params", { { "requestId", 7 } } } }, 1);
    CHECK (f.approvals.withdrawn.size() == 1);
}

TEST_CASE ("MCP: a client that goes away withdraws its waiting change", "[agent][mcp]")
{
    Fixture f;
    f.send (f.call ("a", "set_value", { { "value", 3 } }), 4);
    REQUIRE (f.approvals.pending.has_value());

    f.server.closeSession (5);   // another client
    CHECK (f.approvals.withdrawn.empty());

    f.server.closeSession (4);
    REQUIRE (f.approvals.withdrawn.size() == 1);
    CHECK (f.approvals.withdrawn[0].find ("disconnected") != std::string::npos);
    CHECK (f.replies.empty());
    CHECK (f.server.getNumWaiting() == 0);

    // A change that the user already decided is not affected.
    f.send (f.call (1, "set_value", { { "value", 2 } }), 4);
    std::exchange (f.approvals.done, nullptr) (f.agentCore.approve (std::move (*f.approvals.pending)));
    f.server.closeSession (4);
    CHECK (f.approvals.withdrawn.size() == 1);
    CHECK (f.value == 2);
    CHECK (f.replies.size() == 1);
}

TEST_CASE ("MCP: connected clients are known by name until they leave", "[agent][mcp]")
{
    Fixture f;
    CHECK (f.server.getConnectedClients().empty());
    const auto hello = [] (int id, const char* name)
    {
        return Json { { "jsonrpc", "2.0" }, { "id", id }, { "method", "initialize" },
                      { "params", { { "protocolVersion", "2025-06-18" }, { "clientInfo", { { "name", name } } } } } };
    };
    f.send (hello (1, "opencode"), 1);
    f.send (hello (1, "codex"), 2);
    f.send (hello (1, "codex"), 3);
    CHECK (f.server.getConnectedClients() == std::vector<std::string> { "codex", "opencode" });
    f.server.closeSession (2);
    CHECK (f.server.getConnectedClients().size() == 2);   // the other codex is still there
    f.server.closeSession (3);
    f.server.closeSession (9);
    CHECK (f.server.getConnectedClients() == std::vector<std::string> { "opencode" });
}

TEST_CASE ("aurora-mcp skips over-long messages", "[agent][mcp]")
{
    std::istringstream in (std::string (R"({"jsonrpc":"2.0","id":1,"method":"ping","params":{"pad":")") + std::string (300, 'x') + "\"}}\n"
                           + R"({"jsonrpc":"2.0","id":2,"method":"ping"})" "\n");
    std::ostringstream out, log;

    mcpbridge::BridgeOptions options;
    options.connectionFile = "this-file-does-not-exist/mcp.json";
    options.drainSeconds = 1;
    options.maxLineBytes = 100;
    CHECK (mcpbridge::runBridge (in, out, log, options) == 0);

    std::istringstream lines (out.str());
    std::string first, second, third;
    REQUIRE (std::getline (lines, first));
    REQUIRE (std::getline (lines, second));
    CHECK_FALSE (std::getline (lines, third));

    CHECK (Json::parse (first)["error"]["message"] == "Message too long");
    CHECK (Json::parse (first)["id"].is_null());
    CHECK (Json::parse (second)["id"] == 2);   // the next message is handled normally
    CHECK (log.str().find ("longer than") != std::string::npos);
}

TEST_CASE ("aurora-mcp answers with a clear error when AURORA is not running", "[agent][mcp]")
{
    std::istringstream in (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})" "\n"
                           R"({"jsonrpc":"2.0","method":"notifications/initialized"})" "\n"
                           R"({"jsonrpc":"2.0","id":"b","method":"tools/list"})" "\n");
    std::ostringstream out, log;

    mcpbridge::BridgeOptions options;
    options.connectionFile = "this-file-does-not-exist/mcp.json";
    options.drainSeconds = 1;
    CHECK (mcpbridge::runBridge (in, out, log, options) == 0);

    std::istringstream lines (out.str());
    std::string first, second, third;
    REQUIRE (std::getline (lines, first));
    REQUIRE (std::getline (lines, second));
    CHECK_FALSE (std::getline (lines, third));   // the notification got no answer

    CHECK (Json::parse (first)["id"] == 1);
    CHECK (Json::parse (first)["error"]["message"].get<std::string>().find ("not running") != std::string::npos);
    CHECK (Json::parse (second)["id"] == "b");
}

TEST_CASE ("MCP: the user and several AI apps talk in the studio, each heard at once", "[agent][mcp][studio]")
{
    Fixture f;
    f.server.getRoom().onMessage = [&f] (const agent::StudioRoom::Message&) { f.server.answerListeners(); };
    const auto join = [&f] (const char* name, std::uint64_t session)
    {
        f.send ({ { "jsonrpc", "2.0" }, { "id", 1 }, { "method", "initialize" },
                  { "params", { { "protocolVersion", "2025-06-18" }, { "clientInfo", { { "name", name } } } } } }, session);
    };
    join ("codex", 1);
    join ("gemini", 2);
    f.replies.clear();
    const auto last = [&f] { return Json::parse (f.lastText()); };

    // Both wait; the user speaks; both hear it at once.
    f.send (f.call (10, "studio_talk", { { "wait_seconds", 45 } }), 1);
    f.send (f.call (10, "studio_talk", { { "wait_seconds", 45 } }), 2);
    REQUIRE (f.replies.empty());
    REQUIRE (f.server.getRoom().sayAsUser ("  hello\nthere "));
    REQUIRE (f.replies.size() == 2);
    REQUIRE (last().size() == 1);
    CHECK (last()[0]["from_user"] == true);
    CHECK (last()[0]["text"] == "hello there");

    // One answers and is told only what others said; the other, waiting, hears it under its name.
    f.send (f.call (11, "studio_talk", { { "wait_seconds", 45 } }), 2);
    f.replies.clear();
    f.send (f.call (12, "studio_talk", { { "say", "hi from codex" } }), 1);
    REQUIRE (f.replies.size() == 2);
    CHECK (f.replies[0]["id"] == 11);
    CHECK (Json::parse (f.replies[0]["result"]["content"][0]["text"].get<std::string>())[0]["from"] == "codex");
    CHECK (last().empty());

    // Nobody speaks: the wait ends by itself, on time.
    f.replies.clear();
    f.server.tick (100.0);
    f.send (f.call (13, "studio_talk", { { "wait_seconds", 5 } }), 1);
    f.server.tick (104.0);
    CHECK (f.replies.empty());
    f.server.tick (105.5);
    REQUIRE (f.replies.size() == 1);
    CHECK (last().empty());

    // Cancelled or gone: no answer any more.
    f.replies.clear();
    f.send (f.call (14, "studio_talk", { { "wait_seconds", 45 } }), 1);
    f.send ({ { "jsonrpc", "2.0" }, { "method", "notifications/cancelled" }, { "params", { { "requestId", 14 } } } }, 1);
    f.send (f.call (15, "studio_talk", { { "wait_seconds", 45 } }), 2);
    f.server.closeSession (2);
    CHECK (f.server.getRoom().sayAsUser ("anyone?"));
    CHECK (f.replies.empty());

    // It is talk only: nothing in the project changes and nobody is asked.
    CHECK (f.approvals.requests == 0);
    CHECK (f.value == 0);
}

TEST_CASE ("MCP: AIs in the studio cannot go on for ever without the user", "[agent][mcp][studio]")
{
    Fixture f;
    for (int i = 0; i < agent::StudioRoom::maxWithoutUser; ++i)
        f.send (f.call (i, "studio_talk", { { "say", "bla" } }));
    CHECK_FALSE (f.lastIsError());
    f.send (f.call (90, "studio_talk", { { "say", "bla" } }));
    CHECK (f.lastIsError());
    CHECK (f.server.getRoom().sayAsUser ("go on"));
    f.send (f.call (91, "studio_talk", { { "say", "bla" } }));
    CHECK_FALSE (f.lastIsError());

    f.send (f.call (92, "studio_talk", { { "say", 7 } }));
    CHECK (f.lastIsError());
    f.send (f.call (93, "studio_talk", { { "say", " \n " } }));
    CHECK (f.lastIsError());
    f.send (f.call (94, "studio_talk", { { "say", std::string (3000, 'x') } }));
    CHECK (f.lastIsError());
    CHECK_FALSE (f.server.getRoom().sayAsUser (""));
    for (int i = 0; i < 500; ++i)
        CHECK (f.server.getRoom().sayAsUser ("x"));
    CHECK (f.server.getRoom().getMessages().size() == agent::StudioRoom::maxMessages);
}

TEST_CASE ("MCP: everybody can see what an AI app is doing", "[agent][mcp][studio]")
{
    Fixture f;
    f.server.tick (100.0);
    CHECK (f.server.getActivities().empty());

    f.send (f.call (1, "studio_talk", { { "wait_seconds", 45 } }), 1);
    auto a = f.server.getActivities().begin()->second;
    CHECK (a.listening);
    CHECK (a.tool == "studio_talk");

    // Numbers come from the client: only sensible ones count.
    f.send (f.call (2, "write_midi_clip", { { "track", 3 }, { "start_beat", 96 }, { "length_beats", 32 } }), 2);
    f.server.tick (107.0);
    a = f.server.getActivities().begin()->second;
    CHECK (a.tool == "write_midi_clip");
    CHECK (a.track == 3);
    CHECK (a.untilBeat == 128.0);
    CHECK (a.secondsAgo == 7.0);
    f.send (f.call (3, "write_midi_clip", { { "track", "x" }, { "start_beat", nullptr } }), 2);
    CHECK (f.server.getActivities().begin()->second.track == 0);

    f.server.closeSession (1);
    f.server.closeSession (2);
    CHECK (f.server.getActivities().empty());
}

TEST_CASE ("MCP: the AIs hear in time that the user has to speak", "[agent][mcp][studio]")
{
    Fixture f;
    for (int i = 0; i < agent::StudioRoom::maxWithoutUser - 6; ++i)
        f.send (f.call (i, "studio_talk", { { "say", "bla" } }));
    CHECK (f.lastText().find ("AURORA") == std::string::npos);
    f.send (f.call (80, "studio_talk", { { "say", "bla" } }));
    CHECK (f.lastText().find ("5 more things") != std::string::npos);
    CHECK (f.server.getRoom().getRemaining() == 5);
    CHECK (f.server.getRoom().sayAsUser ("go on"));
    CHECK (f.server.getRoom().getRemaining() == agent::StudioRoom::maxWithoutUser);
}

TEST_CASE ("MCP: AI apps are shown under the names people know", "[agent][mcp]")
{
    CHECK (agent::McpServer::displayName ("codex-mcp-client") == "GPT");
    CHECK (agent::McpServer::displayName ("Antigravity-client") == "Gemini");
    CHECK (agent::McpServer::displayName ("claude-code") == "Claude");
    CHECK (agent::McpServer::displayName ("Magenta 即興手") == "Magenta 即興手");
    CHECK (agent::McpServer::displayName ("").empty());
}
