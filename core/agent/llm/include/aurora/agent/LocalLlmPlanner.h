// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/Plan.h"
#include "aurora/agent/ToolRegistry.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

namespace aurora::agent
{

/** Runs a small language model on this computer (llama.cpp, CPU) to turn a
    request the rule-based parser did not understand into a Plan (M6d).

    - The model only writes text; a grammar (llm::buildPlanGrammar) forces
      that text to be a plan or a refusal. The plan then goes through
      Agent::prepare, the preview and the user's Apply like any other.
    - Loading and planning are slow (seconds) and block: call them on a
      background thread, never on the message or audio thread. One plan at
      a time per planner (makePlan is not re-entrant).
    - No llama.cpp type appears here (opaque Impl). */
class LocalLlmPlanner
{
public:
    ~LocalLlmPlanner();

    struct Options
    {
        int contextTokens = 4096;
        int maxOutputTokens = 512;
        int threads = 0;            ///< 0 = half the CPU cores (1..8)
        bool vocabOnly = false;     ///< tests: load only the vocabulary (no planning)
        /** A LoRA adapter on top of the model, and its system prompt: the
            answers are then read as adapter::toPlan describes. */
        std::filesystem::path adapterFile = {};
        std::string adapterPrompt = {};
    };

    /** Loads a GGUF model file. Fails with a readable reason. */
    static core::Result load (const std::filesystem::path& modelFile, std::unique_ptr<LocalLlmPlanner>& out, Options);
    static core::Result load (const std::filesystem::path& modelFile, std::unique_ptr<LocalLlmPlanner>& out)
    {
        return load (modelFile, out, Options {});
    }

    /** Asks the model. `project` is get_project's answer (or null). If
        `cancel` becomes true, stops soon and fails with "Cancelled". */
    core::Result makePlan (const std::string& request, const ToolRegistry&, const Json& project,
                           Plan& out, const std::atomic<bool>* cancel = nullptr);

    /** Checks that the grammar for these tools parses with this model's
        vocabulary (works with vocabOnly). */
    core::Result checkGrammar (const ToolRegistry&) const;

    /** The chat prompt that makePlan would feed the model (works with vocabOnly). */
    core::Result formatPrompt (const std::string& request, const ToolRegistry&, const Json& project, std::string& out) const;

private:
    LocalLlmPlanner();
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace aurora::agent
