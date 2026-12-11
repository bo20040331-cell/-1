// SPDX-License-Identifier: AGPL-3.0-only
// M6a: tool registry argument checks, plans as JSON, and the agent's
// prepare -> approve -> undo flow over the CommandBus (with simple test commands).

#include "aurora/agent/Agent.h"
#include "aurora/agent/Plan.h"
#include "aurora/agent/ToolRegistry.h"

#include <catch2/catch_test_macros.hpp>

using namespace aurora;
using agent::Json;
using core::Result;

namespace
{
    /** Sets an int. Validation fails for negative values; apply() fails for 13. */
    class SetValueCommand final : public commands::Command
    {
    public:
        SetValueCommand (int& t, int v) : target (t), value (v) {}

        std::string getName() const override        { return "set_value"; }
        std::string getDescription() const override { return "Set Value to " + std::to_string (value); }
        Result validate() const override            { return value < 0 ? Result::fail ("negative value") : Result::ok(); }
        Result apply() override
        {
            if (value == 13)
                return Result::fail ("unlucky value");
            old = target;
            target = value;
            return Result::ok();
        }
        void revert() override                      { target = old; }

    private:
        int& target;
        int value, old = 0;
    };

    /** A registry with set_a / set_b (modifying) and get (read-only). */
    struct Fixture
    {
        int a = 0, b = 0;
        agent::ToolRegistry tools;
        commands::CommandBus bus;

        Fixture()
        {
            for (auto [name, target] : { std::pair<const char*, int*> { "set_a", &a }, { "set_b", &b } })
            {
                agent::Tool t;
                t.spec.name = name;
                t.spec.description = "Set a value";
                t.spec.parameters = { { "value", agent::ParameterType::integer, "", true, -100.0, 100.0, {} } };
                t.makeCommand = [target] (const Json& args, std::unique_ptr<commands::Command>& c)
                {
                    c = std::make_unique<SetValueCommand> (*target, args.at ("value").get<int>());
                    return Result::ok();
                };
                REQUIRE (tools.add (std::move (t)).wasOk());
            }

            agent::Tool get;
            get.spec.name = "get";
            get.spec.description = "Read both values";
            get.spec.modifiesProject = false;
            get.read = [this] (const Json&, Json& answer)
            {
                answer = { { "a", a }, { "b", b } };
                return Result::ok();
            };
            REQUIRE (tools.add (std::move (get)).wasOk());
        }

        agent::Plan plan (std::initializer_list<std::pair<const char*, int>> steps)
        {
            agent::Plan p;
            p.summary = "Test";
            for (auto [tool, value] : steps)
                p.steps.push_back ({ tool, { { "value", value } }, "" });
            return p;
        }
    };

    agent::ToolSpec trackSpec()
    {
        agent::ToolSpec spec;
        spec.name = "mute";
        spec.parameters = { { "track", agent::ParameterType::integer, "", false, 1.0, std::nullopt, {} },
                            { "track_name", agent::ParameterType::string, "", false, std::nullopt, std::nullopt, {} },
                            { "muted", agent::ParameterType::boolean, "", true, std::nullopt, std::nullopt, {} },
                            { "kind", agent::ParameterType::string, "", false, std::nullopt, std::nullopt, { "audio", "instrument" } },
                            { "gain", agent::ParameterType::number, "", false, -60.0, 6.0, {} } };
        spec.oneOf = { { "track" }, { "track_name" } };
        return spec;
    }
}

TEST_CASE ("ToolRegistry checks arguments against the spec", "[agent]")
{
    const auto spec = trackSpec();
    const auto check = [&spec] (const Json& args) { return agent::ToolRegistry::checkArguments (spec, args); };

    CHECK (check ({ { "track", 2 }, { "muted", true } }).wasOk());
    CHECK (check ({ { "track", 2.0 }, { "muted", true } }).wasOk());          // whole number as a double
    CHECK (check ({ { "track_name", "Vocal" }, { "muted", false }, { "kind", "audio" }, { "gain", -3.5 } }).wasOk());

    CHECK (check (Json::array()).failed());                                     // not an object
    CHECK (check ({ { "track", 2 } }).failed());                                // required "muted" missing
    CHECK (check ({ { "track", 2 }, { "muted", "yes" } }).failed());            // wrong type
    CHECK (check ({ { "track", 2.5 }, { "muted", true } }).failed());           // not a whole number
    CHECK (check ({ { "track", 0 }, { "muted", true } }).failed());             // below minimum
    CHECK (check ({ { "track", 1 }, { "muted", true }, { "gain", 7 } }).failed());       // above maximum
    CHECK (check ({ { "track", 1 }, { "muted", true }, { "kind", "bus" } }).failed());   // not an allowed value
    CHECK (check ({ { "track", 1 }, { "muted", true }, { "colour", "red" } }).failed()); // unknown argument
    CHECK (check ({ { "muted", true } }).failed());                             // neither track nor track_name
    CHECK (check ({ { "track", 1 }, { "track_name", "A" }, { "muted", true } }).failed()); // both

    // Whole numbers must fit an int (tools convert them); huge ones are refused.
    CHECK (check ({ { "track", 2147483647 }, { "muted", true } }).wasOk());
    CHECK (check ({ { "track", 2147483648.0 }, { "muted", true } }).failed());
    CHECK (check ({ { "track", 1.0e300 }, { "muted", true } }).failed());
    CHECK (check ({ { "track", 18446744073709551615ull }, { "muted", true } }).failed());

    const auto error = check ({ { "track", 0 }, { "muted", true } }).getError();
    CHECK (error.find ("track") != std::string::npos);
}

