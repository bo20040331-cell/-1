// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/Plan.h"
#include "aurora/agent/ToolRegistry.h"

#include <string>

namespace aurora::agent::llm
{

/** What a language model (local in M6d, cloud in M6e) is told and how its
    answer is read. Model-independent and plain C++, so it is tested without
    a model. The model never acts by itself: its answer is only a Plan, which
    goes through Agent::prepare, the preview and the user's Apply like any other. */

/** The system message: what AURORA is, the modifying tools with their
    arguments, the current project (get_project's answer, may be null) and
    the exact JSON form of the answer, with two examples. */
std::string buildSystemPrompt (const ToolRegistry&, const Json& project);

/** A GBNF grammar (llama.cpp's format) that only allows the answer forms:
    {"summary": "...", "steps": [{"tool": <a modifying tool>, "arguments": {...},
    "explanation": "..."}]} with 1..16 steps, or {"error": "..."}. Argument
    values are strings, numbers or true/false; the Agent checks them later. */
std::string buildPlanGrammar (const ToolRegistry&);

/** Most steps the grammar allows. */
inline constexpr int maxModelSteps = 16;

/** Reads the model's answer. {"error": ...} becomes a failure with that
    reason; anything else that is not a valid plan fails too. `request` is
    stored in the plan. Text around the JSON object is ignored. */
core::Result parsePlanOutput (const std::string& text, const std::string& request, Plan& out);

} // namespace aurora::agent::llm
