// SPDX-License-Identifier: AGPL-3.0-only
// M4c engine tests: automation curves on track volume / pan and effect
// parameters: heard in the rendered sound, undoable, saved with the project.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/AutomationCommands.h"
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

    using Points = std::vector<engine::AutomationPoint>;

    core::Result automate (commands::CommandBus& bus, engine::EditSession& s, engine::TrackId track,
                           engine::EffectId effect, const std::string& id, Points points)
    {
        return bus.execute (std::make_unique<engine::SetAutomationCommand> (s, track, effect, id, std::move (points)));
    }
}

TEST_CASE ("Volume automation changes the rendered level over time; undo removes it", "[engine][automation]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 2.0, 0.5f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;

    const auto params = session.getAutomatableParameters (track);
    REQUIRE (params.size() == 2);
    CHECK (params[0].id == "volume");
    CHECK (params[1].id == "pan");

    const auto full = session.measureOutputPeak (1.2, 1.8);
    REQUIRE (full > 0.4f);

    // Full level for the first second, then silent (-60 dB) from 1.1 s on.
    const Points curve { { 0.0, 0.0f }, { 1.0, 0.0f }, { 1.1, -60.0f } };
    REQUIRE (automate (bus, session, track, 0, "volume", curve).wasOk());
    CHECK (session.getAutomation (track, 0, "volume") == curve);
    CHECK (session.measureOutputPeak (0.2, 0.8) == Approx (full).margin (0.02f));
    CHECK (session.measureOutputPeak (1.2, 1.8) < 0.002f);

    REQUIRE (bus.undo().wasOk());
    CHECK (session.getAutomation (track, 0, "volume").empty());
    CHECK (session.measureOutputPeak (1.2, 1.8) == Approx (full).margin (0.02f));
    REQUIRE (bus.redo().wasOk());
    CHECK (session.getAutomation (track, 0, "volume") == curve);

    // Refused: out of order, negative time, out of range, unknown parameter.
    CHECK (automate (bus, session, track, 0, "volume", { { 1.0, 0.0f }, { 0.5, 0.0f } }).failed());
    CHECK (automate (bus, session, track, 0, "volume", { { -1.0, 0.0f } }).failed());
    CHECK (automate (bus, session, track, 0, "volume", { { 0.0, 10.0f } }).failed());
    CHECK (automate (bus, session, track, 0, "nothing", { { 0.0, 0.0f } }).failed());
    CHECK (automate (bus, session, 999, 0, "volume", { { 0.0, 0.0f } }).failed());
    CHECK (session.getAutomation (track, 0, "volume") == curve);

    // Clearing the curve: the fader level again.
    REQUIRE (automate (bus, session, track, 0, "volume", {}).wasOk());
    CHECK (session.measureOutputPeak (1.2, 1.8) == Approx (full).margin (0.02f));
}

TEST_CASE ("Pan and effect parameters follow their automation", "[engine][automation]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 2.0, 0.5f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;

    // Reverb as a gate: dry level automated from 1 (sound) to 0 (silence).
    auto add = std::make_unique<engine::AddEffectCommand> (session, track, engine::EffectKind::reverb);
    auto* addRaw = add.get();
    REQUIRE (bus.execute (std::move (add)).wasOk());
    const auto reverb = addRaw->getEffectId();
    REQUIRE (bus.execute (std::make_unique<engine::SetEffectParameterCommand> (session, track, reverb, "wet level", 0.0f)).wasOk());

    bool listed = false;
    for (const auto& p : session.getAutomatableParameters (track))
        listed = listed || (p.effectId == reverb && p.id == "dry level");
    CHECK (listed);

    REQUIRE (automate (bus, session, track, reverb, "dry level", { { 0.0, 1.0f }, { 1.0, 1.0f }, { 1.05, 0.0f } }).wasOk());
    CHECK (session.measureOutputPeak (0.2, 0.8) > 0.1f);
    CHECK (session.measureOutputPeak (1.2, 1.8) < 0.002f);

    // Removing the effect and undoing brings its automation back.
    REQUIRE (bus.execute (std::make_unique<engine::RemoveEffectCommand> (session, track, reverb)).wasOk());
    CHECK (session.getAutomation (track, reverb, "dry level").empty());
    REQUIRE (bus.undo().wasOk());
    CHECK (session.getAutomation (track, reverb, "dry level").size() == 3);
    CHECK (session.measureOutputPeak (1.2, 1.8) < 0.002f);

    // The delay length is not a parameter that can be automated.
    auto addDelay = std::make_unique<engine::AddEffectCommand> (session, track, engine::EffectKind::delay);
    auto* delayRaw = addDelay.get();
    REQUIRE (bus.execute (std::move (addDelay)).wasOk());
    CHECK (automate (bus, session, track, delayRaw->getEffectId(), "length", { { 0.0, 300.0f } }).failed());
    for (const auto& p : session.getAutomatableParameters (track))
        CHECK_FALSE ((p.effectId == delayRaw->getEffectId() && p.id == "length"));
}

TEST_CASE ("Automation is saved with the project and comes back with a deleted track", "[engine][automation][project]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.5f);
    const auto folder = temp.folder.getChildFile ("Auto.aurora");
    engine::EditSession session (getHost());
    project::ProjectDocument document;
    document.setContent (&session);
    REQUIRE (document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;

    const Points volume { { 0.0, -6.0f }, { 0.5, -20.0f } };
    const Points pan { { 0.25, -1.0f }, { 0.75, 1.0f } };
    REQUIRE (document.execute (std::make_unique<engine::SetAutomationCommand> (session, track, 0, "volume", volume)).wasOk());
    REQUIRE (document.execute (std::make_unique<engine::SetAutomationCommand> (session, track, 0, "pan", pan)).wasOk());
    REQUIRE (document.saveAs (tests::toPath (folder)).wasOk());

    document.createNew();
    REQUIRE (document.open (tests::toPath (folder)).wasOk());
    const auto reopened = session.getAudioTracks().at (0).trackId;
    const auto v = session.getAutomation (reopened, 0, "volume");
    REQUIRE (v.size() == 2);
    CHECK (v[0].value == Approx (-6.0f).margin (0.01f));
    CHECK (v[1].value == Approx (-20.0f).margin (0.01f));
    CHECK (session.getAutomation (reopened, 0, "pan") == pan);

    REQUIRE (document.execute (std::make_unique<engine::DeleteTrackCommand> (session, reopened)).wasOk());
    REQUIRE (document.getCommandBus().undo().wasOk());
    CHECK (session.getAutomation (reopened, 0, "pan") == pan);
    document.setContent (nullptr);
}