TEST_CASE ("ToolSpec gives a JSON schema for AI clients", "[agent]")
{
    const auto schema = trackSpec().inputSchema();

    CHECK (schema["type"] == "object");
    CHECK (schema["additionalProperties"] == false);
    CHECK (schema["required"] == Json::array ({ "muted" }));
    CHECK (schema["properties"]["track"]["type"] == "integer");
    CHECK (schema["properties"]["track"]["minimum"] == 1.0);
    CHECK (schema["properties"]["gain"]["maximum"] == 6.0);
    CHECK (schema["properties"]["kind"]["enum"] == Json::array ({ "audio", "instrument" }));
}

TEST_CASE ("ToolRegistry refuses duplicate or incomplete tools", "[agent]")
{
    Fixture f;

    agent::Tool duplicate;
    duplicate.spec.name = "set_a";
    duplicate.makeCommand = [] (const Json&, std::unique_ptr<commands::Command>&) { return Result::ok(); };
    CHECK (f.tools.add (duplicate).failed());

    agent::Tool noFunction;
    noFunction.spec.name = "nothing";
    CHECK (f.tools.add (noFunction).failed());

    agent::Tool badOneOf;
    badOneOf.spec.name = "bad";
    badOneOf.spec.oneOf = { { "missing" } };
    badOneOf.makeCommand = duplicate.makeCommand;
    CHECK (f.tools.add (badOneOf).failed());

    agent::Tool emptyGroup;
    emptyGroup.spec.name = "empty_group";
    emptyGroup.spec.oneOf = { {} };
    emptyGroup.makeCommand = duplicate.makeCommand;
    CHECK (f.tools.add (emptyGroup).failed());

    // A spec with an empty group that never went through add() is refused, not trusted.
    agent::ToolSpec malformed;
    malformed.name = "malformed";
    malformed.oneOf = { {} };
    CHECK (agent::ToolRegistry::checkArguments (malformed, Json::object()).failed());

    CHECK (f.tools.list().size() == 3);
    CHECK (f.tools.find ("get") != nullptr);
    CHECK (f.tools.find ("nothing") == nullptr);
}

TEST_CASE ("Plan round-trips through JSON and rejects malformed plans", "[agent]")
{
    agent::Plan plan;
    plan.request = "make it so";
    plan.summary = "Two steps";
    plan.steps = { { "set_a", { { "value", 1 } }, "Set A" }, { "set_b", Json::object(), "" } };

    agent::Plan back;
    REQUIRE (agent::Plan::fromJson (plan.toJson(), back).wasOk());
    CHECK (back.request == plan.request);
    CHECK (back.summary == plan.summary);
    REQUIRE (back.steps.size() == 2);
    CHECK (back.steps[0].tool == "set_a");
    CHECK (back.steps[0].arguments == Json { { "value", 1 } });
    CHECK (back.steps[0].explanation == "Set A");
    CHECK (back.steps[1].arguments == Json::object());

    agent::Plan untouched;
    untouched.summary = "keep";
    CHECK (agent::Plan::fromJson (Json::array(), untouched).failed());
    CHECK (agent::Plan::fromJson (Json { { "summary", "x" } }, untouched).failed());                        // no steps
    CHECK (agent::Plan::fromJson (Json { { "steps", { { { "arguments", Json::object() } } } } }, untouched).failed());   // no tool
    CHECK (agent::Plan::fromJson (Json { { "steps", { { { "tool", "a" }, { "arguments", 5 } } } } }, untouched).failed());
    CHECK (untouched.summary == "keep");   // a failed parse leaves the target alone
}

