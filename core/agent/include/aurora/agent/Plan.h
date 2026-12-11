// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/ToolRegistry.h"

#include <string>
#include <vector>

namespace aurora::agent
{

/** One step of a plan: which tool to call with which arguments. */
struct PlanStep
{
    std::string tool;
    Json arguments = Json::object();
    std::string explanation;   ///< what the step does, in the user's language (may be empty)
};

/** What the agent proposes for one request: a list of modifying tool calls
    that are shown to the user and run together (one undo step) once approved.

    JSON form (used by MCP clients and tests):
    {
      "summary": "Mute track 2 and set the tempo to 90",
      "steps": [ { "tool": "set_track_mute", "arguments": { "track": 2, "muted": true },
                   "explanation": "..." }, ... ]
    } */
struct Plan
{
    std::string request;   ///< the user's words, if the plan came from text
    std::string summary;   ///< short title; becomes the undo step's name
    std::vector<PlanStep> steps;

    Json toJson() const;
    /** Fails on a malformed plan (missing tool name, arguments not an object, ...). */
    static core::Result fromJson (const Json&, Plan& out);
};

} // namespace aurora::agent
