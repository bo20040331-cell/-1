// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/commands/CommandBus.h"
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectSettings.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>

using namespace aurora::project;

TEST_CASE ("Default project settings are valid", "[project]")
{
    const ProjectSettings s;
    CHECK (validate (s));
    CHECK (s.tempoBpm == 120.0);
    CHECK (s.timeSignature == TimeSignature { 4, 4 });
    CHECK (s.sampleRate == 48000);
}

TEST_CASE ("Settings validation catches out-of-range values", "[project]")
{
    CHECK (validateTempo (20.0));
    CHECK (validateTempo (999.0));
    CHECK (validateTempo (19.99).failed());
    CHECK (validateTempo (1000.0).failed());
    CHECK (validateTempo (std::numeric_limits<double>::quiet_NaN()).failed());

    CHECK (validateTimeSignature ({ 7, 8 }));
    CHECK (validateTimeSignature ({ 0, 4 }).failed());
    CHECK (validateTimeSignature ({ 33, 4 }).failed());
    CHECK (validateTimeSignature ({ 4, 3 }).failed());

    CHECK (validateName ("我的歌"));
    CHECK (validateName ("   ").failed());
    CHECK (validateName (std::string (201, 'a')).failed());
    CHECK (validateName ("bad\nname").failed());

    CHECK (validateSampleRate (44100));
    CHECK (validateSampleRate (1000).failed());
}

TEST_CASE ("Tempo and time signature formatting", "[project]")
{
    CHECK (formatTempo (120.0) == "120");
    CHECK (formatTempo (128.5) == "128.5");
    CHECK (formatTempo (99.126) == "99.13");
    CHECK (formatTimeSignature ({ 6, 8 }) == "6/8");
}

TEST_CASE ("Project commands change settings through the CommandBus with undo", "[project][commands]")
{
    ProjectSettings s;
    aurora::commands::CommandBus bus;

    REQUIRE (bus.execute (std::make_unique<SetTempoCommand> (s, 128.0)));
    REQUIRE (bus.execute (std::make_unique<SetTimeSignatureCommand> (s, TimeSignature { 3, 4 })));
    REQUIRE (bus.execute (std::make_unique<RenameProjectCommand> (s, "Demo")));
    CHECK (s.tempoBpm == 128.0);
    CHECK (s.timeSignature == TimeSignature { 3, 4 });
    CHECK (s.name == "Demo");
    CHECK (bus.getUndoDescription() == "Rename Project to \"Demo\"");

    CHECK (bus.execute (std::make_unique<SetTempoCommand> (s, 5000.0)).failed());
    CHECK (s.tempoBpm == 128.0);

    REQUIRE (bus.undo());
    REQUIRE (bus.undo());
    REQUIRE (bus.undo());
    CHECK (s == ProjectSettings {});
}
