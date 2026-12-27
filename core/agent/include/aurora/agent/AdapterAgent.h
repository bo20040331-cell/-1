// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/Plan.h"
#include "aurora/agent/ToolRegistry.h"

#include <string>
#include <vector>

/** The project's own small assistant model: an open base model plus a LoRA
    adapter trained for AURORA. It answers one flat JSON object:

        {"action": "<tool>", "params": {...}}
        {"action": "refuse", "reason": "..."}
        {"action": "ask", "question": "..."}

    It is small and sometimes picks a wrong track, or acts where it should ask.
    So its answer is checked against the user's words and the project here,
    before it becomes a Plan (which still needs the preview and Apply).
    Plain C++, tested without a model. */
namespace aurora::agent::adapter
{

/** The system prompt: `text` with {tracks} ("1 Bass、2 Drums") and {tempo} filled in. */
std::string fillSystemPrompt (std::string text, const Json& project);

/** GBNF that allows only the three forms above, with flat parameter values. */
std::string buildGrammar();

/** Turns the answer into a one-step plan. Fails with the model's question or
    reason, or with AURORA's own question when
    - a track is needed and the request names none (or several match), or
    - the action or its parameters do not fit the tools.
    When the request names one track and the model chose another, the named one
    is used and the step's explanation says so. "A bit louder/quieter" without
    a number changes the current level instead of setting it. */
core::Result toPlan (const std::string& answer, const std::string& request,
                     const ToolRegistry&, const Json& project, Plan& out);

/** The tracks (numbers from 1) that the request names: "第二轨", a track's name, or
    a kind of instrument. Empty: none. Several: it fits more than one. */
std::vector<int> namedTracks (const std::string& request, const Json& project);

/** The words that delete something. */
bool saysDelete (const std::string& request);

/** The built-in sound a user's or model's word means ("鋼琴" -> piano), or empty. */
std::string instrumentPreset (const std::string& said);

/** Looks at the project again after a step was applied. What it finds, in the
    user's language ("第 2 轨 Bass：声像 1"), or a failure that says what is
    not as asked. Empty text: a kind of step that get_project cannot show. */
core::Result lookBack (const PlanStep&, const Json& projectAfter, std::string& found);

} // namespace aurora::agent::adapter
