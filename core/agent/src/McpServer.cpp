// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/McpServer.h"

#include <set>
#include <algorithm>

namespace aurora::agent
{

namespace
{
    constexpr const char* proposeChangeTool = "propose_change";

    namespace errors
    {
        constexpr int parse = -32700;
        constexpr int invalidRequest = -32600;
        constexpr int methodNotFound = -32601;
        constexpr int invalidParams = -32602;
    }

    Json errorReply (const Json& id, int code, const std::string& message)
    {
        return { { "jsonrpc", "2.0" }, { "id", id }, { "error", { { "code", code }, { "message", message } } } };
    }

    Json resultReply (const Json& id, Json result)
    {
        return { { "jsonrpc", "2.0" }, { "id", id }, { "result", std::move (result) } };
    }

    /** A tools/call result with one text block. */
    Json toolResult (const std::string& text, bool isError)
    {
        return { { "content", Json::array ({ { { "type", "text" }, { "text", text } } }) }, { "isError", isError } };
    }

    Json proposeChangeSchema()
    {
        return {
            { "type", "object" },
            { "properties", {
                { "summary", { { "type", "string" }, { "description", "Short title of the change; shown to the user and used as the undo step's name" } } },
                { "steps", {
                    { "type", "array" },
                    { "minItems", 1 },
                    { "maxItems", Agent::maxSteps },
                    { "description", "Tool calls run in order; each step sees what the earlier steps did" },
                    { "items", {
                        { "type", "object" },
                        { "properties", {
                            { "tool", { { "type", "string" }, { "description", "Name of a modifying tool from tools/list" } } },
                            { "arguments", { { "type", "object" } } },
                            { "explanation", { { "type", "string" }, { "description", "What the step does, in the user's language" } } } } },
                        { "required", Json::array ({ "tool" }) } } } } } } },
            { "required", Json::array ({ "steps" }) },
            { "additionalProperties", false } };
    }

    /** The step lines of a proposed change, kept for the answer to the client. */
    struct PendingChangeSummary
    {
        std::vector<std::string> steps;
    };

