// SPDX-License-Identifier: AGPL-3.0-only
// M2a engine tests: adding and deleting tracks, mute and solo, and that undo
// and redo keep track and clip ids stable (so later commands still apply).

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/TrackCommands.h"
#include "EngineTestHost.h"
#include "EngineTestUtils.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace aurora;
using Catch::Approx;
using tests::TempFolder;
using tests::writeSineWav;
using Flag = engine::SetTrackFlagCommand::Flag;

namespace
{
    engine::EngineHost& getHost()   { return tests::getEngineHost(); }

    std::vector<engine::TrackId> trackIds (const engine::EditSession& s)
    {
        std::vector<engine::TrackId> ids;
        for (const auto& t : s.getAudioTracks())
            ids.push_back (t.trackId);
        return ids;
    }

    engine::AudioTrackInfo trackAt (const engine::EditSession& s, int index)
    {
        const auto tracks = s.getAudioTracks();
        REQUIRE (index < (int) tracks.size());
        return tracks[(size_t) index];
    }

    std::unique_ptr<engine::SetTrackFlagCommand> flag (engine::EditSession& s, engine::TrackId id, Flag f, bool on)
    {
        return std::make_unique<engine::SetTrackFlagCommand> (s, id, f, on);
    }
}

TEST_CASE ("Add Track adds an empty, numbered track; undo and redo keep its id", "[engine][tracks][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;

    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    REQUIRE (session.getNumAudioTracks() == 2);
    CHECK (trackAt (session, 0).name == "Track 1");
    CHECK (trackAt (session, 1).name == "Track 2");
    CHECK_FALSE (trackAt (session, 0).muted);
    CHECK_FALSE (trackAt (session, 0).solo);
    CHECK (bus.getUndoDescription() == "Add Track");

    const auto before = trackIds (session);
    REQUIRE (bus.undo().wasOk());
    CHECK (session.getNumAudioTracks() == 1);
    REQUIRE (bus.redo().wasOk());
    CHECK (trackIds (session) == before);

    // Insert at the top.
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session, 0)).wasOk());
    const auto ids = trackIds (session);
    REQUIRE (ids.size() == 3);
    CHECK (ids[1] == before[0]);
    CHECK (ids[2] == before[1]);
    CHECK (trackAt (session, 0).name == "Track 1");   // names follow the position
}

TEST_CASE ("Delete Track removes it with its clips; undo puts it back in place", "[engine][tracks][commands]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("kick.wav"), 1.0);

    engine::EditSession session (getHost());
    commands::CommandBus bus;

    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav, 1.0)).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());

    const auto ids = trackIds (session);
    REQUIRE (ids.size() == 3);
    const auto clipBefore = session.getAudioClips().at (0);
    REQUIRE (clipBefore.trackId == ids[1]);

    REQUIRE (bus.execute (flag (session, ids[1], Flag::mute, true)).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::DeleteTrackCommand> (session, ids[1])).wasOk());
    CHECK (bus.getUndoDescription() == "Delete Track \"Track 2\"");
    CHECK (session.getNumAudioTracks() == 2);
    CHECK (session.getAudioClips().empty());
    CHECK (session.getContentEndSeconds() == 0.0);

    REQUIRE (bus.undo().wasOk());
    CHECK (trackIds (session) == ids);                 // same place, same id
    CHECK (trackAt (session, 1).muted);                // with its mute
    const auto clips = session.getAudioClips();
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].clipId == clipBefore.clipId);      // with its clip
    CHECK (clips[0].startSeconds == Approx (1.0));
    CHECK (clips[0].trackIndex == 1);
    CHECK (session.measureOutputPeak (1.0, 2.0) < 0.001f);   // still muted

    REQUIRE (bus.redo().wasOk());
    CHECK (session.getNumAudioTracks() == 2);

    // A track that no longer exists cannot be deleted (validation, nothing changes).
    CHECK (bus.execute (std::make_unique<engine::DeleteTrackCommand> (session, ids[1])).failed());
    CHECK (bus.execute (std::make_unique<engine::DeleteTrackCommand> (session, 0)).failed());
    CHECK (session.getNumAudioTracks() == 2);
}

TEST_CASE ("Mute silences a track; undo brings the sound back", "[engine][tracks][commands][render]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("sine.wav"), 1.0);

    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto id = trackAt (session, 0).trackId;

    CHECK (session.measureOutputPeak (0.0, 1.0) > 0.3f);

    REQUIRE (bus.execute (flag (session, id, Flag::mute, true)).wasOk());
    CHECK (bus.getUndoDescription() == "Mute \"Track 1\"");
    CHECK (trackAt (session, 0).muted);
    CHECK (session.measureOutputPeak (0.0, 1.0) < 0.001f);

    REQUIRE (bus.undo().wasOk());
    CHECK_FALSE (trackAt (session, 0).muted);
    CHECK (session.measureOutputPeak (0.0, 1.0) > 0.3f);

    CHECK (bus.execute (flag (session, 12345, Flag::mute, true)).failed());
}

