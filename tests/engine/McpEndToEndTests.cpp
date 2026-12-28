// SPDX-License-Identifier: AGPL-3.0-only
// M6c end to end: aurora-mcp's bridge -> local socket -> McpSocketServer ->
// McpServer -> Agent -> real project, with the user's approval in between.

#include "aurora/agent/Agent.h"
#include "aurora/agent/DawTools.h"
#include "aurora/agent/McpServer.h"
#include "aurora/agent/McpSocketServer.h"
#include "aurora/engine/EditSession.h"
#include "EngineTestHost.h"
#include "McpBridge.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <string>
#include <vector>
#include <deque>
#include <future>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>

#if ! JUCE_WINDOWS
 #include <sys/socket.h>
 #include <sys/stat.h>
#endif

using namespace aurora;
using agent::Json;
using Catch::Approx;

namespace
{
    /** "The message thread" of the test: functions queued by the socket server. */
    struct TestDispatcher
    {
        std::mutex lock;
        std::deque<std::function<void()>> queue;

        void post (std::function<void()> f)
        {
            const std::lock_guard<std::mutex> l (lock);
            queue.push_back (std::move (f));
        }

        void runPending()
        {
            for (;;)
            {
                std::function<void()> f;
                {
                    const std::lock_guard<std::mutex> l (lock);
                    if (queue.empty())
                        return;
                    f = std::move (queue.front());
                    queue.pop_front();
                }
                f();
            }
        }
    };

    struct Approvals final : agent::ApprovalHandler
    {
        std::optional<agent::PendingChange> pending;
        std::function<void (const agent::ExecutionReport&)> done;
        std::uint64_t ticket = 0;
        std::vector<std::string> withdrawn;

        void requestApproval (std::uint64_t t, agent::PendingChange change, const std::string&,
                              std::function<void (const agent::ExecutionReport&)> callback) override
        {
            ticket = t;
            pending = std::move (change);
            done = std::move (callback);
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

    struct TempFile
    {
        juce::File file = juce::File::createTempFile ("aurora-mcp.json");
        ~TempFile() { file.deleteFile(); }
    };

    /** A raw client of the socket server (no bridge), for misbehaving on purpose. */
    struct RawClient
    {
        juce::StreamingSocket socket;

        bool connectAndAuth (agent::McpSocketServer& server)
        {
            if (! socket.connect ("127.0.0.1", server.getPort(), 2000))
                return false;
           #if JUCE_MAC
            // This test client keeps writing after the server dropped it; on macOS that
            // write would raise SIGPIPE and kill the test process (Linux ignores it in the server).
            int one = 1;
            ::setsockopt (socket.getRawSocketHandle(), SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof (one));
           #endif
            return send (Json ({ { "auth", server.getToken() } }).dump() + "\n");
        }

        bool send (const std::string& data)
        {
            std::size_t sent = 0;
            while (sent < data.size())
            {
                const auto n = socket.write (data.data() + sent, (int) std::min<std::size_t> (65536, data.size() - sent));
                if (n <= 0)
                    return false;
                sent += (std::size_t) n;
            }
            return true;
        }

        /** True once the server has closed the connection (reads until then). */
        bool waitUntilClosed (int timeoutMs)
        {
            char buffer[4096];
            const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
            while (juce::Time::getMillisecondCounter() < end)
            {
                const auto ready = socket.waitUntilReady (true, 50);
                if (ready < 0)
                    return true;
                if (ready == 0)
                    continue;
                if (socket.read (buffer, (int) sizeof (buffer), false) <= 0)
                    return true;
            }
            return false;
        }
    };

    template <typename Condition>
    bool waitFor (Condition condition, TestDispatcher* dispatcher = nullptr, int timeoutMs = 10000)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds (timeoutMs);
        while (std::chrono::steady_clock::now() < end)
        {
            if (dispatcher != nullptr)
                dispatcher->runPending();
            if (condition())
                return true;
            std::this_thread::sleep_for (std::chrono::milliseconds (10));
        }
        return false;
    }

