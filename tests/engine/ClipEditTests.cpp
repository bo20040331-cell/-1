// SPDX-License-Identifier: AGPL-3.0-only
// M2b engine tests: moving, trimming, splitting and deleting clips, and
// importing onto an existing track. Where the sound matters, the Edit is
// rendered offline to check that the audio really moved or disappeared.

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

namespace
{
    engine::EngineHost& getHost()   { return tests::getEngineHost(); }

    engine::AudioClipInfo onlyClip (const engine::EditSession& s)
    {
        const auto clips = s.getAudioClips();
        REQUIRE (clips.size() == 1);
        return clips[0];
    }

    bool sounds (engine::EditSession& s, double from, double to)   { return s.measureOutputPeak (from, to) > 0.2f; }
    bool silent (engine::EditSession& s, double from, double to)   { return s.measureOutputPeak (from, to) < 0.001f; }

    /** One 2 s sine clip at 0 on a new track. */
    struct OneClip
    {
        TempFolder temp;
        juce::File wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 2.0);
        engine::EditSession session { getHost() };
        commands::CommandBus bus;
        engine::ClipId clip = 0;
        engine::TrackId track = 0;

        OneClip()
        {
            REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
            clip = onlyClip (session).clipId;
            track = onlyClip (session).trackId;
        }
    };
}

TEST_CASE ("Move a clip in time: the sound moves; undo and redo", "[engine][clips][commands][render]")
{
    OneClip f;
    CHECK (onlyClip (f.session).sourceSeconds == Approx (2.0).margin (0.001));

    REQUIRE (f.bus.execute (std::make_unique<engine::MoveClipCommand> (f.session, f.clip, f.track, 3.0)).wasOk());
    CHECK (f.bus.getUndoDescription() == "Move Clip");
    CHECK (onlyClip (f.session).startSeconds == Approx (3.0));
    CHECK (onlyClip (f.session).lengthSeconds == Approx (2.0).margin (0.001));
    CHECK (silent (f.session, 0.0, 2.9));
    CHECK (sounds (f.session, 3.1, 4.9));

    REQUIRE (f.bus.undo().wasOk());
    CHECK (onlyClip (f.session).startSeconds == Approx (0.0));
    CHECK (onlyClip (f.session).clipId == f.clip);
    CHECK (sounds (f.session, 0.1, 1.9));

    REQUIRE (f.bus.redo().wasOk());
    CHECK (onlyClip (f.session).startSeconds == Approx (3.0));

    CHECK (f.bus.execute (std::make_unique<engine::MoveClipCommand> (f.session, f.clip, f.track, -1.0)).failed());
    CHECK (f.bus.execute (std::make_unique<engine::MoveClipCommand> (f.session, f.clip, 424242, 1.0)).failed());
    CHECK (f.bus.execute (std::make_unique<engine::MoveClipCommand> (f.session, 424242, f.track, 1.0)).failed());
    CHECK (onlyClip (f.session).startSeconds == Approx (3.0));
}

TEST_CASE ("Move a clip to another track; undo puts it back on its own track", "[engine][clips][commands]")
{
    OneClip f;
    auto add = std::make_unique<engine::AddTrackCommand> (f.session);
    auto* addRaw = add.get();
    REQUIRE (f.bus.execute (std::move (add)).wasOk());
    const auto other = addRaw->getTrackId();

    REQUIRE (f.bus.execute (std::make_unique<engine::MoveClipCommand> (f.session, f.clip, other, 1.0)).wasOk());
    CHECK (onlyClip (f.session).trackId == other);
    CHECK (onlyClip (f.session).trackIndex == 1);
    CHECK (f.session.getNumAudioTracks() == 2);   // the empty track stays

    // Muting the old track does not silence the moved clip.
    REQUIRE (f.bus.execute (std::make_unique<engine::SetTrackFlagCommand> (f.session, f.track, engine::SetTrackFlagCommand::Flag::mute, true)).wasOk());
    CHECK (sounds (f.session, 1.1, 2.9));
    REQUIRE (f.bus.undo().wasOk());

    REQUIRE (f.bus.undo().wasOk());
    CHECK (onlyClip (f.session).trackId == f.track);
    CHECK (onlyClip (f.session).startSeconds == Approx (0.0));
    CHECK (onlyClip (f.session).clipId == f.clip);
    CHECK (sounds (f.session, 0.1, 1.9));

    REQUIRE (f.bus.redo().wasOk());
    CHECK (onlyClip (f.session).trackId == other);
}

