// SPDX-License-Identifier: AGPL-3.0-only
// M4d engine tests: VST3 plug-ins are found by a scan, load on a track as an
// insert effect, change the rendered sound, are undoable and are saved with
// the project, including when the plug-in is missing on the computer.
// Uses "AURORA Test Gain" (tests/plugins/TestGain), a real VST3 built with
// the tests: one Gain parameter, -24..+12 dB.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/EffectCommands.h"
#include "aurora/engine/TrackCommands.h"
#include "aurora/project/ProjectDocument.h"
#include "EngineTestHost.h"
#include "EngineTestUtils.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace aurora;
using Catch::Approx;
using tests::TempFolder;
using tests::writeSineWav;

namespace
{
    engine::EngineHost& getHost()   { return tests::getEngineHost(); }

    const juce::File testPlugin { AURORA_TEST_PLUGIN };

    /** A fresh copy of the test plug-in in its own folder, scanned. */
    std::string scanTestPluginCopy (const juce::File& folder)
    {
        const auto copy = folder.getChildFile (testPlugin.getFileName());
        REQUIRE (testPlugin.exists());
        REQUIRE ((testPlugin.isDirectory() ? testPlugin.copyDirectoryTo (copy) : testPlugin.copyFileTo (copy)));
        getHost().clearKnownPlugins();
        const auto result = getHost().scanForPlugins ({ folder });
        REQUIRE (result.numNew == 1);
        const auto known = getHost().getKnownPlugins();
        REQUIRE (known.size() == 1);
        return known[0].id;
    }

    const engine::EffectInfo& effect (const std::vector<engine::EffectInfo>& all, engine::EffectId id)
    {
        for (const auto& e : all)
            if (e.effectId == id)
                return e;
        FAIL ("no such effect");
        return all.front();
    }

    /** The plug-in's own Gain parameter (Tracktion adds wet/dry levels too). */
    engine::EffectParameterInfo gainParameter (const engine::EffectInfo& fx)
    {
        for (const auto& p : fx.parameters)
            if (juce::String (p.name).equalsIgnoreCase ("Gain"))
                return p;
        FAIL ("the plug-in has no Gain parameter");
        return {};
    }

    /** Gain in dB as the plug-in's normalised 0..1 value. */
    float normalisedGain (float db)   { return (db + 24.0f) / 36.0f; }
}

TEST_CASE ("A scan finds VST3 plug-ins and forgets removed ones", "[engine][plugins]")
{
    TempFolder temp;
    const auto folder = temp.folder.getChildFile ("Plugins");
    REQUIRE (folder.createDirectory());
    const auto id = scanTestPluginCopy (folder);

    const auto known = getHost().getKnownPlugins();
    CHECK (known[0].name == "AURORA Test Gain");
    CHECK (known[0].manufacturer == "AURORA");
    CHECK (known[0].format == "VST3");
    CHECK_FALSE (known[0].isInstrument);

    // Scanning again finds nothing new; an empty or missing folder is fine.
    CHECK (getHost().scanForPlugins ({ folder }).numNew == 0);
    CHECK (getHost().scanForPlugins ({ temp.folder.getChildFile ("Nothing") }).numPlugins == 1);

    // A scan can be cancelled.
    getHost().clearKnownPlugins();
    const auto cancelled = getHost().scanForPlugins ({ folder }, [] (float, const juce::String&) { return false; });
    CHECK (cancelled.cancelled);
    CHECK (getHost().getKnownPlugins().empty());

    // Uninstalled: the next scan drops it.
    CHECK (getHost().scanForPlugins ({ folder }).numPlugins == 1);
    REQUIRE (folder.getChildFile (testPlugin.getFileName()).deleteRecursively());
    CHECK (getHost().scanForPlugins ({ folder }).numPlugins == 0);
    getHost().clearKnownPlugins();
    (void) id;
}

