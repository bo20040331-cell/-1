// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/Agent.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace aurora::agent
{

/** Asks the user to approve a change that an MCP client proposed. AURORA
    shows it in the assistant panel; the user presses Apply or Cancel.
    `done` must be called exactly once, on the message thread: with the
    execution report after Apply, or with a report whose error says why
    nothing was applied (declined, replaced by another request, withdrawn,
    ...). `ticket` names the request for withdrawApproval. */
class ApprovalHandler
{
public:
    virtual ~ApprovalHandler() = default;

    virtual void requestApproval (std::uint64_t ticket, PendingChange change, const std::string& clientName,
                                  std::function<void (const ExecutionReport&)> done) = 0;

    /** The client cancelled request `ticket` (or went away): if it is still
        waiting, stop showing it and call its `done` with `reason`. Nothing
        happens if the user already decided. */
    virtual void withdrawApproval (std::uint64_t ticket, const std::string& reason) = 0;
};

/** The Model Context Protocol server side of AURORA (M6c): JSON-RPC 2.0
    messages in, JSON-RPC messages out. Transport-independent: the socket
    server (McpSocketServer) and tests feed it one message at a time.

    Methods: initialize (protocolVersion required), ping, tools/list,
    tools/call; notifications are accepted without a reply.
    notifications/cancelled withdraws a change still waiting for the user
    (no answer is sent for it then, as MCP asks).

    Every message comes with a session number (one per connected client):
    request ids are only unique within a session. Malformed messages, also
    fields of the wrong JSON type, are answered with an error and never throw.

    Tools offered to the client:
    - every read-only tool of the registry (e.g. get_project), answered at once;
    - every modifying tool, each call proposing a one-step change;
    - propose_change {summary, steps: [{tool, arguments, explanation}]}, a
      multi-step change that becomes one undo step.
    A change is never applied by the client: it is prepared (checked) and
    then shown to the user through the ApprovalHandler; the tools/call
    answer comes when the user has decided. Tool problems are reported as
    tool results with isError = true, as MCP asks.

    Message thread only (like the Agent and the CommandBus). */
class McpServer
{
public:
    McpServer (Agent&, ApprovalHandler&, std::string serverVersion);

    /** Protocol versions this server speaks, newest first. */
    static const std::vector<std::string>& supportedProtocolVersions();

    using Reply = std::function<void (const Json&)>;

    /** Handles one message. `reply` is called once for a request (maybe
        later, after the user's approval; never if the client cancelled it)
        and never for a notification. */
    void handle (const Json& message, const Reply& reply, std::uint64_t session = 0);

    /** Parses one line of JSON first; a parse error is answered with -32700. */
    void handleLine (const std::string& line, const Reply& reply, std::uint64_t session = 0);

    /** The client of `session` is gone: its changes still waiting are withdrawn. */
    void closeSession (std::uint64_t session);

    /** Number of changes waiting for the user's decision (all sessions). */
    std::size_t getNumWaiting() const noexcept   { return waiting->size(); }

    /** The client's name from initialize ("an MCP client" before that). */
    const std::string& getClientName() const noexcept   { return clientName; }

    /** Names of the clients that have introduced themselves and are still there, each once, sorted. */
    std::vector<std::string> getConnectedClients() const;

    /** The connection was switched off as a whole: nobody is connected any more. */
    void forgetClients()   { clients.clear(); }

    /** The MCP tool list (name, description, inputSchema), as tools/list answers. */
    Json listTools() const;

private:
    struct Waiting
    {
        std::uint64_t session = 0;
        std::string id;   ///< request id as JSON text
        bool cancelled = false;
    };
    using WaitingMap = std::map<std::uint64_t, Waiting>;   ///< by ticket

    void handleChecked (const Json& message, const Reply&, std::uint64_t session);
    void cancel (const Json& params, std::uint64_t session);
    void callTool (const Json& id, const Json& params, const Reply&, std::uint64_t session);
    void proposeChange (const Json& id, const Plan&, const Reply&, std::uint64_t session);

    Agent& agent;
    ApprovalHandler& approvals;
    std::string version;
    std::string clientName = "an MCP client";
    std::map<std::uint64_t, std::string> clients;   ///< by session
    std::shared_ptr<WaitingMap> waiting = std::make_shared<WaitingMap>();   ///< weakly held by approval callbacks
    std::uint64_t nextTicket = 1;
};

} // namespace aurora::agent