    std::vector<Json> parseLines (const std::string& text)
    {
        std::vector<Json> result;
        std::istringstream lines (text);
        for (std::string line; std::getline (lines, line);)
            if (! line.empty())
                result.push_back (Json::parse (line));
        return result;
    }

    const Json* findReply (const std::vector<Json>& replies, const Json& id)
    {
        for (const auto& r : replies)
            if (r.contains ("id") && r["id"] == id)
                return &r;
        return nullptr;
    }
}

TEST_CASE ("MCP end to end: a client reads the project and changes it after approval", "[engine][agent][mcp]")
{
    engine::EditSession session (tests::getEngineHost());
    project::ProjectDocument document;
    agent::ToolRegistry tools;
    agent::ProjectActions projectActions;
    projectActions.createNew = [] { return core::Result::ok(); };
    projectActions.open = [] (const std::filesystem::path&) { return core::Result::ok(); };
    projectActions.save = [] (const std::optional<std::filesystem::path>&) { return core::Result::ok(); };
    REQUIRE (agent::registerDawTools (tools, session, document, std::move (projectActions)).wasOk());
    agent::Agent agentCore (tools, document.getCommandBus());
    Approvals approvals;
    agent::McpServer mcp (agentCore, approvals, "test");
    TestDispatcher dispatcher;
    agent::McpSocketServer socketServer (mcp, [&dispatcher] (std::function<void()> f) { dispatcher.post (std::move (f)); });

    TempFile connection;
    REQUIRE (socketServer.start (connection.file).wasOk());
    REQUIRE (connection.file.existsAsFile());
    CHECK (socketServer.getPort() > 0);

    std::istringstream in (
        R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","clientInfo":{"name":"test client"}}})" "\n"
        R"({"jsonrpc":"2.0","method":"notifications/initialized"})" "\n"
        R"({"jsonrpc":"2.0","id":2,"method":"tools/list"})" "\n"
        R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"propose_change","arguments":{"summary":"Set up","steps":[{"tool":"add_track","arguments":{"kind":"instrument"}},{"tool":"set_track_mute","arguments":{"track":1,"muted":true}},{"tool":"set_tempo","arguments":{"bpm":100}}]}}})" "\n"
        R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"get_project","arguments":{}}})" "\n");
    std::ostringstream out, log;

    mcpbridge::BridgeOptions options;
    options.connectionFile = std::filesystem::path (connection.file.getFullPathName().toStdString());
    options.drainSeconds = 20;

    auto bridge = std::async (std::launch::async, [&] { return mcpbridge::runBridge (in, out, log, options); });

    // Act as the message thread and the user until the bridge has its answers.
    bool approved = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (20);

    while (bridge.wait_for (std::chrono::milliseconds (10)) != std::future_status::ready)
    {
        REQUIRE (std::chrono::steady_clock::now() < deadline);
        dispatcher.runPending();

        if (approvals.pending.has_value() && ! approved)
        {
            CHECK (session.getAudioTracks().empty());   // nothing changes before Apply
            approved = true;
            std::exchange (approvals.done, nullptr) (agentCore.approve (std::move (*approvals.pending)));
            approvals.pending.reset();
        }
    }

    CHECK (bridge.get() == 0);
    CHECK (approved);

    const auto replies = parseLines (out.str());
    INFO (out.str());
    CHECK (replies.size() == 4);

    const auto* init = findReply (replies, 1);
    REQUIRE (init != nullptr);
    CHECK ((*init)["result"]["serverInfo"]["name"] == "AURORA");

    const auto* list = findReply (replies, 2);
    REQUIRE (list != nullptr);
    const std::vector<std::string> expectedToolNames {
        "add_midi_clip", "add_notes", "add_track", "delete_clip", "delete_track", "duplicate_clip",
        "export_wav", "get_clip_notes", "get_notes", "get_project", "import_audio", "listen_back", "move_clip", "new_project", "open_project",
        "propose_change", "redo", "remove_notes", "rename_project", "rename_track", "save_project",
        "set_instrument", "set_master_volume", "set_tempo", "set_time_signature",
        "set_track_mute", "set_track_pan", "set_track_solo", "set_track_volume",
        "silence_range", "split_clip", "studio_talk", "undo", "write_midi_clip"
    };
    CHECK ((*list)["result"]["tools"].size() == expectedToolNames.size());
    std::vector<std::string> actualToolNames;
    for (const auto& tool : (*list)["result"]["tools"])
        actualToolNames.push_back (tool["name"].get<std::string>());
    std::sort (actualToolNames.begin(), actualToolNames.end());
    CHECK (actualToolNames == expectedToolNames);

    const auto* change = findReply (replies, 3);
    REQUIRE (change != nullptr);
    CHECK ((*change)["result"]["isError"] == false);

    // The project really changed, as one undo step.
    REQUIRE (session.getAudioTracks().size() == 1);
    CHECK (session.getAudioTracks()[0].instrument);
    CHECK (session.getAudioTracks()[0].muted);
    CHECK (document.getSettings().tempoBpm == Approx (100.0));
    CHECK (document.getCommandBus().getNumUndoSteps() == 1);
    CHECK (document.getCommandBus().getUndoDescription() == "AI: Set up");

    // get_project was asked while the change waited for approval, so it may show
    // either state; it must be a readable answer.
    const auto* project = findReply (replies, 4);
    REQUIRE (project != nullptr);
    CHECK (Json::parse ((*project)["result"]["content"][0]["text"].get<std::string>()).contains ("tracks"));

    socketServer.stop();
    CHECK_FALSE (connection.file.existsAsFile());   // stop() removes the connection file
}

