// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/commands/CommandBus.h"

#include <algorithm>

namespace aurora::commands
{

using core::Result;

CommandBus::CommandBus (std::size_t maxSteps)
    : maxUndoSteps (std::max<std::size_t> (1, maxSteps))
{
}

CommandBus::~CommandBus() = default;

Result CommandBus::execute (std::unique_ptr<Command> command)
{
    if (command == nullptr)
        return Result::fail ("No command given");

    if (auto r = command->validate(); r.failed())
    {
        if (openTransaction)
        {
            const auto name = openTransaction->description;
            rollbackTransaction();
            return Result::fail (r.getError() + " (transaction \"" + name + "\" rolled back)");
        }
        return r;
    }

    if (auto r = command->apply(); r.failed())
    {
        if (openTransaction)
        {
            const auto name = openTransaction->description;
            rollbackTransaction();
            return Result::fail (r.getError() + " (transaction \"" + name + "\" rolled back)");
        }
        return r;
    }

    if (openTransaction)
    {
        openTransaction->commands.push_back (std::move (command));
        return Result::ok();
    }

    if (! command->shouldAddToHistory())
    {
        notifyListeners();
        return Result::ok();
    }

    Step step;
    step.description = command->getDescription();
    step.commands.push_back (std::move (command));
    pushStep (std::move (step));
    notifyListeners();
    return Result::ok();
}

//==============================================================================
Result CommandBus::beginTransaction (std::string description)
{
    if (openTransaction)
        return Result::fail ("A transaction is already open: " + openTransaction->description);

    Step step;
    step.description = description.empty() ? std::string ("Multiple Changes") : std::move (description);
    openTransaction = std::move (step);
    return Result::ok();
}

Result CommandBus::commitTransaction()
{
    if (! openTransaction)
        return Result::fail ("No transaction is open");

    auto step = std::move (*openTransaction);
    openTransaction.reset();

    const bool hadCommands = ! step.commands.empty();
    std::erase_if (step.commands, [] (const auto& command) { return ! command->shouldAddToHistory(); });

    if (step.commands.empty())
    {
        if (hadCommands)
            notifyListeners();
        return Result::ok();   // nothing changed, no undo step
    }

    pushStep (std::move (step));
    notifyListeners();
    return Result::ok();
}

void CommandBus::rollbackTransaction()
{
    if (! openTransaction)
        return;

    auto step = std::move (*openTransaction);
    openTransaction.reset();

    const bool hadChanges = ! step.commands.empty();
    revertAll (step, true);

    if (hadChanges)
        notifyListeners();
}

//==============================================================================
bool CommandBus::canUndo() const noexcept { return ! openTransaction && ! undoStack.empty(); }
bool CommandBus::canRedo() const noexcept { return ! openTransaction && ! redoStack.empty(); }

Result CommandBus::undo()
{
    if (openTransaction)
        return Result::fail ("Cannot undo while a transaction is open");

    if (undoStack.empty())
        return Result::fail ("Nothing to undo");

    auto step = std::move (undoStack.back());
    undoStack.pop_back();
    revertAll (step);
    redoStack.push_back (std::move (step));
    notifyListeners();
    return Result::ok();
}

Result CommandBus::redo()
{
    if (openTransaction)
        return Result::fail ("Cannot redo while a transaction is open");

    if (redoStack.empty())
        return Result::fail ("Nothing to redo");

    auto& step = redoStack.back();

    // Re-apply in order. If the world changed so a command no longer
    // applies, revert the ones already re-applied and keep the step on the
    // redo stack so nothing is half-applied.
    for (std::size_t i = 0; i < step.commands.size(); ++i)
    {
        if (auto r = step.commands[i]->apply(); r.failed())
        {
            for (std::size_t j = i; j-- > 0;)
                step.commands[j]->revert();

            return Result::fail ("Redo failed: " + r.getError());
        }
    }

    undoStack.push_back (std::move (step));
    redoStack.pop_back();
    notifyListeners();
    return Result::ok();
}

std::string CommandBus::getUndoDescription() const { return canUndo() ? undoStack.back().description : std::string(); }
std::string CommandBus::getRedoDescription() const { return canRedo() ? redoStack.back().description : std::string(); }

void CommandBus::clearHistory()
{
    rollbackTransaction();
    undoStack.clear();
    redoStack.clear();
    baseStateId = nextStepId++;   // the current state is a new starting point
    notifyListeners();
}

CommandBus::HistoryPosition CommandBus::getHistoryPosition() const noexcept
{
    return undoStack.empty() ? baseStateId : undoStack.back().id;
}

//==============================================================================
CommandBus::ListenerId CommandBus::addListener (Listener listener)
{
    const auto id = nextListenerId++;
    listeners.emplace_back (id, std::move (listener));
    return id;
}

void CommandBus::removeListener (ListenerId id)
{
    std::erase_if (listeners, [id] (const auto& entry) { return entry.first == id; });
}

//==============================================================================
void CommandBus::pushStep (Step step)
{
    step.id = nextStepId++;
    redoStack.clear();
    undoStack.push_back (std::move (step));

    if (undoStack.size() > maxUndoSteps)
    {
        // The oldest step can no longer be undone, so its result becomes the
        // new bottom state; it must not compare equal to the original one.
        baseStateId = undoStack.front().id;
        undoStack.erase (undoStack.begin());
    }
}

void CommandBus::notifyListeners()
{
    // Copy so a listener may add/remove listeners while being called.
    const auto current = listeners;

    for (const auto& [id, listener] : current)
        if (listener)
            listener();
}

void CommandBus::revertAll (Step& step, bool forTransactionRollback)
{
    for (auto it = step.commands.rbegin(); it != step.commands.rend(); ++it)
        if (forTransactionRollback)
            (*it)->revertForRollback();
        else
            (*it)->revert();
}

} // namespace aurora::commands
