// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace aurora::commands
{

/** Executes commands with validation, undo/redo and transactions.

    - A single executed command becomes one undo step.
    - Commands executed between beginTransaction() and commitTransaction()
      become one undo step. If any of them fails, every command already
      applied in the transaction is reverted (no half-applied state) and
      the transaction ends.
    - Executing a new step clears the redo history.

    Not thread-safe: use it from the message thread only. */
class CommandBus
{
public:
    /** Identifies a point in history; compare with getHistoryPosition()
        to tell whether the project changed since it was saved. */
    using HistoryPosition = std::uint64_t;

    using Listener = std::function<void()>;
    using ListenerId = std::size_t;

    explicit CommandBus (std::size_t maxUndoSteps = 200);
    ~CommandBus();

    CommandBus (const CommandBus&) = delete;
    CommandBus& operator= (const CommandBus&) = delete;

    /** Validates and applies the command. On failure nothing changes. */
    core::Result execute (std::unique_ptr<Command>);

    //==============================================================================
    core::Result beginTransaction (std::string description);
    core::Result commitTransaction();
    /** Reverts every command applied in the open transaction. No-op if none is open. */
    void rollbackTransaction();
    bool isInTransaction() const noexcept       { return openTransaction.has_value(); }
    /** True while an open transaction has already applied at least one command:
        the project has changed, but the change is not in the history yet. */
    bool hasUncommittedChanges() const noexcept { return openTransaction.has_value() && ! openTransaction->commands.empty(); }

    //==============================================================================
    bool canUndo() const noexcept;
    bool canRedo() const noexcept;
    core::Result undo();
    core::Result redo();

    /** Description of the step undo()/redo() would affect, empty if none. */
    std::string getUndoDescription() const;
    std::string getRedoDescription() const;

    std::size_t getNumUndoSteps() const noexcept { return undoStack.size(); }
    std::size_t getNumRedoSteps() const noexcept { return redoStack.size(); }

    /** Forgets all history (e.g. after loading a different project). */
    void clearHistory();

    HistoryPosition getHistoryPosition() const noexcept;

    //==============================================================================
    /** Called after every successful execute, commit, rollback with changes, undo, redo and clearHistory. */
    ListenerId addListener (Listener);
    void removeListener (ListenerId);

private:
    struct Step
    {
        std::string description;
        std::vector<std::unique_ptr<Command>> commands;
        HistoryPosition id = 0;
    };

    void pushStep (Step);
    void notifyListeners();
    static void revertAll (Step&, bool forTransactionRollback = false);

    std::size_t maxUndoSteps;
    std::vector<Step> undoStack, redoStack;
    std::optional<Step> openTransaction;
    HistoryPosition nextStepId = 1;
    HistoryPosition baseStateId = 0;   ///< position when the undo stack is empty

    std::vector<std::pair<ListenerId, Listener>> listeners;
    ListenerId nextListenerId = 1;
};

} // namespace aurora::commands
