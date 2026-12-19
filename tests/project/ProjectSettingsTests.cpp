// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/commands/CommandBus.h"
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectDocument.h"
#include "aurora/project/ProjectSettings.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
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

TEST_CASE ("Tempo changes are validated and undoable", "[project][commands][tempo]")
{
    ProjectSettings s;
    aurora::commands::CommandBus bus;

    const std::vector<TempoChange> two { { 16.0, 90.0 }, { 32.0, 150.0 } };
    REQUIRE (bus.execute (std::make_unique<SetTempoChangesCommand> (s, two, "Add Tempo Change")));
    CHECK (s.tempoChanges == two);
    CHECK (bus.getUndoDescription() == "Add Tempo Change");
    CHECK (validate (s).wasOk());

    // Refused, changing nothing: the same list, a change at the start, out of
    // order, two at one beat, a bad tempo, too many.
    CHECK (bus.execute (std::make_unique<SetTempoChangesCommand> (s, two)).failed());
    CHECK (bus.execute (std::make_unique<SetTempoChangesCommand> (s, std::vector<TempoChange> { { 0.0, 90.0 } })).failed());
    CHECK (bus.execute (std::make_unique<SetTempoChangesCommand> (s, std::vector<TempoChange> { { 8.0, 90.0 }, { 4.0, 90.0 } })).failed());
    CHECK (bus.execute (std::make_unique<SetTempoChangesCommand> (s, std::vector<TempoChange> { { 8.0, 90.0 }, { 8.0, 100.0 } })).failed());
    CHECK (bus.execute (std::make_unique<SetTempoChangesCommand> (s, std::vector<TempoChange> { { 8.0, 10.0 } })).failed());
    CHECK (bus.execute (std::make_unique<SetTempoChangesCommand> (s, std::vector<TempoChange> { { -1.0, 90.0 } })).failed());
    CHECK (bus.execute (std::make_unique<SetTempoChangesCommand> (s, std::vector<TempoChange> { { std::numeric_limits<double>::quiet_NaN(), 90.0 } })).failed());
    std::vector<TempoChange> tooMany;
    for (size_t i = 1; i <= limits::maxTempoChanges + 1; ++i)
        tooMany.push_back ({ (double) i, 120.0 });
    CHECK (bus.execute (std::make_unique<SetTempoChangesCommand> (s, tooMany)).failed());
    tooMany.pop_back();
    CHECK (validateTempoChanges (tooMany).wasOk());
    CHECK (s.tempoChanges == two);

    REQUIRE (bus.execute (std::make_unique<SetTempoChangesCommand> (s, std::vector<TempoChange> {}, "Delete Tempo Changes")));
    CHECK (s.tempoChanges.empty());
    REQUIRE (bus.undo());
    CHECK (s.tempoChanges == two);
    REQUIRE (bus.undo());
    CHECK (s == ProjectSettings {});
    REQUIRE (bus.redo());
    CHECK (s.tempoChanges == two);
}

TEST_CASE ("TempoMap converts beats and seconds across tempo changes", "[project][tempo]")
{
    // 120 BPM for 8 beats (4 s), then 60 BPM for 4 beats (4 s), then 240 BPM.
    const TempoMap map (120.0, { { 8.0, 60.0 }, { 12.0, 240.0 } });
    REQUIRE (map.getSegments().size() == 3);
    CHECK (map.beatsToSeconds (0.0) == 0.0);
    CHECK (map.beatsToSeconds (4.0) == 2.0);
    CHECK (map.beatsToSeconds (8.0) == 4.0);
    CHECK (map.beatsToSeconds (10.0) == 6.0);
    CHECK (map.beatsToSeconds (12.0) == 8.0);
    CHECK (map.beatsToSeconds (16.0) == 9.0);
    CHECK (map.secondsToBeats (2.0) == 4.0);
    CHECK (map.secondsToBeats (6.0) == 10.0);
    CHECK (map.secondsToBeats (9.0) == 16.0);
    CHECK (map.bpmAtBeat (7.9) == 120.0);
    CHECK (map.bpmAtBeat (8.0) == 60.0);
    CHECK (map.bpmAtBeat (100.0) == 240.0);
    for (double b : { 0.5, 7.99, 8.01, 11.5, 13.25, 100.0 })
        CHECK (std::abs (map.secondsToBeats (map.beatsToSeconds (b)) - b) < 1.0e-9);

    // In 6/8, six denominator-note beats span three quarter notes.
    const TempoMap eighths (120.0, { { 6.0, 60.0 } }, 8);
    CHECK (eighths.beatsToSeconds (6.0) == 1.5);
    CHECK (eighths.beatsToSeconds (8.0) == 2.5);
    CHECK (eighths.quarterNotesToSeconds (3.0) == 1.5);
    CHECK (eighths.quarterNotesToSeconds (4.0) == 2.5);
    CHECK (eighths.secondsToQuarterNotes (2.5) == 4.0);

    ProjectSettings s;
    s.tempoBpm = 100.0;
    CHECK (TempoMap (s).beatsToSeconds (100.0) == 60.0);

    // The Edit and ruler share Tracktion's 300 BPM playback ceiling.
    CHECK (TempoMap (400.0, {}).beatsToSeconds (4.0) == 0.8);
}
