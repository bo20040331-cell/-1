// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/commands/CommandBus.h"

#include <catch2/catch_test_macros.hpp>

using namespace aurora;
using commands::CommandBus;
using core::Result;

namespace
{
    /** Adds `amount` to an int. Fails validation for amount == 0,
        fails apply() when `failOnApply` is set. */
    class AddCommand final : public commands::Command
    {
    public:
        AddCommand (int& t, int a, bool failApply = false) : target (t), amount (a), failOnApply (failApply) {}

        std::string getName() const override        { return "add"; }
        std::string getDescription() const override { return "Add " + std::to_string (amount); }
        Result validate() const override            { return amount == 0 ? Result::fail ("amount is zero") : Result::ok(); }
        Result apply() override
        {
            if (failOnApply)
                return Result::fail ("apply failed");
            target += amount;
            return Result::ok();
        }
        void revert() override                      { target -= amount; }

    private:
        int& target;
        int amount;
        bool failOnApply;
    };

    std::unique_ptr<commands::Command> add (int& t, int a, bool failApply = false)
    {
        return std::make_unique<AddCommand> (t, a, failApply);
    }
}

TEST_CASE ("CommandBus executes, undoes and redoes", "[commands]")
{
    int value = 0;
    CommandBus bus;

    REQUIRE (bus.execute (add (value, 5)));
    REQUIRE (bus.execute (add (value, 2)));
    CHECK (value == 7);
    CHECK (bus.getNumUndoSteps() == 2);
    CHECK (bus.getUndoDescription() == "Add 2");

    REQUIRE (bus.undo());
    CHECK (value == 5);
    CHECK (bus.getRedoDescription() == "Add 2");

    REQUIRE (bus.undo());
    CHECK (value == 0);
    CHECK_FALSE (bus.canUndo());
    CHECK (bus.undo().failed());

    REQUIRE (bus.redo());
    REQUIRE (bus.redo());
    CHECK (value == 7);
    CHECK_FALSE (bus.canRedo());
}

TEST_CASE ("CommandBus rejects invalid commands without changing anything", "[commands]")
{
    int value = 1;
    CommandBus bus;

    const auto r = bus.execute (add (value, 0));
    CHECK (r.failed());
    CHECK (r.getError() == "amount is zero");
    CHECK (bus.execute (add (value, 3, true)).failed());
    CHECK (bus.execute (nullptr).failed());

    CHECK (value == 1);
    CHECK (bus.getNumUndoSteps() == 0);
}

TEST_CASE ("A new command clears the redo history", "[commands]")
{
    int value = 0;
    CommandBus bus;

    REQUIRE (bus.execute (add (value, 1)));
    REQUIRE (bus.undo());
    REQUIRE (bus.canRedo());

    REQUIRE (bus.execute (add (value, 10)));
    CHECK_FALSE (bus.canRedo());
    CHECK (value == 10);
}

TEST_CASE ("A transaction is one undo step", "[commands][transaction]")
{
    int value = 0;
    CommandBus bus;

    REQUIRE (bus.beginTransaction ("Make it ten"));
    CHECK (bus.isInTransaction());
    CHECK_FALSE (bus.canUndo());
    REQUIRE (bus.execute (add (value, 4)));
    REQUIRE (bus.execute (add (value, 6)));
    REQUIRE (bus.commitTransaction());

    CHECK (value == 10);
    CHECK (bus.getNumUndoSteps() == 1);
    CHECK (bus.getUndoDescription() == "Make it ten");

    REQUIRE (bus.undo());
    CHECK (value == 0);
    REQUIRE (bus.redo());
    CHECK (value == 10);
}

TEST_CASE ("A failing command rolls back the whole transaction", "[commands][transaction]")
{
    int value = 0;
    CommandBus bus;

    REQUIRE (bus.beginTransaction ("Three changes"));
    REQUIRE (bus.execute (add (value, 1)));
    REQUIRE (bus.execute (add (value, 2)));

    SECTION ("validation failure")
    {
        const auto r = bus.execute (add (value, 0));
        CHECK (r.failed());
        CHECK (r.getError().find ("rolled back") != std::string::npos);
    }

    SECTION ("apply failure")
    {
        CHECK (bus.execute (add (value, 5, true)).failed());
    }

    CHECK (value == 0);
    CHECK_FALSE (bus.isInTransaction());
    CHECK (bus.getNumUndoSteps() == 0);
}

TEST_CASE ("Transactions: explicit rollback, empty commit and misuse", "[commands][transaction]")
{
    int value = 0;
    CommandBus bus;

    REQUIRE (bus.beginTransaction ("t"));
    CHECK (bus.beginTransaction ("nested").failed());
    REQUIRE (bus.execute (add (value, 3)));
    CHECK (bus.undo().failed());
    bus.rollbackTransaction();
    CHECK (value == 0);

    REQUIRE (bus.beginTransaction ("empty"));
    REQUIRE (bus.commitTransaction());
    CHECK (bus.getNumUndoSteps() == 0);

    CHECK (bus.commitTransaction().failed());
}

TEST_CASE ("Undo history is limited", "[commands]")
{
    int value = 0;
    CommandBus bus (3);

    for (int i = 1; i <= 5; ++i)
        REQUIRE (bus.execute (add (value, i)));

    CHECK (bus.getNumUndoSteps() == 3);

    while (bus.canUndo())
        REQUIRE (bus.undo());

    CHECK (value == 1 + 2);   // the two oldest steps can no longer be undone
}

TEST_CASE ("History position identifies states", "[commands]")
{
    int value = 0;
    CommandBus bus (2);
    const auto start = bus.getHistoryPosition();

    REQUIRE (bus.execute (add (value, 1)));
    const auto afterOne = bus.getHistoryPosition();
    CHECK (afterOne != start);

    REQUIRE (bus.undo());
    CHECK (bus.getHistoryPosition() == start);
    REQUIRE (bus.redo());
    CHECK (bus.getHistoryPosition() == afterOne);

    // Once the first step falls off the history, the bottom state is no
    // longer the starting state.
    REQUIRE (bus.execute (add (value, 2)));
    REQUIRE (bus.execute (add (value, 3)));
    while (bus.canUndo())
        REQUIRE (bus.undo());
    CHECK (bus.getHistoryPosition() != start);

    bus.clearHistory();
    CHECK (bus.getHistoryPosition() != start);
}

TEST_CASE ("Listeners are told about changes", "[commands]")
{
    int value = 0, calls = 0;
    CommandBus bus;
    const auto id = bus.addListener ([&] { ++calls; });

    REQUIRE (bus.execute (add (value, 1)));
    CHECK (calls == 1);
    CHECK (bus.execute (add (value, 0)).failed());
    CHECK (calls == 1);

    REQUIRE (bus.beginTransaction ("t"));
    REQUIRE (bus.execute (add (value, 1)));
    CHECK (calls == 1);   // not until commit
    REQUIRE (bus.commitTransaction());
    CHECK (calls == 2);

    REQUIRE (bus.undo());
    CHECK (calls == 3);

    bus.removeListener (id);
    REQUIRE (bus.redo());
    CHECK (calls == 3);
}