TEST_CASE ("Solo plays only the soloed tracks", "[engine][tracks][commands][render]")
{
    TempFolder temp;
    const auto loud = writeSineWav (temp.folder.getChildFile ("loud.wav"), 1.0, 0.5f);
    const auto quiet = writeSineWav (temp.folder.getChildFile ("quiet.wav"), 1.0, 0.1f);

    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, loud)).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, quiet)).wasOk());
    const auto ids = trackIds (session);

    const auto both = session.measureOutputPeak (0.0, 1.0);
    CHECK (both > 0.4f);

    REQUIRE (bus.execute (flag (session, ids[1], Flag::solo, true)).wasOk());   // only the quiet one
    CHECK (trackAt (session, 1).solo);
    CHECK_FALSE (trackAt (session, 0).solo);
    const auto quietOnly = session.measureOutputPeak (0.0, 1.0);
    CHECK (quietOnly > 0.05f);
    CHECK (quietOnly < 0.2f);

    REQUIRE (bus.execute (flag (session, ids[0], Flag::solo, true)).wasOk());   // both soloed: both play
    CHECK (session.measureOutputPeak (0.0, 1.0) == Approx (both).margin (0.02));

    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    CHECK (session.measureOutputPeak (0.0, 1.0) == Approx (both).margin (0.02));
    CHECK_FALSE (trackAt (session, 1).solo);
}

TEST_CASE ("Record arm is an undoable track state", "[engine][tracks][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    const auto id = trackAt (session, 0).trackId;

    REQUIRE (bus.execute (flag (session, id, Flag::recordArm, true)).wasOk());
    CHECK (trackAt (session, 0).recordArmed);
    CHECK (bus.getUndoDescription() == "Arm recording on \"Track 1\"");
    REQUIRE (bus.undo().wasOk());
    CHECK_FALSE (trackAt (session, 0).recordArmed);
    REQUIRE (bus.redo().wasOk());
    CHECK (trackAt (session, 0).recordArmed);
}

TEST_CASE ("Undo and redo of an import keep the ids later commands refer to", "[engine][tracks][commands]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("sine.wav"), 0.5);

    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = trackAt (session, 0).trackId;
    const auto clip = session.getAudioClips().at (0).clipId;
    REQUIRE (bus.execute (flag (session, track, Flag::mute, true)).wasOk());

    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    CHECK (session.getNumAudioTracks() == 0);

    REQUIRE (bus.redo().wasOk());
    REQUIRE (bus.redo().wasOk());   // the mute refers to the track id: it must still exist
    CHECK (trackAt (session, 0).trackId == track);
    CHECK (trackAt (session, 0).muted);
    CHECK (session.getAudioClips().at (0).clipId == clip);
}

TEST_CASE ("A clip snapshot puts the clip back with the same id", "[engine][tracks]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("sine.wav"), 0.5);

    engine::EditSession session (getHost());
    engine::ClipId id = 0;
    REQUIRE (session.insertAudioClip (wav, 2.0, id).wasOk());

    const auto snapshot = session.snapshotClip (id);
    REQUIRE_FALSE (snapshot.isEmpty());
    CHECK (session.snapshotClip (999999).isEmpty());

    REQUIRE (session.removeClip (id));
    CHECK (session.getNumAudioTracks() == 1);   // the track stays
    CHECK (session.getAudioClips().empty());
    CHECK_FALSE (session.removeClip (id));

    REQUIRE (session.restoreClip (snapshot).wasOk());
    REQUIRE (session.restoreClip (snapshot).wasOk());   // replaces, never duplicates
    const auto clips = session.getAudioClips();
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].clipId == id);
    CHECK (clips[0].startSeconds == Approx (2.0));

    // Without its track the clip cannot come back.
    REQUIRE (session.removeTrack (clips[0].trackId));
    CHECK (session.restoreClip (snapshot).failed());
    CHECK (session.restoreTrack (snapshot).failed());   // a clip snapshot is not a track
}

TEST_CASE ("Mute and solo are saved with the project", "[engine][tracks][project]")
{
    TempFolder temp;
    const auto folder = temp.folder.getChildFile ("Song.aurora");

    {
        engine::EditSession session (getHost());
        commands::CommandBus bus;
        REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
        REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
        const auto ids = trackIds (session);
        REQUIRE (bus.execute (flag (session, ids[0], Flag::mute, true)).wasOk());
        REQUIRE (bus.execute (flag (session, ids[1], Flag::solo, true)).wasOk());
        REQUIRE (session.saveContent (tests::toPath (folder)).wasOk());
    }

    engine::EditSession reopened (getHost());
    REQUIRE (reopened.loadContent (tests::toPath (folder), 2).wasOk());
    REQUIRE (reopened.getNumAudioTracks() == 2);   // empty tracks are kept
    CHECK (trackAt (reopened, 0).muted);
    CHECK_FALSE (trackAt (reopened, 0).solo);
    CHECK (trackAt (reopened, 1).solo);
}
