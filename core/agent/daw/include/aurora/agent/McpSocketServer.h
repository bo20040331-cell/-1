// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/McpServer.h"
#include "aurora/core/Result.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <string>

namespace aurora::agent
{

/** Lets MCP clients reach the running AURORA (M6c).

    An MCP client (Claude Desktop, OpenCode, ...) starts the small `aurora-mcp`
    program, which talks MCP over stdin/stdout and forwards every line to
    this server over a local TCP connection:

    - Listens on 127.0.0.1 only, on a free port.
    - The port and a random token are written to the connection file
      (connectionFile(): <user app data>/AURORA/mcp.json). The first line a
      client sends must be {"auth":"<token>"}; otherwise it is disconnected.
    - Then each line is one JSON-RPC message. Lines are handed to the
      McpServer on the message thread through `dispatch`; its replies are
      queued and written back, one line each, by the connection's own writer
      thread, so the message thread never waits on a client.
    - Limits: a line longer than maxLineBytes, more than maxQueuedMessages
      messages waiting for the message thread, more than maxQueuedReplyBytes
      unread replies, or a client that reads nothing for 3 s while a reply
      waits: that client is disconnected. When a client goes, its changes
      still waiting for the user are withdrawn (McpServer::closeSession).
    - On macOS/Linux the connection file is created readable by this user only;
      starting fails if that is not possible.

    Socket reads and accepts run on background threads; nothing here runs on
    the audio thread. Destroying the server stops it and drops messages not
    yet handled. */
class McpSocketServer
{
public:
    /** Runs a function on the message thread (juce::MessageManager::callAsync
        in the app; a queue in tests). */
    using Dispatcher = std::function<void (std::function<void()>)>;

    McpSocketServer (McpServer&, Dispatcher);
    ~McpSocketServer();

    McpSocketServer (const McpSocketServer&) = delete;
    McpSocketServer& operator= (const McpSocketServer&) = delete;

    /** Starts listening (port 0 = any free port) and writes the connection
        file, if one is given. Fails if already running or the port is taken. */
    core::Result start (const juce::File& connectionFileToWrite = {}, int port = 0);

    /** Stops listening, closes every client and deletes the connection file it wrote. */
    void stop();

    bool isRunning() const;
    int getPort() const;
    std::string getToken() const;
    int getNumClients() const;

    /** Where AURORA writes, and aurora-mcp reads, the port and token. */
    static juce::File connectionFile();

    /** Longest accepted line (a JSON-RPC message), in bytes. Longer: disconnected. */
    static constexpr std::size_t maxLineBytes = 1 << 20;

    /** Messages of one client waiting for the message thread. More: disconnected. */
    static constexpr std::size_t maxQueuedMessages = 64;

    /** Replies not yet read by one client, in bytes. More: disconnected. */
    static constexpr std::size_t maxQueuedReplyBytes = 8u << 20;

private:
    struct State;
    std::shared_ptr<State> state;
};

} // namespace aurora::agent