TEST_CASE ("Trim a clip's edges: the audio stays in place", "[engine][clips][commands][render]")
{
    OneClip f;

    // Cut 0.5 s off the start: the clip now starts at 0.5 and plays the file from 0.5.
    REQUIRE (f.bus.execute (std::make_unique<engine::TrimClipCommand> (f.session, f.clip, 0.5, 1.5)).wasOk());
    auto c = onlyClip (f.session);
    CHECK (c.startSeconds == Approx (0.5));
    CHECK (c.lengthSeconds == Approx (1.5));
    CHECK (c.offsetSeconds == Approx (0.5));
    CHECK (silent (f.session, 0.0, 0.45));
    CHECK (sounds (f.session, 0.55, 1.95));

    // Cut the end as well.
    REQUIRE (f.bus.execute (std::make_unique<engine::TrimClipCommand> (f.session, f.clip, 0.5, 1.0)).wasOk());
    CHECK (onlyClip (f.session).lengthSeconds == Approx (1.0));
    CHECK (silent (f.session, 1.55, 2.0));

    // Out of range: before the file starts, past its end, too short. Nothing changes.
    CHECK (f.bus.execute (std::make_unique<engine::TrimClipCommand> (f.session, f.clip, 0.2, 1.0)).wasOk());   // back into the file: fine
    CHECK (f.bus.execute (std::make_unique<engine::TrimClipCommand> (f.session, f.clip, 0.0, 0.5)).wasOk());
    CHECK (f.bus.execute (std::make_unique<engine::TrimClipCommand> (f.session, f.clip, 0.0, 2.5)).failed());   // longer than the file
    REQUIRE (f.bus.execute (std::make_unique<engine::MoveClipCommand> (f.session, f.clip, f.track, 1.0)).wasOk());
    CHECK (f.bus.execute (std::make_unique<engine::TrimClipCommand> (f.session, f.clip, 0.5, 1.0)).failed());  // before the file starts
    CHECK (f.bus.execute (std::make_unique<engine::TrimClipCommand> (f.session, f.clip, 1.0, 0.001)).failed()); // too short
    c = onlyClip (f.session);
    CHECK (c.startSeconds == Approx (1.0));
    CHECK (c.lengthSeconds == Approx (0.5));

    // Undo everything back to the untrimmed clip.
    while (f.bus.getNumUndoSteps() > 1)
        REQUIRE (f.bus.undo().wasOk());
    c = onlyClip (f.session);
    CHECK (c.startSeconds == Approx (0.0));
    CHECK (c.lengthSeconds == Approx (2.0).margin (0.001));
    CHECK (c.offsetSeconds == Approx (0.0));
}