    std::string describeReport (const ExecutionReport& report, const PendingChangeSummary& summary)
    {
        if (! report.succeeded)
            return "Not applied: " + (report.error.empty() ? std::string ("unknown reason") : report.error)
                 + ". The project is unchanged.";

        std::string text = "Applied as one undo step (\"" + report.undoDescription + "\"):";
        for (const auto& s : summary.steps)
            text += "\n- " + s;
        return text;
    }
}

//==============================================================================
McpServer::McpServer (Agent& a, ApprovalHandler& h, std::string v)
    : agent (a), approvals (h), version (std::move (v))
{
}

const std::vector<std::string>& McpServer::supportedProtocolVersions()
{
    static const std::vector<std::string> versions { "2025-06-18", "2025-03-26", "2024-11-05" };
    return versions;
}

Json McpServer::listTools() const
{
    Json tools = Json::array();

    for (const auto* spec : agent.getTools().list())
    {
        auto description = spec->description;
        if (spec->modifiesProject || spec->requiresApproval)
            description += " Unless the user lets AI apps act by themselves, AURORA asks them first (Apply or Cancel); the answer comes after that.";

        tools.push_back ({ { "name", spec->name }, { "description", description }, { "inputSchema", spec->inputSchema() } });
    }

    tools.push_back ({ { "name", proposeChangeTool },
                       { "description", "Several changes at once (the modifying tools above as steps), run in order as one undo step. Unless the user lets AI apps "
                                        "act by themselves, they see all steps and press Apply or Cancel in AURORA; the answer comes after that." },
                       { "inputSchema", proposeChangeSchema() } });
    return tools;
}

void McpServer::handleLine (const std::string& line, const Reply& reply, std::uint64_t session)
{
    Json message;

    try
    {
        message = Json::parse (line);
    }
    catch (const Json::exception&)
    {
        reply (errorReply (nullptr, errors::parse, "Parse error"));
        return;
    }

    handle (message, reply, session);
}

void McpServer::handle (const Json& message, const Reply& reply, std::uint64_t session)
{
    // Fields are type-checked below; this is the last line of defence, so a
    // client can never make AURORA throw on the message thread.
    try
    {
        handleChecked (message, reply, session);
    }
    catch (const Json::exception&)
    {
        Json id = nullptr;
        if (message.is_object() && message.contains ("id") && (message.at ("id").is_string() || message.at ("id").is_number_integer()))
            id = message.at ("id");
        reply (errorReply (id, errors::invalidRequest, "Invalid request"));
    }
}

void McpServer::handleChecked (const Json& message, const Reply& reply, std::uint64_t session)
{
    if (message.is_array())
    {
        reply (errorReply (nullptr, errors::invalidRequest, "Batches are not supported"));
        return;
    }

    const auto isString = [] (const Json& object, const char* key, const char* expected = nullptr)
    {
        if (! object.contains (key) || ! object.at (key).is_string())
            return false;
        return expected == nullptr || object.at (key).get<std::string>() == expected;
    };

    if (! message.is_object() || ! isString (message, "jsonrpc", "2.0") || ! isString (message, "method"))
    {
        // A response from the client (we send no requests) is ignored.
        if (message.is_object() && (message.contains ("result") || message.contains ("error")))
            return;

        const auto id = message.is_object() && message.contains ("id")
                            && (message.at ("id").is_string() || message.at ("id").is_number_integer())
                          ? message.at ("id") : Json (nullptr);
        reply (errorReply (id, errors::invalidRequest, "Invalid request"));
        return;
    }

    const auto method = message.at ("method").get<std::string>();
    const bool isNotification = ! message.contains ("id");
    const auto id = isNotification ? Json (nullptr) : message.at ("id");
    const auto params = message.contains ("params") ? message.at ("params") : Json::object();

    if (isNotification)
    {
        if (method == "notifications/cancelled")
            cancel (params, session);
        return;   // notifications/initialized, ...: nothing to answer
    }

    if (! id.is_string() && ! id.is_number_integer())
    {
        reply (errorReply (nullptr, errors::invalidRequest, "The id must be a string or an integer"));
        return;
    }

    if (! params.is_object())
    {
        reply (errorReply (id, errors::invalidParams, "params must be an object"));
        return;
    }

    if (method == "initialize")
    {
        if (! isString (params, "protocolVersion"))
        {
            reply (errorReply (id, errors::invalidParams, "initialize needs protocolVersion (a string)"));
            return;
        }

        const auto requested = params.at ("protocolVersion").get<std::string>();
        const auto& supported = supportedProtocolVersions();
        const auto chosen = std::find (supported.begin(), supported.end(), requested) != supported.end() ? requested : supported.front();

        if (params.contains ("clientInfo") && params.at ("clientInfo").is_object()
            && params.at ("clientInfo").contains ("name") && params.at ("clientInfo").at ("name").is_string())
            clientName = params.at ("clientInfo").at ("name").get<std::string>();
        else
            clientName = "an MCP client";
        clients[session] = clientName;

        reply (resultReply (id, {
            { "protocolVersion", chosen },
            { "capabilities", { { "tools", { { "listChanged", false } } } } },
            { "serverInfo", { { "name", "AURORA" }, { "version", version } } },
            { "instructions", "AURORA is a digital audio workstation. Call get_project first to see the tracks "
                              "(track numbers start at 1 at the top). To write music: add_track (instrument), set_instrument, write_midi_clip, then transport to play it. "
                              "light_instrument opens the improvisation studio and directs its rule-based accompaniment. When the user says what should be better in AURORA itself, "
                              "keep it with write_down_feedback; do not claim it is fixed. "
                              "The user can let AI apps act by themselves; otherwise each change waits until they press Apply, and the tool answer arrives after that. "
                              "One call = one undo step." } }));
        return;
    }

    if (method == "ping")
    {
        reply (resultReply (id, Json::object()));
        return;
    }

    if (method == "tools/list")
    {
        reply (resultReply (id, { { "tools", listTools() } }));
        return;
    }

    if (method == "tools/call")
    {
        callTool (id, params, reply, session);
        return;
    }

    reply (errorReply (id, errors::methodNotFound, "Method not found: " + method));
}

void McpServer::cancel (const Json& params, std::uint64_t session)
{
    if (! params.is_object() || ! params.contains ("requestId"))
        return;

    const auto& requestId = params.at ("requestId");
    if (! requestId.is_string() && ! requestId.is_number_integer())
        return;

    const auto key = requestId.dump();
    for (auto& [ticket, w] : *waiting)
    {
        if (w.session == session && w.id == key && ! w.cancelled)
        {
            w.cancelled = true;   // the client wants no answer any more
            approvals.withdrawApproval (ticket, "The AI app cancelled its request");
            return;
        }
    }
}

std::vector<std::string> McpServer::getConnectedClients() const
{
    std::set<std::string> names;
    for (const auto& [session, name] : clients)
        names.insert (name);
    return { names.begin(), names.end() };
}

void McpServer::closeSession (std::uint64_t session)
{
    clients.erase (session);

    std::vector<std::uint64_t> tickets;
    for (auto& [ticket, w] : *waiting)
    {
        if (w.session == session && ! w.cancelled)
        {
            w.cancelled = true;
            tickets.push_back (ticket);
        }
    }

    for (auto ticket : tickets)
        approvals.withdrawApproval (ticket, "The AI app disconnected");
}

void McpServer::callTool (const Json& id, const Json& params, const Reply& reply, std::uint64_t session)
{
    if (! params.is_object() || ! params.contains ("name") || ! params.at ("name").is_string())
    {
        reply (errorReply (id, errors::invalidParams, "tools/call needs a tool name"));
        return;
    }

    const auto name = params.at ("name").get<std::string>();
    const auto arguments = params.contains ("arguments") && ! params.at ("arguments").is_null() ? params.at ("arguments") : Json::object();

    if (! arguments.is_object())
    {
        reply (errorReply (id, errors::invalidParams, "arguments must be an object"));
        return;
    }

    if (name == proposeChangeTool)
    {
        Plan plan;
        if (auto r = Plan::fromJson (arguments, plan); r.failed())
        {
            reply (resultReply (id, toolResult (r.getError(), true)));
            return;
        }

        plan.request = "From " + clientName;
        proposeChange (id, plan, reply, session);
        return;
    }

    const auto* tool = agent.getTools().find (name);

    if (tool == nullptr)
    {
        reply (errorReply (id, errors::invalidParams, "Unknown tool: " + name));
        return;
    }

    if (tool->spec.requiresApproval)
    {
        PendingChange change;
        if (auto r = agent.prepareAction (name, arguments, change); r.failed())
            reply (resultReply (id, toolResult (r.getError() + ". Nothing was shown to the user.", true)));
        else
        {
            const auto ticket = nextTicket++;
            (*waiting)[ticket] = { session, id.dump(), false };
            std::weak_ptr<WaitingMap> weakWaiting = waiting;
            approvals.requestApproval (ticket, std::move (change), clientName,
                [ticket, weakWaiting, id, reply] (const ExecutionReport& report)
                {
                    bool cancelled = false;
                    if (auto w = weakWaiting.lock())
                        if (auto it = w->find (ticket); it != w->end()) { cancelled = it->second.cancelled; w->erase (it); }
                    if (! cancelled)
                        reply (resultReply (id, toolResult (report.succeeded ? "Succeeded: " + report.undoDescription
                                                                           : "Rejected: " + report.error, ! report.succeeded)));
                });
        }
        return;
    }

    if (! tool->spec.modifiesProject)
    {
        Json answer;
        if (auto r = agent.read (name, arguments, answer); r.failed())
            reply (resultReply (id, toolResult (r.getError(), true)));
        else
            reply (resultReply (id, toolResult (answer.dump (2), false)));
        return;
    }

    Plan plan;
    plan.request = "From " + clientName;
    plan.steps.push_back ({ name, arguments, "" });
    proposeChange (id, plan, reply, session);
}

void McpServer::proposeChange (const Json& id, const Plan& plan, const Reply& reply, std::uint64_t session)
{
    PendingChange change;

    if (auto r = agent.prepare (plan, change); r.failed())
    {
        reply (resultReply (id, toolResult (r.getError() + ". Nothing was shown to the user.", true)));
        return;
    }

    PendingChangeSummary summary { change.describeSteps() };

    const auto ticket = nextTicket++;
    (*waiting)[ticket] = { session, id.dump(), false };
    std::weak_ptr<WaitingMap> weakWaiting = waiting;

    approvals.requestApproval (ticket, std::move (change), clientName,
                               [ticket, weakWaiting, id, reply, summary] (const ExecutionReport& report)
                               {
                                   bool cancelled = false;
                                   if (auto w = weakWaiting.lock())
                                   {
                                       if (auto it = w->find (ticket); it != w->end())
                                       {
                                           cancelled = it->second.cancelled;
                                           w->erase (it);
                                       }
                                   }

                                   if (! cancelled)
                                       reply (resultReply (id, toolResult (describeReport (report, summary), ! report.succeeded)));
                               });
}

} // namespace aurora::agent
