// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/commands/CommandBus.h"
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectDocument.h"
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

TEST_CASE ("Loop range validation and defaulting", "[project][cycle]")
{
    CHECK (validateLoopRange ({ 0.0, 16.0 }));
    CHECK (validateLoopRange ({ -1.0, 16.0 }).failed());
    CHECK (validateLoopRange ({ 4.0, 4.0 }).failed());
    CHECK (validateLoopRange ({ 0.0, std::numeric_limits<double>::infinity() }).failed());
    CHECK (defaultLoopRange (std::nullopt, 3.0) == LoopRange { 0.0, 12.0 });
    CHECK (defaultLoopRange (LoopRange { 2.0, 5.0 }, 4.0) == LoopRange { 2.0, 5.0 });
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

TEST_CASE ("Set loop range and enabled state are undoable project changes", "[project][commands][cycle]")
{
    ProjectDocument document;
    auto& settings = document.getSettingsForCommands();
    auto& bus = document.getCommandBus();
    REQUIRE (bus.execute (std::make_unique<SetLoopRangeCommand> (settings, LoopRange { 4.0, 12.0 })));
    CHECK (bus.getNumUndoSteps() == 1);
    REQUIRE (bus.execute (std::make_unique<SetLoopEnabledCommand> (document, true)));
    CHECK (bus.getNumUndoSteps() == 2);
    CHECK (settings.loopEnabled);

    REQUIRE (bus.undo());
    CHECK (settings.loopRange == LoopRange { 4.0, 12.0 });
    CHECK_FALSE (settings.loopEnabled);
    REQUIRE (bus.undo());
    CHECK_FALSE (settings.loopRange.has_value());
    CHECK_FALSE (settings.loopEnabled);
    REQUIRE (bus.redo());
    CHECK (settings.loopRange == LoopRange { 4.0, 12.0 });
    REQUIRE (bus.redo());
    CHECK (settings.loopEnabled);
}