TEST_CASE ("Agent runs an approved plan as one undo step", "[agent]")
{
    Fixture f;
    agent::Agent agent (f.tools, f.bus);

    agent::PendingChange change;
    REQUIRE (agent.prepare (f.plan ({ { "set_a", 5 }, { "set_b", 7 } }), change).wasOk());

    // Preparing changes nothing.
    CHECK (f.a == 0);
    CHECK (f.b == 0);
    CHECK (f.bus.getNumUndoSteps() == 0);
    CHECK (change.describeSteps() == std::vector<std::string> { "Set Value to 5", "Set Value to 7" });

    const auto report = agent.approve (std::move (change));
    REQUIRE (report.succeeded);
    CHECK (report.stepsApplied == 2);
    CHECK (report.undoDescription == "AI: Test");
    CHECK (f.a == 5);
    CHECK (f.b == 7);
    CHECK (f.bus.getNumUndoSteps() == 1);
    CHECK (f.bus.getUndoDescription() == "AI: Test");

    REQUIRE (agent.canUndoLastChange());
    REQUIRE (agent.undoLastChange().wasOk());
    CHECK (f.a == 0);
    CHECK (f.b == 0);
    CHECK_FALSE (agent.canUndoLastChange());

    // Redo through the normal history brings the whole change back.
    REQUIRE (f.bus.redo().wasOk());
    CHECK (f.a == 5);
    CHECK (f.b == 7);
}

TEST_CASE ("Agent previews what really runs; the plan's wording is only an addition", "[agent]")
{
    Fixture f;
    agent::Agent agent (f.tools, f.bus);

    // A plan whose explanation does not match its command (e.g. "mute" on a delete):
    // the preview line comes from the command, the explanation is kept apart.
    auto plan = f.plan ({ { "set_a", 1 } });
    plan.steps[0].explanation = "什么都不改";
    plan.summary.clear();

    agent::PendingChange change;
    REQUIRE (agent.prepare (plan, change).wasOk());
    CHECK (change.describeSteps() == std::vector<std::string> { "Set Value to 1" });
    CHECK (change.getExplanation (0) == "什么都不改");
    CHECK (change.getExplanation (5).empty());
    CHECK (change.getPlan().summary == "Set Value to 1");   // empty summary: the only step's real text

    // A step checked when it runs shows its tool and arguments.
    auto later = f.plan ({ { "set_a", 1 }, { "set_b", -1 } });
    REQUIRE (agent.prepare (later, change).wasOk());
    CHECK (change.isCheckedWhenRun (1));
    CHECK (change.describeSteps()[1] == "set_b value=-1");
}

TEST_CASE ("Agent refuses bad plans while preparing, changing nothing", "[agent]")
{
    Fixture f;
    agent::Agent agent (f.tools, f.bus);
    agent::PendingChange change;

    CHECK (agent.prepare (agent::Plan {}, change).failed());                               // no steps
    CHECK (agent.prepare (f.plan ({ { "set_c", 1 } }), change).failed());                  // unknown tool
    CHECK (agent.prepare (f.plan ({ { "get", 1 } }), change).failed());                    // read-only tool in a change
    CHECK (agent.prepare (f.plan ({ { "set_a", 500 } }), change).failed());                // argument out of range

    const auto r = agent.prepare (f.plan ({ { "set_a", -1 }, { "set_b", 1 } }), change);   // step 1 fails validate()
    REQUIRE (r.failed());
    CHECK (r.getError().rfind ("Step 1: ", 0) == 0);
    CHECK (agent.prepare (f.plan ({ { "set_a", 1 }, { "set_c", 1 } }), change).failed());  // step 2: unknown tool
    CHECK (agent.prepare (f.plan ({ { "set_a", 1 }, { "set_b", 500 } }), change).failed()); // step 2: out of range

    agent::Plan tooLong;
    for (std::size_t i = 0; i <= agent::Agent::maxSteps; ++i)
        tooLong.steps.push_back ({ "set_a", { { "value", 1 } }, "" });
    CHECK (agent.prepare (tooLong, change).failed());

    CHECK (change.isEmpty());
    CHECK (f.a == 0);
    CHECK (f.b == 0);
    CHECK (f.bus.getNumUndoSteps() == 0);
}