TEST_CASE ("Split a clip; undo joins it; redo keeps the right part's id", "[engine][clips][commands][render]")
{
    OneClip f;

    auto split = std::make_unique<engine::SplitClipCommand> (f.session, f.clip, 0.8);
    auto* splitRaw = split.get();
    REQUIRE (f.bus.execute (std::move (split)).wasOk());
    const auto right = splitRaw->getRightClipId();
    CHECK (right != 0);
    CHECK (right != f.clip);

    auto clips = f.session.getAudioClips();
    REQUIRE (clips.size() == 2);
    const auto left = clips[0].clipId == f.clip ? clips[0] : clips[1];
    const auto rightInfo = clips[0].clipId == right ? clips[0] : clips[1];
    CHECK (left.startSeconds == Approx (0.0));
    CHECK (left.lengthSeconds == Approx (0.8));
    CHECK (rightInfo.startSeconds == Approx (0.8));
    CHECK (rightInfo.lengthSeconds == Approx (1.2).margin (0.001));
    CHECK (rightInfo.offsetSeconds == Approx (0.8));
    CHECK (sounds (f.session, 0.1, 1.9));   // nothing lost at the cut

    // The right part can be moved on its own.
    REQUIRE (f.bus.execute (std::make_unique<engine::MoveClipCommand> (f.session, right, f.track, 5.0)).wasOk());
    CHECK (silent (f.session, 0.85, 4.95));
    CHECK (sounds (f.session, 5.05, 6.1));

    REQUIRE (f.bus.undo().wasOk());   // move
    REQUIRE (f.bus.undo().wasOk());   // split
    CHECK (onlyClip (f.session).clipId == f.clip);
    CHECK (onlyClip (f.session).lengthSeconds == Approx (2.0).margin (0.001));

    REQUIRE (f.bus.redo().wasOk());   // split again: same right id ...
    REQUIRE (f.bus.redo().wasOk());   // ... so the move still applies
    CHECK (f.session.findAudioClip (right).has_value());
    CHECK (f.session.findAudioClip (right)->startSeconds == Approx (5.0));

    // Split points at or outside the clip's edges are refused.
    CHECK (f.bus.execute (std::make_unique<engine::SplitClipCommand> (f.session, f.clip, 0.0)).failed());
    CHECK (f.bus.execute (std::make_unique<engine::SplitClipCommand> (f.session, f.clip, 0.8)).failed());
    CHECK (f.bus.execute (std::make_unique<engine::SplitClipCommand> (f.session, f.clip, 3.0)).failed());
}

TEST_CASE ("Delete a clip; the track stays; undo brings the same clip back", "[engine][clips][commands]")
{
    OneClip f;
    REQUIRE (f.bus.execute (std::make_unique<engine::DeleteClipCommand> (f.session, f.clip)).wasOk());
    CHECK (f.bus.getUndoDescription() == "Delete Clip \"tone\"");
    CHECK (f.session.getAudioClips().empty());
    CHECK (f.session.getNumAudioTracks() == 1);
    CHECK (silent (f.session, 0.0, 2.0));

    REQUIRE (f.bus.undo().wasOk());
    CHECK (onlyClip (f.session).clipId == f.clip);
    CHECK (sounds (f.session, 0.1, 1.9));

    CHECK (f.bus.execute (std::make_unique<engine::DeleteClipCommand> (f.session, 777777)).failed());
}

TEST_CASE ("Import onto an existing track; undo removes only the clip", "[engine][clips][commands]")
{
    OneClip f;
    const auto second = writeSineWav (f.temp.folder.getChildFile ("second.wav"), 1.0);

    auto import = std::make_unique<engine::ImportAudioClipCommand> (f.session, second, 4.0, f.track);
    auto* importRaw = import.get();
    REQUIRE (f.bus.execute (std::move (import)).wasOk());
    const auto newClip = importRaw->getClipId();

    CHECK (f.session.getNumAudioTracks() == 1);
    const auto added = f.session.findAudioClip (newClip);
    REQUIRE (added.has_value());
    CHECK (added->trackId == f.track);
    CHECK (added->startSeconds == Approx (4.0));

    REQUIRE (f.bus.undo().wasOk());
    CHECK (f.session.getNumAudioTracks() == 1);
    CHECK (onlyClip (f.session).clipId == f.clip);

    REQUIRE (f.bus.redo().wasOk());
    CHECK (f.session.findAudioClip (newClip).has_value());

    CHECK (f.bus.execute (std::make_unique<engine::ImportAudioClipCommand> (f.session, second, 0.0, 999999)).failed());
}

