// SPDX-License-Identifier: AGPL-3.0-only
// M4e engine tests: buses. Tracks send their sound to a bus; the bus's fader,
// mute and effects act on the sum, heard in the rendered sound. Loops are
// refused; deleting a bus and undoing keeps the routing; saved with the project.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/MixerCommands.h"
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

    template <typename Doc>
    engine::TrackId addBus (Doc& bus, engine::EditSession& s)
    {
        auto command = std::make_unique<engine::AddTrackCommand> (s, -1, engine::TrackKind::bus);
        auto* raw = command.get();
        REQUIRE (bus.execute (std::move (command)).wasOk());
        return raw->getTrackId();
    }

    template <typename Doc>
    core::Result route (Doc& bus, engine::EditSession& s, engine::TrackId track, engine::TrackId destination)
    {
        return bus.execute (std::make_unique<engine::SetTrackOutputCommand> (s, track, destination));
    }

    const engine::AudioTrackInfo& info (const std::vector<engine::AudioTrackInfo>& all, engine::TrackId id)
    {
        for (const auto& t : all)
            if (t.trackId == id)
                return t;
        FAIL ("no such track");
        return all.front();
    }
}

TEST_CASE ("Tracks sent to a bus are heard through the bus's fader and mute", "[engine][bus][render]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.25f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto a = session.getAudioTracks()[0].trackId;
    const auto b = session.getAudioTracks()[1].trackId;
    const auto both = session.measureOutputPeak (0.1, 0.9);
    REQUIRE (both == Approx (0.5f).margin (0.03f));   // the two tones add up

    auto addCommand = std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::bus);
    CHECK (addCommand->getName() == "add_bus");
    auto* raw = addCommand.get();
    REQUIRE (bus.execute (std::move (addCommand)).wasOk());
    const auto busId = raw->getTrackId();
    const auto tracks = session.getAudioTracks();
    CHECK (info (tracks, busId).bus);
    CHECK (info (tracks, busId).name == "Bus 1");
    CHECK_FALSE (info (tracks, busId).instrument);
    CHECK (session.isBusTrack (busId));
    CHECK_FALSE (session.isBusTrack (a));
    CHECK (info (tracks, a).output == 0);

    // Both tracks into the bus: the same sound, now through the bus.
    REQUIRE (route (bus, session, a, busId).wasOk());
    REQUIRE (route (bus, session, b, busId).wasOk());
    CHECK (session.getTrackOutput (a) == busId);
    CHECK (info (session.getAudioTracks(), b).output == busId);
    CHECK (session.getTracksRoutedTo (busId) == std::vector { a, b });
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (both).margin (0.03f));

    // The bus fader at -6 dB halves the sum; muting the bus silences both tracks.
    REQUIRE (bus.execute (std::make_unique<engine::SetTrackVolumeCommand> (session, busId, -6.0f)).wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (both * 0.5f).margin (0.03f));
    REQUIRE (bus.execute (std::make_unique<engine::SetTrackFlagCommand> (session, busId, engine::SetTrackFlagCommand::Flag::mute, true)).wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) < 0.001f);

    // One track back to the master: only that one is heard (the bus is muted).
    REQUIRE (route (bus, session, a, 0).wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.25f).margin (0.03f));

    // Soloing a track that goes into the (unmuted) bus still lets it be heard through the bus.
    REQUIRE (bus.undo().wasOk());   // a back into the bus
    REQUIRE (bus.undo().wasOk());   // bus unmuted
    REQUIRE (bus.execute (std::make_unique<engine::SetTrackFlagCommand> (session, b, engine::SetTrackFlagCommand::Flag::solo, true)).wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.25f * 0.5f).margin (0.03f));
    REQUIRE (bus.undo().wasOk());

    // Soloing the bus itself: everything going into it is heard, a track on the master is not.
    REQUIRE (route (bus, session, b, 0).wasOk());   // b now bypasses the bus
    REQUIRE (bus.execute (std::make_unique<engine::SetTrackFlagCommand> (session, busId, engine::SetTrackFlagCommand::Flag::solo, true)).wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.25f * 0.5f).margin (0.03f));   // only a, through the -6 dB bus
    REQUIRE (bus.undo().wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.25f * 0.5f + 0.25f).margin (0.03f));
    REQUIRE (bus.undo().wasOk());   // b back into the bus

    // Undo everything back to two tracks on the master.
    REQUIRE (bus.undo().wasOk());   // volume
    REQUIRE (bus.undo().wasOk());   // b
    REQUIRE (bus.undo().wasOk());   // a
    CHECK (session.getTrackOutput (a) == 0);
    CHECK (session.getTrackOutput (b) == 0);
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (both).margin (0.03f));
    REQUIRE (bus.redo().wasOk());
    CHECK (session.getTrackOutput (a) == busId);
}