TEST_CASE ("MCP socket server refuses clients without the token", "[engine][agent][mcp]")
{
    engine::EditSession session (tests::getEngineHost());
    project::ProjectDocument document;
    agent::ToolRegistry tools;
    REQUIRE (agent::registerDawTools (tools, session, document).wasOk());
    agent::Agent agentCore (tools, document.getCommandBus());
    Approvals approvals;
    agent::McpServer mcp (agentCore, approvals, "test");
    TestDispatcher dispatcher;
    agent::McpSocketServer socketServer (mcp, [&dispatcher] (std::function<void()> f) { dispatcher.post (std::move (f)); });

    REQUIRE (socketServer.start().wasOk());
    CHECK (socketServer.start().failed());   // already running

    juce::StreamingSocket client;
    REQUIRE (client.connect ("127.0.0.1", socketServer.getPort(), 2000));

    const std::string wrong = R"({"auth":"wrong"})" "\n" R"({"jsonrpc":"2.0","id":1,"method":"ping"})" "\n";
    REQUIRE (client.write (wrong.data(), (int) wrong.size()) == (int) wrong.size());

    // The server answers "Not authorised" and closes; the ping never reaches the McpServer.
    std::string received;
    char buffer[512];
    for (int i = 0; i < 50; ++i)
    {
        if (client.waitUntilReady (true, 100) <= 0)
            continue;
        const auto n = client.read (buffer, (int) sizeof (buffer), false);
        if (n <= 0)
            break;
        received.append (buffer, (size_t) n);
    }

    CHECK (received.find ("Not authorised") != std::string::npos);
    dispatcher.runPending();
    CHECK (dispatcher.queue.empty());

    socketServer.stop();
    CHECK_FALSE (socketServer.isRunning());
    CHECK (socketServer.start().wasOk());    // can start again
}

namespace
{
    /** One project, agent, MCP server and socket server for the misbehaving-client tests. */
    struct SocketFixture
    {
        engine::EditSession session { tests::getEngineHost() };
        project::ProjectDocument document;
        agent::ToolRegistry tools;
        std::unique_ptr<agent::Agent> agentCore;
        Approvals approvals;
        std::unique_ptr<agent::McpServer> mcp;
        TestDispatcher dispatcher;
        std::unique_ptr<agent::McpSocketServer> socketServer;