TEST_CASE ("Agent rolls back the whole change when a step fails while running", "[agent]")
{
    Fixture f;
    agent::Agent agent (f.tools, f.bus);

    agent::PendingChange change;
    REQUIRE (agent.prepare (f.plan ({ { "set_a", 5 }, { "set_b", 13 } }), change).wasOk());   // 13 fails in apply()

    const auto report = agent.approve (std::move (change));
    CHECK_FALSE (report.succeeded);
    CHECK (report.failedStep == 1);
    CHECK (report.stepsApplied == 0);
    CHECK (report.error.find ("unlucky") != std::string::npos);
    CHECK (f.a == 0);   // step 1 was rolled back
    CHECK (f.b == 0);
    CHECK (f.bus.getNumUndoSteps() == 0);
    CHECK_FALSE (f.bus.isInTransaction());
    CHECK_FALSE (agent.canUndoLastChange());
}

TEST_CASE ("Agent checks a step that may depend on an earlier one when it runs", "[agent]")
{
    Fixture f;
    agent::Agent agent (f.tools, f.bus);

    // set_b -1 fails validate() now; as step 2 it might depend on step 1, so it
    // is accepted and checked when it runs, where it fails and undoes step 1.
    agent::PendingChange change;
    REQUIRE (agent.prepare (f.plan ({ { "set_a", 5 }, { "set_b", -1 } }), change).wasOk());
    CHECK_FALSE (change.isCheckedWhenRun (0));
    CHECK (change.isCheckedWhenRun (1));
    CHECK (change.describeSteps().size() == 2);

    const auto report = agent.approve (std::move (change));
    CHECK_FALSE (report.succeeded);
    CHECK (report.failedStep == 1);
    CHECK (report.error.find ("negative") != std::string::npos);
    CHECK (f.a == 0);
    CHECK (f.bus.getNumUndoSteps() == 0);
}

TEST_CASE ("Agent refuses a preview that the project has moved past", "[agent]")
{
    Fixture f;
    agent::Agent agent (f.tools, f.bus);

    agent::PendingChange change;
    REQUIRE (agent.prepare (f.plan ({ { "set_a", 5 } }), change).wasOk());

    // The user changes something by hand before approving.
    REQUIRE (f.bus.execute (std::make_unique<SetValueCommand> (f.b, 2)).wasOk());

    const auto report = agent.approve (std::move (change));
    CHECK_FALSE (report.succeeded);
    CHECK (f.a == 0);
    CHECK (f.bus.getNumUndoSteps() == 1);

    // An open transaction (e.g. a fader drag) also blocks approval.
    REQUIRE (agent.prepare (f.plan ({ { "set_a", 5 } }), change).wasOk());
    REQUIRE (f.bus.beginTransaction ("Drag").wasOk());
    CHECK_FALSE (agent.approve (std::move (change)).succeeded);
    f.bus.rollbackTransaction();
    CHECK (f.a == 0);

    // A preview made inside a transaction is refused: the transaction could be
    // rolled back without the history moving, and the preview would then be stale.
    REQUIRE (f.bus.beginTransaction ("Drag").wasOk());
    REQUIRE (f.bus.execute (std::make_unique<SetValueCommand> (f.b, 9)).wasOk());
    CHECK (agent.prepare (f.plan ({ { "set_a", 5 } }), change).failed());
    f.bus.rollbackTransaction();
    CHECK (f.b == 2);
    CHECK_FALSE (agent.approve (std::move (change)).succeeded);
    CHECK (f.a == 0);

    // An empty (already used) change does nothing.
    CHECK_FALSE (agent.approve (agent::PendingChange {}).succeeded);
}

TEST_CASE ("Agent only undoes its own change while it is the last step", "[agent]")
{
    Fixture f;
    agent::Agent agent (f.tools, f.bus);

    CHECK (agent.undoLastChange().failed());   // nothing done yet

    agent::PendingChange change;
    REQUIRE (agent.prepare (f.plan ({ { "set_a", 5 } }), change).wasOk());
    REQUIRE (agent.approve (std::move (change)).succeeded);

    REQUIRE (f.bus.execute (std::make_unique<SetValueCommand> (f.b, 2)).wasOk());
    CHECK_FALSE (agent.canUndoLastChange());
    CHECK (agent.undoLastChange().failed());
    CHECK (f.a == 5);
    CHECK (f.b == 2);
}

TEST_CASE ("Agent runs read-only tools without approval", "[agent]")
{
    Fixture f;
    f.a = 3;
    agent::Agent agent (f.tools, f.bus);

    Json answer;
    REQUIRE (agent.read ("get", Json::object(), answer).wasOk());
    CHECK (answer == Json { { "a", 3 }, { "b", 0 } });

    CHECK (agent.read ("set_a", { { "value", 1 } }, answer).failed());   // modifying tools need a plan
    CHECK (agent.read ("nope", Json::object(), answer).failed());
    CHECK (agent.read ("get", { { "x", 1 } }, answer).failed());          // unknown argument
    CHECK (f.a == 3);
}