TEST_CASE ("A plug-in effect changes the rendered sound and is undoable", "[engine][plugins][render]")
{
    TempFolder temp;
    const auto folder = temp.folder.getChildFile ("Plugins");
    REQUIRE (folder.createDirectory());
    const auto pluginId = scanTestPluginCopy (folder);

    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.5f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;
    const auto dryPeak = session.measureOutputPeak (0.1, 0.9);
    REQUIRE (dryPeak > 0.4f);

    // Unknown plug-ins are refused before anything changes.
    CHECK (bus.execute (std::make_unique<engine::AddEffectCommand> (session, track, std::string ("VST3-nothing-0-0"))).failed());
    CHECK (session.getTrackEffects (track).empty());

    auto command = std::make_unique<engine::AddEffectCommand> (session, track, pluginId);
    CHECK (command->getDescription() == "Add AURORA Test Gain");
    auto* raw = command.get();
    REQUIRE (bus.execute (std::move (command)).wasOk());
    const auto fxId = raw->getEffectId();

    auto fx = effect (session.getTrackEffects (track), fxId);
    CHECK (fx.kind == engine::EffectKind::external);
    CHECK (fx.name == "AURORA Test Gain");
    CHECK (fx.pluginId == pluginId);
    CHECK (fx.available);
    const auto gain = gainParameter (fx);
    CHECK (gain.value == Approx (normalisedGain (0.0f)).margin (0.01f));
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (dryPeak).margin (0.02f));

    // -6 dB in the plug-in: half the level.
    REQUIRE (bus.execute (std::make_unique<engine::SetEffectParameterCommand> (session, track, fxId, gain.id, normalisedGain (-6.0f))).wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (dryPeak * 0.5f).margin (0.02f));
    CHECK (juce::String (gainParameter (effect (session.getTrackEffects (track), fxId)).valueText).contains ("-6"));

    // Bypassed: the dry sound.
    REQUIRE (bus.execute (std::make_unique<engine::SetEffectEnabledCommand> (session, track, fxId, false)).wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (dryPeak).margin (0.02f));
    REQUIRE (bus.undo().wasOk());

    // Removed and put back: same id, same setting, same sound.
    REQUIRE (bus.execute (std::make_unique<engine::RemoveEffectCommand> (session, track, fxId)).wasOk());
    CHECK (session.getTrackEffects (track).empty());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (dryPeak).margin (0.02f));
    REQUIRE (bus.undo().wasOk());
    REQUIRE (session.getTrackEffects (track).size() == 1);
    CHECK (gainParameter (effect (session.getTrackEffects (track), fxId)).value == Approx (normalisedGain (-6.0f)).margin (0.01f));
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (dryPeak * 0.5f).margin (0.02f));

    // Undo the setting and the add; redo both: the same plug-in comes back.
    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    CHECK (session.getTrackEffects (track).empty());
    REQUIRE (bus.redo().wasOk());
    REQUIRE (bus.redo().wasOk());
    REQUIRE (session.getTrackEffects (track).size() == 1);
    CHECK (session.getTrackEffects (track)[0].effectId == fxId);
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (dryPeak * 0.5f).margin (0.02f));

    // Built-in effects have no plug-in window.
    CHECK (session.showEffectWindow (track, 12345).failed());
    getHost().clearKnownPlugins();
}

TEST_CASE ("Plug-in settings are saved with the project, also while the plug-in is missing", "[engine][plugins][project]")
{
    TempFolder temp;
    const auto folder = temp.folder.getChildFile ("Plugins");
    REQUIRE (folder.createDirectory());
    const auto pluginId = scanTestPluginCopy (folder);
    const auto projectFolder = temp.folder.getChildFile ("Gain.aurora");
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.5f);

    engine::EditSession session (getHost());
    project::ProjectDocument document;
    document.setContent (&session);
    REQUIRE (document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;
    const auto dryPeak = session.measureOutputPeak (0.1, 0.9);

    auto add = std::make_unique<engine::AddEffectCommand> (session, track, pluginId);
    auto* raw = add.get();
    REQUIRE (document.execute (std::move (add)).wasOk());
    const auto fxId = raw->getEffectId();
    const auto gainId = gainParameter (session.getTrackEffects (track)[0]).id;
    REQUIRE (document.execute (std::make_unique<engine::SetEffectParameterCommand> (session, track, fxId, gainId, normalisedGain (-12.0f))).wasOk());
    REQUIRE (document.saveAs (tests::toPath (projectFolder)).wasOk());

    // Reopened: the plug-in with its setting, heard in the sound (-12 dB = a quarter).
    document.createNew();
    REQUIRE (document.open (tests::toPath (projectFolder)).wasOk());
    auto reopenedTrack = session.getAudioTracks().at (0).trackId;
    REQUIRE (session.getTrackEffects (reopenedTrack).size() == 1);
    CHECK (session.getTrackEffects (reopenedTrack)[0].available);
    CHECK (gainParameter (session.getTrackEffects (reopenedTrack)[0]).value == Approx (normalisedGain (-12.0f)).margin (0.01f));
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (dryPeak * 0.25f).margin (0.02f));

    // On a computer without the plug-in: still listed, marked unavailable, the sound passes through.
    getHost().clearKnownPlugins();
    document.createNew();
    REQUIRE (document.open (tests::toPath (projectFolder)).wasOk());
    reopenedTrack = session.getAudioTracks().at (0).trackId;
    REQUIRE (session.getTrackEffects (reopenedTrack).size() == 1);
    const auto missing = session.getTrackEffects (reopenedTrack)[0];
    CHECK_FALSE (missing.available);
    CHECK (missing.name == "AURORA Test Gain");
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (dryPeak).margin (0.02f));
    CHECK (session.showEffectWindow (reopenedTrack, missing.effectId).failed());

    // Saving there keeps the plug-in's settings: back where it is installed, they return.
    REQUIRE (document.save().wasOk());
    REQUIRE (getHost().scanForPlugins ({ folder }).numPlugins == 1);
    document.createNew();
    REQUIRE (document.open (tests::toPath (projectFolder)).wasOk());
    reopenedTrack = session.getAudioTracks().at (0).trackId;
    REQUIRE (session.getTrackEffects (reopenedTrack).size() == 1);
    CHECK (session.getTrackEffects (reopenedTrack)[0].available);
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (dryPeak * 0.25f).margin (0.02f));

    document.setContent (nullptr);
    getHost().clearKnownPlugins();
}