        SocketFixture()
        {
            REQUIRE (agent::registerDawTools (tools, session, document).wasOk());
            agentCore = std::make_unique<agent::Agent> (tools, document.getCommandBus());
            mcp = std::make_unique<agent::McpServer> (*agentCore, approvals, "test");
            socketServer = std::make_unique<agent::McpSocketServer> (*mcp, [this] (std::function<void()> f) { dispatcher.post (std::move (f)); });
            REQUIRE (socketServer->start().wasOk());
        }

        ~SocketFixture() { socketServer->stop(); }
    };
}

TEST_CASE ("MCP socket server drops a client that sends an over-long line", "[engine][agent][mcp]")
{
    SocketFixture f;
    RawClient client;
    REQUIRE (client.connectAndAuth (*f.socketServer));

    // A complete line (newline included) longer than the limit, sent in one go.
    std::string line = R"({"jsonrpc":"2.0","id":1,"method":"ping","params":{"pad":")";
    line += std::string (agent::McpSocketServer::maxLineBytes + 10, 'x');
    line += "\"}}\n";
    client.send (line);

    CHECK (client.waitUntilClosed (5000));
    f.dispatcher.runPending();
    CHECK (f.dispatcher.queue.empty());   // the line never reached the McpServer
    CHECK (waitFor ([&] { return f.socketServer->getNumClients() == 0; }));
}

TEST_CASE ("MCP socket server drops a client that floods it, without blocking the message thread", "[engine][agent][mcp]")
{
    SocketFixture f;
    RawClient client;
    REQUIRE (client.connectAndAuth (*f.socketServer));

    // Many requests while the "message thread" is busy (nothing runs the queue).
    std::string burst;
    for (std::size_t i = 0; i < agent::McpSocketServer::maxQueuedMessages * 2; ++i)
        burst += Json ({ { "jsonrpc", "2.0" }, { "id", (int) i }, { "method", "ping" } }).dump() + "\n";
    client.send (burst);

    CHECK (client.waitUntilClosed (5000));
    {
        const std::lock_guard<std::mutex> l (f.dispatcher.lock);
        CHECK (f.dispatcher.queue.size() <= agent::McpSocketServer::maxQueuedMessages + 1);
    }

    // Handling what was queued only queues replies; it never waits on the client.
    const auto start = std::chrono::steady_clock::now();
    f.dispatcher.runPending();
    CHECK (std::chrono::steady_clock::now() - start < std::chrono::seconds (1));
}

TEST_CASE ("MCP socket server drops a client that never reads its replies", "[engine][agent][mcp]")
{
    SocketFixture f;
    RawClient client;
    REQUIRE (client.connectAndAuth (*f.socketServer));

    // tools/list answers are several KB each; the client reads none of them.
    const auto request = Json ({ { "jsonrpc", "2.0" }, { "id", 1 }, { "method", "tools/list" } }).dump() + "\n";
    bool dropped = false;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds (60);

    while (! dropped && std::chrono::steady_clock::now() < end)
    {
        for (int i = 0; i < 32; ++i)
            if (! client.send (request))
                break;

        const auto start = std::chrono::steady_clock::now();
        f.dispatcher.runPending();
        REQUIRE (std::chrono::steady_clock::now() - start < std::chrono::seconds (1));   // never blocked

        dropped = f.socketServer->getNumClients() == 0;
        std::this_thread::sleep_for (std::chrono::milliseconds (20));
    }

    CHECK (dropped);
}

TEST_CASE ("MCP socket server withdraws the change of a client that disconnects", "[engine][agent][mcp]")
{
    SocketFixture f;
    {
        RawClient client;
        REQUIRE (client.connectAndAuth (*f.socketServer));
        client.send (R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"set_tempo","arguments":{"bpm":90}}})" "\n");
        REQUIRE (waitFor ([&] { return f.approvals.pending.has_value(); }, &f.dispatcher));
    }   // the client goes away before the user decided

    REQUIRE (waitFor ([&] { return ! f.approvals.withdrawn.empty(); }, &f.dispatcher));
    CHECK (f.approvals.withdrawn[0].find ("disconnected") != std::string::npos);
    CHECK_FALSE (f.approvals.pending.has_value());
    CHECK (f.mcp->getNumWaiting() == 0);
    CHECK (f.document.getSettings().tempoBpm == Approx (120.0));
}

