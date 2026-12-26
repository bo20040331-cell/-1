// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/Agent.h"

#include <algorithm>

namespace aurora::agent
{

using core::Result;

std::vector<std::string> PendingChange::describeSteps() const
{
    std::vector<std::string> lines;
    lines.reserve (steps.size());

    for (const auto& s : steps)
        lines.push_back (s.text);

    return lines;
}

//==============================================================================
Agent::Agent (const ToolRegistry& t, commands::CommandBus& b)
    : tools (t), bus (b)
{
}

Result Agent::buildStep (const PlanStep& step, std::unique_ptr<commands::Command>& out) const
{
    const auto* tool = tools.find (step.tool);

    if (tool == nullptr)
        return Result::fail ("unknown tool \"" + step.tool + "\"");
    if (! tool->spec.modifiesProject)
        return Result::fail ("\"" + step.tool + "\" only reads the project; it cannot be part of a change");
    if (auto r = ToolRegistry::checkArguments (tool->spec, step.arguments); r.failed())
        return r;

    std::unique_ptr<commands::Command> command;

    if (auto r = tool->makeCommand (step.arguments, command); r.failed())
        return r;
    if (command == nullptr)
        return Result::fail ("\"" + step.tool + "\" made no command");

    out = std::move (command);
    return Result::ok();
}

namespace
{
    /** "set_track_mute track=3, muted=true" */
    std::string describeCall (const PlanStep& step)
    {
        std::string args;
        if (step.arguments.is_object())
            for (const auto& [key, value] : step.arguments.items())
            {
                auto text = value.dump (-1, ' ', false, Json::error_handler_t::replace);
                // A whole part written as text would push every other step off the screen.
                if (step.tool == "write_midi_clip" && key == "notes" && value.is_string() && text.size() > 60)
                    text = std::to_string (std::count (text.begin(), text.end(), ' ') + 1) + " notes";
                args += (args.empty() ? " " : ", ") + key + "=" + text;
            }
        return step.tool + args;
    }
}

Result Agent::prepare (const Plan& plan, PendingChange& out) const
{
    // A preview made inside a transaction could be rolled back without the
    // history moving, and then be approved against a different project.
    if (bus.isInTransaction())
        return Result::fail ("Another change is still in progress; try again when it is finished");
    if (plan.steps.empty())
        return Result::fail ("The plan has no steps");
    if (plan.steps.size() > maxSteps)
        return Result::fail ("The plan has too many steps (at most " + std::to_string (maxSteps) + ")");

    if (plan.steps.size() == 1)
        if (const auto* tool = tools.find (plan.steps.front().tool); tool != nullptr && tool->spec.requiresApproval)
            return prepareAction (plan.steps.front().tool, plan.steps.front().arguments, out);

    PendingChange change;
    change.plan = plan;

    for (std::size_t i = 0; i < plan.steps.size(); ++i)
    {
        const auto& step = plan.steps[i];
        const auto where = "Step " + std::to_string (i + 1) + ": ";
        const auto* tool = tools.find (step.tool);

        // Mistakes in the plan itself never depend on earlier steps.
        if (tool == nullptr)
            return Result::fail (where + "unknown tool \"" + step.tool + "\"");
        if (! tool->spec.modifiesProject)
            return Result::fail (where + "\"" + step.tool + "\" only reads the project; it cannot be part of a change");
        if (auto r = ToolRegistry::checkArguments (tool->spec, step.arguments); r.failed())
            return Result::fail (where + r.getError());

        // Building and validating look at the project as it is now, before any
        // step ran. After the first step, a failure may only mean that the step
        // needs an earlier one (a track it adds): it is checked again when it runs.
        std::unique_ptr<commands::Command> command;
        auto r = buildStep (step, command);

        if (r.wasOk())
            r = command->validate();

        PendingChange::Step preview;

        if (r.failed())
        {
            if (i == 0)
                return Result::fail (where + r.getError());

            preview.checkedWhenRun = true;
        }

        // What will really run, never the plan's own wording.
        preview.text = command != nullptr && r.wasOk() ? command->getDescription() : describeCall (step);

        change.steps.push_back (std::move (preview));
    }

    if (change.plan.summary.empty())
        change.plan.summary = change.steps.size() == 1 ? change.steps.front().text
                                                       : std::to_string (change.steps.size()) + " changes";

    change.basedOn = bus.getHistoryPosition();
    out = std::move (change);
    return Result::ok();
}

Result Agent::prepareAction (const std::string& name, const Json& arguments, PendingChange& out) const
{
    if (bus.isInTransaction()) return Result::fail ("Another change is still in progress; try again when it is finished");
    const auto* tool = tools.find (name);
    if (tool == nullptr) return Result::fail ("Unknown tool \"" + name + "\"");
    if (! tool->spec.requiresApproval) return Result::fail ("\"" + name + "\" is not an approved action");
    if (auto r = ToolRegistry::checkArguments (tool->spec, arguments); r.failed()) return r;
    if (tool->checkAction)
        if (auto r = tool->checkAction (arguments); r.failed()) return r;
    PendingChange change;
    change.plan.steps.push_back ({ name, arguments, {} });
    change.plan.summary = name;
    change.steps.push_back ({ describeCall (change.plan.steps.front()), false });
    change.basedOn = bus.getHistoryPosition();
    out = std::move (change);
    return Result::ok();
}

ExecutionReport Agent::approve (PendingChange&& pending)
{
    auto change = std::move (pending);
    ExecutionReport report;

    if (change.isEmpty())
    {
        report.error = "Nothing to apply";
        return report;
    }

    if (bus.isInTransaction())
    {
        report.error = "Another change is still in progress; try again when it is finished";
        return report;
    }

    if (bus.getHistoryPosition() != change.basedOn)
    {
        report.error = "The project changed after the preview was made; make a new preview";
        return report;
    }

    if (change.plan.steps.size() == 1)
    {
        const auto* tool = tools.find (change.plan.steps.front().tool);
        if (tool != nullptr && tool->spec.requiresApproval)
        {
            report.action = true;
            if (tool->checkAction)
                if (auto r = tool->checkAction (change.plan.steps.front().arguments); r.failed())
                {
                    report.error = r.getError();
                    return report;
                }
            std::string message;
            if (auto r = tool->act (change.plan.steps.front().arguments, message); r.failed())
                report.error = r.getError();
            else
            {
                report.succeeded = true;
                report.undoDescription = message;
            }
            return report;
        }
    }

    // A single tool has an accurate command description already. Keep that
    // description in undo history; grouped proposals retain their AI summary.
    const auto description = change.steps.size() == 1 ? change.steps.front().text
                                                       : "AI: " + change.plan.summary;

    if (auto r = bus.beginTransaction (description); r.failed())
    {
        report.error = r.getError();
        return report;
    }

    for (std::size_t i = 0; i < change.plan.steps.size(); ++i)
    {
        std::unique_ptr<commands::Command> command;
        auto r = buildStep (change.plan.steps[i], command);

        if (r.wasOk())
            r = bus.execute (std::move (command));   // rolls the transaction back itself on failure

        if (r.failed())
        {
            bus.rollbackTransaction();   // no-op if already rolled back
            report.error = "Step " + std::to_string (i + 1) + ": " + r.getError();
            report.failedStep = static_cast<int> (i);
            return report;
        }
    }

    if (auto r = bus.commitTransaction(); r.failed())
    {
        bus.rollbackTransaction();
        report.error = r.getError();
        return report;
    }

    lastChangePosition = bus.getHistoryPosition();
    report.succeeded = true;
    report.stepsApplied = change.plan.steps.size();
    report.undoDescription = description;
    return report;
}

bool Agent::canUndoLastChange() const
{
    return lastChangePosition != 0
        && bus.canUndo()
        && bus.getHistoryPosition() == lastChangePosition;
}

Result Agent::undoLastChange()
{
    if (! canUndoLastChange())
        return Result::fail ("There is no AI change to undo, or other changes were made after it");

    auto r = bus.undo();

    if (r.wasOk())
        lastChangePosition = 0;

    return r;
}

Result Agent::read (const std::string& name, const Json& arguments, Json& answer) const
{
    const auto* tool = tools.find (name);

    if (tool == nullptr)
        return Result::fail ("Unknown tool \"" + name + "\"");
    if (tool->spec.modifiesProject)
        return Result::fail ("\"" + name + "\" changes the project; it must go through a plan and the user's approval");
    if (auto r = ToolRegistry::checkArguments (tool->spec, arguments); r.failed())
        return r;

    Json result;

    if (auto r = tool->read (arguments, result); r.failed())
        return r;

    answer = std::move (result);
    return Result::ok();
}

} // namespace aurora::agent