TEST_CASE ("Split and trimmed clips are saved and opened with their offsets", "[engine][clips][project]")
{
    TempFolder temp;
    const auto folder = temp.folder.getChildFile ("Cut.aurora");
    {
        OneClip f;
        REQUIRE (f.bus.execute (std::make_unique<engine::SplitClipCommand> (f.session, f.clip, 1.0)).wasOk());
        REQUIRE (f.bus.execute (std::make_unique<engine::TrimClipCommand> (f.session, f.clip, 0.25, 0.75)).wasOk());
        REQUIRE (f.session.saveContent (tests::toPath (folder)).wasOk());
    }

    engine::EditSession reopened (getHost());
    REQUIRE (reopened.loadContent (tests::toPath (folder), 2).wasOk());
    auto clips = reopened.getAudioClips();
    REQUIRE (clips.size() == 2);
    std::sort (clips.begin(), clips.end(), [] (auto& a, auto& b) { return a.startSeconds < b.startSeconds; });
    CHECK (clips[0].startSeconds == Approx (0.25));
    CHECK (clips[0].offsetSeconds == Approx (0.25));
    CHECK (clips[0].lengthSeconds == Approx (0.75));
    CHECK (clips[1].startSeconds == Approx (1.0));
    CHECK (clips[1].offsetSeconds == Approx (1.0));
    CHECK (silent (reopened, 0.0, 0.2));
    CHECK (sounds (reopened, 0.3, 1.9));
}

TEST_CASE ("Putting a moved clip back onto a full track fails and changes nothing", "[engine][clips]")
{
    OneClip f;
    engine::TrackId other = 0;
    REQUIRE (f.session.insertAudioTrack (1, other).wasOk());

    const auto before = f.session.snapshotClip (f.clip);
    REQUIRE (f.session.moveClip (f.clip, other, 1.0).wasOk());

    // Fill the clip's old track up to Tracktion's limit of clips per track.
    const auto shortWav = writeSineWav (f.temp.folder.getChildFile ("blip.wav"), 0.02);
    for (int i = 0;; ++i)
    {
        engine::ClipId id = 0;
        if (f.session.insertAudioClipOnTrack (shortWav, f.track, i * 0.05, id).failed())
            break;
        REQUIRE (i < 5000);
    }

    CHECK (f.session.restoreClip (before).failed());
    const auto clip = f.session.findAudioClip (f.clip);
    REQUIRE (clip.has_value());   // still in the Edit ...
    CHECK (clip->trackId == other);   // ... on the track it was moved to, unchanged
    CHECK (clip->startSeconds == Approx (1.0));
}

TEST_CASE ("A batch of imports in one transaction is undone completely when one file fails", "[engine][clips][commands]")
{
    // What AppController::importFiles does for dropped files.
    OneClip f;
    const auto good = writeSineWav (f.temp.folder.getChildFile ("good.wav"), 0.5);
    const auto bad = f.temp.folder.getChildFile ("not-audio.wav");
    REQUIRE (bad.replaceWithText ("this is not audio"));

    for (const engine::TrackId target : { f.track, engine::TrackId (0) })
    {
        const auto steps = f.bus.getNumUndoSteps();
        REQUIRE (f.bus.beginTransaction ("Import Audio").wasOk());
        REQUIRE (f.bus.execute (std::make_unique<engine::ImportAudioClipCommand> (f.session, good, 3.0, target)).wasOk());
        CHECK (f.session.getAudioClips().size() == 2);   // the first file is in ...
        CHECK (f.bus.execute (std::make_unique<engine::ImportAudioClipCommand> (f.session, bad, 4.0, target)).failed());

        CHECK_FALSE (f.bus.isInTransaction());           // ... the failure rolled the whole batch back
        CHECK (f.bus.getNumUndoSteps() == steps);
        CHECK (onlyClip (f.session).clipId == f.clip);
        CHECK (f.session.getNumAudioTracks() == 1);
        CHECK (silent (f.session, 3.0, 3.5));
    }
}

