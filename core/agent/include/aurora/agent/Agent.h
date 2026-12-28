// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/Plan.h"
#include "aurora/agent/ToolRegistry.h"
#include "aurora/commands/CommandBus.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace aurora::agent
{

/** A checked plan waiting for the user's approval. Move-only.

    Steps run one after another, and each step's command is built when the
    step runs, so a step sees what the steps before it did ("add two tracks,
    then mute track 2" mutes the new track). */
class PendingChange
{
public:
    PendingChange() = default;
    PendingChange (PendingChange&&) noexcept = default;
    PendingChange& operator= (PendingChange&&) noexcept = default;

    bool isEmpty() const noexcept                 { return steps.empty(); }
    const Plan& getPlan() const noexcept          { return plan; }

    /** One line per step, always from what will really run: the command's own
        description (e.g. "Mute Track 2", "Delete Track \"Drums\""), or, for a
        step that is checked when it runs, its tool and arguments
        ("set_track_mute track=3, muted=true"). The plan's own wording can
        never replace it (a plan could say "mute" while deleting). */
    std::vector<std::string> describeSteps() const;

    /** The plan's explanation of a step, in the user's language; empty if it
        has none. Only an addition to describeSteps(), never instead of it. */
    std::string getExplanation (std::size_t step) const
    {
        return step < plan.steps.size() ? plan.steps[step].explanation : std::string();
    }

    /** True for a step that could not be checked against the project as it is
        now, because it depends on an earlier step (e.g. a track that step adds).
        It is checked when it runs; if it fails then, the whole change is undone. */
    bool isCheckedWhenRun (std::size_t step) const  { return step < steps.size() && steps[step].checkedWhenRun; }

private:
    friend class Agent;

    struct Step
    {
        std::string text;
        bool checkedWhenRun = false;
    };

    Plan plan;
    std::vector<Step> steps;
    commands::CommandBus::HistoryPosition basedOn = 0;
};

/** What happened when an approved change ran. */
struct ExecutionReport
{
    bool succeeded = false;
    std::string error;                  ///< empty on success
    int failedStep = -1;                ///< 0-based, -1 if none
    std::size_t stepsApplied = 0;       ///< all steps on success, 0 after a failure (rolled back)
    std::string undoDescription;        ///< the undo step's name on success
    bool action = false;                ///< approved action, not a CommandBus undo step
};

/** Runs AI plans through the Command API (AGENTS.md §6):

    1. prepare(): checks every step: the tool exists and modifies the project,
       the arguments are valid, and the command builds and validates against
       the project as it is now. A step that only fails because of an earlier
       step is accepted and checked when it runs (PendingChange::isCheckedWhenRun).
       Nothing changes.
    2. The user looks at the preview and approves or rejects.
    3. approve(): builds and runs the steps in order, in one CommandBus transaction, named
       "AI: <summary>", so the whole change is one undo step. If any step
       fails, every step already applied is rolled back (no half change).
       Refused if the project changed since prepare() (the preview would be stale).
    4. undoLastChange(): undoes it again, if it is still the last undo step.

    Read-only tools are run with read() and need no approval.
    Message thread only, like the CommandBus. */
class Agent
{
public:
    Agent (const ToolRegistry&, commands::CommandBus&);

    /** Plans longer than this are refused. */
    static constexpr std::size_t maxSteps = 64;

    core::Result prepare (const Plan&, PendingChange& out) const;

    /** Builds the command of one step (the tool must modify the project). */
    core::Result buildStep (const PlanStep&, std::unique_ptr<commands::Command>& out) const;

    /** False once the project changed after prepare(): approve() would refuse it. */
    bool isCurrent (const PendingChange& change) const    { return ! change.isEmpty() && bus.getHistoryPosition() == change.basedOn; }

    /** Runs a prepared change. The change is consumed either way. */
    ExecutionReport approve (PendingChange&&);

    /** Prepare a single approved action. */
    core::Result prepareAction (const std::string& tool, const Json& arguments, PendingChange& out) const;

    /** Undoes the last change approve() made, if nothing else was done after it. */
    core::Result undoLastChange();
    bool canUndoLastChange() const;

    /** Runs a read-only tool after checking its arguments. */
    core::Result read (const std::string& tool, const Json& arguments, Json& answer) const;

    const ToolRegistry& getTools() const noexcept { return tools; }

private:
    const ToolRegistry& tools;
    commands::CommandBus& bus;
    commands::CommandBus::HistoryPosition lastChangePosition = 0;   ///< 0 = none
};

} // namespace aurora::agent