TEST_CASE ("Routing refuses loops and non-buses; buses take no clips", "[engine][bus][commands]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.25f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;
    const auto bus1 = addBus (bus, session);
    const auto bus2 = addBus (bus, session);
    CHECK (info (session.getAudioTracks(), bus2).name == "Bus 2");

    CHECK (route (bus, session, bus1, bus1).failed());       // into itself
    REQUIRE (route (bus, session, bus1, bus2).wasOk());      // bus into bus is fine
    CHECK (route (bus, session, bus2, bus1).failed());       // but not back again
    REQUIRE (route (bus, session, track, bus1).wasOk());
    CHECK (route (bus, session, bus2, bus1).failed());       // still a loop
    CHECK (route (bus, session, bus1, track).failed());      // a normal track is not a destination
    CHECK (route (bus, session, track, 999).failed());
    CHECK (route (bus, session, 999, bus1).failed());
    CHECK (session.getTrackOutput (bus2) == 0);
    CHECK (session.getTrackOutput (bus1) == bus2);

    // A longer chain: Bus 1 -> Bus 2 -> Bus 3; Bus 3 back into Bus 1 (or Bus 2) is a loop.
    const auto bus3chain = addBus (bus, session);
    REQUIRE (route (bus, session, bus2, bus3chain).wasOk());
    CHECK (route (bus, session, bus3chain, bus1).failed());
    CHECK (route (bus, session, bus3chain, bus2).failed());
    CHECK (session.getTrackOutput (bus3chain) == 0);
    REQUIRE (bus.undo().wasOk());                              // Bus 2 back to the master
    REQUIRE (bus.undo().wasOk());                              // Bus 3 gone
    CHECK (session.getTrackOutput (bus2) == 0);

    // Track -> Bus 1 -> Bus 2 -> master: heard.
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.25f).margin (0.03f));

    // No clips on a bus: not dropped there, not moved there.
    const auto steps = bus.getNumUndoSteps();
    CHECK (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav, 0.0, bus1)).failed());
    const auto clip = session.getAudioClips().at (0).clipId;
    CHECK (bus.execute (std::make_unique<engine::MoveClipCommand> (session, clip, bus1, 0.0)).failed());
    CHECK (bus.getNumUndoSteps() == steps);
    CHECK (session.getAudioClips().size() == 1);

    // Names: after Bus 1 is deleted, a new bus takes the free name, not a second "Bus 2".
    REQUIRE (route (bus, session, track, 0).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::DeleteTrackCommand> (session, bus1)).wasOk());
    const auto bus3 = addBus (bus, session);
    CHECK (info (session.getAudioTracks(), bus3).name == "Bus 1");
}

TEST_CASE ("Deleting a bus sends its tracks to the master; undo and saving keep the routing", "[engine][bus][project]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.25f);
    const auto folder = temp.folder.getChildFile ("Bus.aurora");
    engine::EditSession session (getHost());
    project::ProjectDocument document;
    document.setContent (&session);
    REQUIRE (document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;
    const auto busId = addBus (document, session);
    REQUIRE (route (document, session, track, busId).wasOk());
    REQUIRE (document.execute (std::make_unique<engine::SetTrackVolumeCommand> (session, busId, -6.0f)).wasOk());
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.125f).margin (0.02f));

    // Delete the bus: the track goes to the master and is heard at full level.
    REQUIRE (document.execute (std::make_unique<engine::DeleteTrackCommand> (session, busId)).wasOk());
    CHECK (session.getTrackOutput (track) == 0);
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.25f).margin (0.02f));

    // Undo: the bus is back with its fader, and the track goes into it again.
    REQUIRE (document.getCommandBus().undo().wasOk());
    CHECK (session.isBusTrack (busId));
    CHECK (session.getTrackOutput (track) == busId);
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.125f).margin (0.02f));

    // Saved and opened again: still a bus, still routed.
    REQUIRE (document.saveAs (tests::toPath (folder)).wasOk());
    document.createNew();
    REQUIRE (document.open (tests::toPath (folder)).wasOk());
    const auto tracks = session.getAudioTracks();
    REQUIRE (tracks.size() == 2);
    CHECK_FALSE (tracks[0].bus);
    CHECK (tracks[1].bus);
    CHECK (tracks[0].output == tracks[1].trackId);
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.125f).margin (0.02f));

    // Deleting the routed track and undoing brings it back into the bus.
    REQUIRE (document.execute (std::make_unique<engine::DeleteTrackCommand> (session, tracks[0].trackId)).wasOk());
    REQUIRE (document.getCommandBus().undo().wasOk());
    CHECK (session.getTrackOutput (tracks[0].trackId) == tracks[1].trackId);

    // Tracktion stores the destination by track number: a new track above the
    // bus shifts the numbers, and saving and opening must still find the bus.
    REQUIRE (document.execute (std::make_unique<engine::AddTrackCommand> (session, 0)).wasOk());
    CHECK (session.getTrackOutput (tracks[0].trackId) == tracks[1].trackId);
    REQUIRE (document.save().wasOk());
    document.createNew();
    REQUIRE (document.open (tests::toPath (folder)).wasOk());
    const auto shifted = session.getAudioTracks();
    REQUIRE (shifted.size() == 3);
    CHECK (shifted[2].bus);
    CHECK (shifted[1].output == shifted[2].trackId);
    CHECK (shifted[0].output == 0);
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.125f).margin (0.02f));

    // Deleting a track above shifts the numbers the other way: still routed, before and after reopening.
    REQUIRE (document.execute (std::make_unique<engine::DeleteTrackCommand> (session, shifted[0].trackId)).wasOk());
    CHECK (session.getTrackOutput (shifted[1].trackId) == shifted[2].trackId);
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.125f).margin (0.02f));
    REQUIRE (document.save().wasOk());
    document.createNew();
    REQUIRE (document.open (tests::toPath (folder)).wasOk());
    const auto unshifted = session.getAudioTracks();
    REQUIRE (unshifted.size() == 2);
    CHECK_FALSE (unshifted[0].bus);
    CHECK (unshifted[1].bus);
    CHECK (unshifted[0].output == unshifted[1].trackId);
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (0.125f).margin (0.02f));
    document.setContent (nullptr);
}