#if ! JUCE_WINDOWS
TEST_CASE ("MCP connection file is readable by this user only", "[engine][agent][mcp]")
{
    SocketFixture f;
    f.socketServer->stop();

    TempFile connection;
    REQUIRE (connection.file.replaceWithText ("old"));
    ::chmod (connection.file.getFullPathName().toRawUTF8(), 0644);   // an old file with open permissions

    REQUIRE (f.socketServer->start (connection.file).wasOk());
    struct stat info {};
    REQUIRE (::stat (connection.file.getFullPathName().toRawUTF8(), &info) == 0);
    CHECK ((info.st_mode & 0777) == 0600);
    CHECK (Json::parse (connection.file.loadFileAsString().toStdString())["token"] == f.socketServer->getToken());
}
#endif

namespace
{
    /** What an AI app writes to aurora-mcp, a line whenever the test wants. */
    struct LineFeed final : std::streambuf
    {
        std::mutex lock;
        std::condition_variable changed;
        std::string waiting, current;
        bool ended = false;

        void write (const std::string& line)   { { const std::lock_guard<std::mutex> l (lock); waiting += line + "\n"; } changed.notify_all(); }
        void end()                             { { const std::lock_guard<std::mutex> l (lock); ended = true; } changed.notify_all(); }

        int_type underflow() override
        {
            std::unique_lock<std::mutex> l (lock);
            changed.wait (l, [this] { return ended || ! waiting.empty(); });
            if (waiting.empty())
                return traits_type::eof();
            current = std::exchange (waiting, {});
            setg (current.data(), current.data(), current.data() + current.size());
            return traits_type::to_int_type (*gptr());
        }
    };
}

TEST_CASE ("aurora-mcp introduces the AI app again when AURORA was started again", "[agent][mcp][engine]")
{
    commands::CommandBus bus;
    agent::ToolRegistry registry;
    agent::Agent agentCore (registry, bus);
    Approvals approvals;
    TestDispatcher dispatcher;
    TempFile connection;

    LineFeed feed;
    std::istream in (&feed);
    std::ostringstream out, log;
    mcpbridge::BridgeOptions options;
    options.connectionFile = std::filesystem::path (connection.file.getFullPathName().toStdString());
    options.drainSeconds = 5;
    auto bridge = std::async (std::launch::async, [&] { return mcpbridge::runBridge (in, out, log, options); });

    const auto runUntil = [&dispatcher] (const std::function<bool()>& done)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (10);
        while (! done() && std::chrono::steady_clock::now() < deadline)
        {
            dispatcher.runPending();
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        return done();
    };

    for (int start = 0; start < 2; ++start)
    {
        agent::McpServer mcp (agentCore, approvals, "test");
        agent::McpSocketServer server (mcp, [&dispatcher] (std::function<void()> f) { dispatcher.post (std::move (f)); });
        REQUIRE (server.start (connection.file).wasOk());
        feed.write (start == 0 ? R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","clientInfo":{"name":"Claude"}}})"
                               : R"({"jsonrpc":"2.0","id":2,"method":"ping"})");
        CHECK (runUntil ([&mcp] { return mcp.getConnectedClients() == std::vector<std::string> { "Claude" }; }));
        std::this_thread::sleep_for (std::chrono::milliseconds (100));
        dispatcher.runPending();
        std::this_thread::sleep_for (std::chrono::milliseconds (100));
        server.stop();
        dispatcher.runPending();
        std::this_thread::sleep_for (std::chrono::milliseconds (100));   // the bridge notices
    }
    feed.end();
    CHECK (bridge.get() == 0);

    const auto replies = parseLines (out.str());
    INFO (out.str());
    CHECK (replies.size() == 2);   // the second introduction is the bridge's own business
    CHECK (findReply (replies, 1) != nullptr);
    CHECK (findReply (replies, 2) != nullptr);
}