TEST_CASE ("Changes made in a plug-in's own window become an undoable step", "[engine][plugins][render]")
{
    TempFolder temp;
    const auto folder = temp.folder.getChildFile ("Plugins");
    REQUIRE (folder.createDirectory());
    const auto pluginId = scanTestPluginCopy (folder);

    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.5f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;

    auto add = std::make_unique<engine::AddEffectCommand> (session, track, pluginId);
    auto* raw = add.get();
    REQUIRE (bus.execute (std::move (add)).wasOk());
    const auto fx = raw->getEffectId();
    const auto unityPeak = session.measureOutputPeak (0.1, 0.9);

    // The window turns the gain down: the plug-in changes, not AURORA's history.
    const auto before = session.getPluginState (track, fx);
    REQUIRE_FALSE (before.empty());
    const auto gainId = gainParameter (effect (session.getTrackEffects (track), fx)).id;
    REQUIRE (session.setEffectParameter (track, fx, gainId, normalisedGain (-12.0f)).wasOk());
    const auto quietPeak = session.measureOutputPeak (0.1, 0.9);   // (a VST3 takes the value while processing)
    REQUIRE (quietPeak < unityPeak * 0.5f);
    const auto after = session.getPluginState (track, fx);
    REQUIRE (after != before);

    // The app records it as one step.
    const auto steps = bus.getNumUndoSteps();
    REQUIRE (bus.execute (std::make_unique<engine::SetPluginStateCommand> (session, track, fx, before, after)).wasOk());
    CHECK (bus.getNumUndoSteps() == steps + 1);
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (quietPeak).margin (0.01f));

    // (Compared by the Gain value and the sound, not byte for byte: a VST3's saved
    // state also holds its editor's copy of the values, and the values follow once
    // the plug-in has processed.)
    const auto gainNow = [&] { return gainParameter (effect (session.getTrackEffects (track), fx)).value; };
    const auto unityGain = normalisedGain (0.0f);
    const auto quietGain = normalisedGain (-12.0f);

    REQUIRE (bus.undo().wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (unityPeak).margin (0.01f));
    CHECK (gainNow() == Approx (unityGain).margin (0.01f));
    REQUIRE (bus.redo().wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (quietPeak).margin (0.01f));

    // Undo both, then redo both: the plug-in comes back, then the window's change.
    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    CHECK (session.getTrackEffects (track).empty());
    REQUIRE (bus.redo().wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (unityPeak).margin (0.01f));
    REQUIRE (bus.redo().wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (quietPeak).margin (0.01f));
    CHECK (gainNow() == Approx (quietGain).margin (0.01f));

    // Nothing to record without a real plug-in.
    CHECK (bus.execute (std::make_unique<engine::SetPluginStateCommand> (session, track, 999, before, after)).failed());
    CHECK (bus.execute (std::make_unique<engine::SetPluginStateCommand> (session, track, fx, std::string(), after)).failed());
    getHost().clearKnownPlugins();
}
