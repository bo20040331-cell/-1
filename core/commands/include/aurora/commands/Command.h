// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"

#include <string>

namespace aurora::commands
{

/** One validated, undoable change to the project.

    A command holds a reference to whatever it modifies (today the
    ProjectSettings; from M1 a Tracktion Edit wrapper) and everything it
    needs to undo itself. Commands are only executed through CommandBus.

    Contract:
    - validate() must not change anything.
    - apply() either succeeds completely or returns a failure and leaves
      the target unchanged.
    - revert() restores exactly the state from before apply(); it is only
      called after a successful apply() and must not fail.
    - All three run on the message thread, never on the audio thread. */
class Command
{
public:
    virtual ~Command() = default;

    /** Stable machine name, e.g. "set_tempo". Used by logs and, later, AI tools. */
    virtual std::string getName() const = 0;

    /** Text for menus and history, e.g. "Set Tempo to 128 BPM". */
    virtual std::string getDescription() const = 0;

    virtual core::Result validate() const = 0;
    virtual core::Result apply() = 0;
    virtual void revert() = 0;

    /** Non-project state changes (for example an application preference) may
        run through approval and a transaction without becoming an undo step. */
    virtual bool shouldAddToHistory() const noexcept { return true; }

    /** A transaction rollback restores even non-undoable side effects. */
    virtual void revertForRollback() { revert(); }
};

} // namespace aurora::commands