TEST_CASE ("aurora-mcp comes back to an AURORA that was started again, before the AI app asks for anything", "[agent][mcp][engine]")
{
    // GPT stayed away after a restart until it was used (2026-12-27).
    commands::CommandBus bus;
    agent::ToolRegistry registry;
    agent::Agent agentCore (registry, bus);
    Approvals approvals;
    TestDispatcher dispatcher;
    TempFile connection;

    LineFeed feed;
    std::istream in (&feed);
    std::ostringstream out, log;
    mcpbridge::BridgeOptions options;
    options.connectionFile = std::filesystem::path (connection.file.getFullPathName().toStdString());
    options.drainSeconds = 5;
    options.comeBackMs = 50;
    auto bridge = std::async (std::launch::async, [&] { return mcpbridge::runBridge (in, out, log, options); });

    for (int start = 0; start < 3; ++start)
    {
        agent::McpServer mcp (agentCore, approvals, "test");
        agent::McpSocketServer server (mcp, [&dispatcher] (std::function<void()> f) { dispatcher.post (std::move (f)); });
        REQUIRE (server.start (connection.file).wasOk());
        if (start == 0)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (200));
            dispatcher.runPending();
            CHECK (mcp.getConnectedClients().empty());   // nobody has introduced itself yet
            feed.write (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","clientInfo":{"name":"GPT"}}})");
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds (10);
        while (mcp.getConnectedClients().empty() && std::chrono::steady_clock::now() < deadline)
        {
            dispatcher.runPending();
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        CHECK (mcp.getConnectedClients() == std::vector<std::string> { "GPT" });
        for (int i = 0; i < 40; ++i)
        {
            dispatcher.runPending();
            std::this_thread::sleep_for (std::chrono::milliseconds (5));
        }
        CHECK (mcp.getConnectedClients().size() == 1);   // once, not again and again
        server.stop();
        dispatcher.runPending();
        std::this_thread::sleep_for (std::chrono::milliseconds (200));   // tries in vain meanwhile
    }
    feed.end();
    CHECK (bridge.get() == 0);
    const auto replies = parseLines (out.str());
    INFO (out.str());
    CHECK (replies.size() == 1);   // coming back is the bridge's own business
}

TEST_CASE ("A port that AURORA closed is closed, also when a program it started still runs", "[agent][mcp][engine]")
{
    // The players inherited the listening socket: after the connections were switched off
    // and on they came to the old port, where nobody answered (2026-12-26).
    commands::CommandBus bus;
    agent::ToolRegistry registry;
    agent::Agent agentCore (registry, bus);
    Approvals approvals;
    TestDispatcher dispatcher;
    TempFile connection;
    agent::McpServer mcp (agentCore, approvals, "test");
    agent::McpSocketServer server (mcp, [&dispatcher] (std::function<void()> f) { dispatcher.post (std::move (f)); });
    REQUIRE (server.start (connection.file).wasOk());
    const auto oldPort = server.getPort();

    juce::ChildProcess player;
   #if JUCE_WINDOWS
    REQUIRE (player.start (juce::StringArray { "ping", "-n", "30", "127.0.0.1" }, 0));
   #else
    REQUIRE (player.start (juce::StringArray { "sleep", "30" }, 0));
   #endif
    std::this_thread::sleep_for (std::chrono::milliseconds (300));

    const auto before = std::chrono::steady_clock::now();
    server.stop();
    CHECK (std::chrono::steady_clock::now() - before < std::chrono::seconds (2));   // the window must not freeze
    CHECK_FALSE (connection.file.existsAsFile());
    CHECK (player.isRunning());
    {
        juce::StreamingSocket late;
        CHECK_FALSE (late.connect ("127.0.0.1", oldPort, 1000));
    }

    // Switched on again: clients are served again.
    REQUIRE (server.start (connection.file).wasOk());
    RawClient client;
    REQUIRE (client.connectAndAuth (server));
    REQUIRE (client.send (R"({"jsonrpc":"2.0","id":1,"method":"ping"})" "\n"));
    CHECK (waitFor ([&client] { return client.socket.waitUntilReady (true, 0) == 1; }, &dispatcher));
    server.stop();
    player.kill();
}