TEST_CASE ("Copying an audio clip keeps its source range and is undoable", "[engine][clips][commands][render]")
{
    OneClip f;
    REQUIRE (f.bus.execute (std::make_unique<engine::TrimClipCommand> (f.session, f.clip, 0.25, 1.25)).wasOk());
    const auto original = onlyClip (f.session);
    const auto snapshot = f.session.snapshotClip (f.clip);
    const auto steps = f.bus.getNumUndoSteps();

    auto duplicate = std::make_unique<engine::DuplicateClipCommand> (f.session, snapshot, f.track, 3.0, "Paste Clip");
    auto* raw = duplicate.get();
    REQUIRE (f.bus.execute (std::move (duplicate)).wasOk());
    const auto copyId = raw->getCreatedClipId();
    REQUIRE (copyId != 0);
    const auto copy = f.session.findAudioClip (copyId);
    REQUIRE (copy);
    CHECK (f.bus.getNumUndoSteps() == steps + 1);
    CHECK (copy->trackId == original.trackId);
    CHECK (copy->startSeconds == Approx (3.0));
    CHECK (copy->lengthSeconds == Approx (original.lengthSeconds));
    CHECK (copy->offsetSeconds == Approx (original.offsetSeconds));
    CHECK (copy->sourceFileUtf8 == original.sourceFileUtf8);
    CHECK (f.session.measureOutputPeak (0.35, 1.2) == Approx (f.session.measureOutputPeak (3.1, 3.95)).margin (0.01));

    auto instrument = std::make_unique<engine::AddTrackCommand> (f.session, -1, engine::TrackKind::instrument);
    auto* instrumentRaw = instrument.get();
    REQUIRE (f.bus.execute (std::move (instrument)).wasOk());
    const auto beforeInvalid = f.bus.getNumUndoSteps();
    CHECK (f.bus.execute (std::make_unique<engine::DuplicateClipCommand> (f.session, snapshot,
                                                                         instrumentRaw->getTrackId(), 6.0)).failed());
    CHECK (f.bus.getNumUndoSteps() == beforeInvalid);
    CHECK (f.session.getAudioClips().size() == 2);

    REQUIRE (f.bus.undo().wasOk());   // remove the instrument track
    REQUIRE (f.bus.undo().wasOk());   // undo the copy
    CHECK_FALSE (f.session.findAudioClip (copyId).has_value());
    REQUIRE (f.bus.redo().wasOk());
    CHECK (f.session.findAudioClip (copyId)->startSeconds == Approx (3.0));
}

TEST_CASE ("Moving and deleting several clips in transactions takes one undo step", "[engine][clips][commands]")
{
    OneClip f;
    const auto secondWav = writeSineWav (f.temp.folder.getChildFile ("second.wav"), 1.0);
    auto import = std::make_unique<engine::ImportAudioClipCommand> (f.session, secondWav, 4.0, f.track);
    auto* importRaw = import.get();
    REQUIRE (f.bus.execute (std::move (import)).wasOk());
    const auto second = importRaw->getClipId();
    const auto steps = f.bus.getNumUndoSteps();

    REQUIRE (f.bus.beginTransaction ("Move Clips").wasOk());
    REQUIRE (f.bus.execute (std::make_unique<engine::MoveClipCommand> (f.session, f.clip, f.track, 2.0)).wasOk());
    REQUIRE (f.bus.execute (std::make_unique<engine::MoveClipCommand> (f.session, second, f.track, 7.0)).wasOk());
    REQUIRE (f.bus.commitTransaction().wasOk());
    CHECK (f.bus.getNumUndoSteps() == steps + 1);
    REQUIRE (f.bus.undo().wasOk());
    CHECK (f.session.findAudioClip (f.clip)->startSeconds == Approx (0.0));
    CHECK (f.session.findAudioClip (second)->startSeconds == Approx (4.0));

    REQUIRE (f.bus.beginTransaction ("Delete Clips").wasOk());
    REQUIRE (f.bus.execute (std::make_unique<engine::DeleteClipCommand> (f.session, f.clip)).wasOk());
    REQUIRE (f.bus.execute (std::make_unique<engine::DeleteClipCommand> (f.session, second)).wasOk());
    REQUIRE (f.bus.commitTransaction().wasOk());
    CHECK (f.session.getAudioClips().empty());
    REQUIRE (f.bus.undo().wasOk());
    CHECK (f.session.findAudioClip (f.clip)->startSeconds == Approx (0.0));
    CHECK (f.session.findAudioClip (second)->startSeconds == Approx (4.0));
}

