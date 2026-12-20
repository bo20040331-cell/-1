// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"
#include "aurora/core/Result.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace aurora::agent
{

using Json = nlohmann::json;

/** Type of one tool argument. */
enum class ParameterType
{
    integer,
    number,
    string,
    boolean
};

/** One argument of a tool, e.g. "bpm" of set_tempo. */
struct ToolParameter
{
    std::string name;
    ParameterType type = ParameterType::string;
    std::string description;
    bool required = false;
    std::optional<double> minimum, maximum;   ///< integer and number only
    std::vector<std::string> allowedValues;   ///< string only; empty = any string
};

/** What a tool is and what it takes. The same description is shown to the
    user, used by the rule-based parser and, later, sent to MCP clients. */
struct ToolSpec
{
    std::string name;                        ///< stable machine name, e.g. "set_tempo"
    std::string description;                 ///< one English sentence for AI clients
    std::vector<ToolParameter> parameters;
    /** At least one of these groups must be fully given, e.g. {{"track"}, {"track_name"}}.
        Empty = no such rule. Exactly one group may be given. */
    std::vector<std::vector<std::string>> oneOf;
    /** True: the tool builds an undoable Command. False for reads and actions. */
    bool modifiesProject = true;
    /** Action tools are approved and executed, but do not create Commands or transactions. */
    bool requiresApproval = false;

    /** JSON Schema ("type": "object") of the arguments, for MCP clients. */
    Json inputSchema() const;
};

/** A tool the AI agent may use. A tool never changes the project by itself:
    a modifying tool turns validated arguments into a Command, which the Agent
    executes through the CommandBus after the user approved it (AGENTS.md §6). */
struct Tool
{
    ToolSpec spec;

    /** Modifying tools: build the command for already type-checked arguments.
        May read the project (e.g. to turn "track 2" into a track id) but must
        not change it. Fails with a user-readable reason. */
    std::function<core::Result (const Json& arguments, std::unique_ptr<commands::Command>& command)> makeCommand;

    /** Read-only tools: answer with JSON. Must not change the project. */
    std::function<core::Result (const Json& arguments, Json& answer)> read;
    /** Approved non-command action. */
    std::function<core::Result (const Json& arguments, std::string& result)> act;
    /** Optional side-effect-free check run both when previewing and approving an action. */
    std::function<core::Result (const Json& arguments)> checkAction;
};

/** The tools the agent knows. Message thread only. */
class ToolRegistry
{
public:
    /** Fails if the name is empty or taken, or the tool lacks the function its kind needs. */
    core::Result add (Tool);

    const Tool* find (const std::string& name) const;
    bool contains (const std::string& name) const    { return find (name) != nullptr; }

    /** All tools in the order they were added. */
    std::vector<const ToolSpec*> list() const;

    /** Checks arguments against the spec: an object, no unknown names, every
        required one present, types, ranges, allowed values and the oneOf rule.
        Integers given as whole numbers (2.0) are accepted. */
    static core::Result checkArguments (const ToolSpec&, const Json& arguments);

private:
    std::vector<Tool> tools;
};

} // namespace aurora::agent
