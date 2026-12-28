// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/AudioClipCommands.h"

#include <cmath>
#include <tuple>
#include <utility>

namespace aurora::engine
{

using core::Result;

namespace
{
    /** Clips are not edited while recording (as for tracks, see TrackCommands.h). */
    Result clipMustExist (const EditSession& session, ClipId id)
    {
        if (session.isRecording())
            return Result::fail ("Stop recording first");
        return session.findAudioClip (id) || session.findMidiClip (id) ? Result::ok()
                                                                        : Result::fail ("The clip no longer exists");
    }

    bool isValidTime (double t)    { return std::isfinite (t) && t >= 0.0; }
}

//==============================================================================
ImportAudioClipCommand::ImportAudioClipCommand (EditSession& s, juce::File f, double startSeconds, TrackId target)
    : session (s), file (std::move (f)), start (startSeconds), targetTrack (target)
{
}

std::string ImportAudioClipCommand::getDescription() const
{
    return "Import Audio \"" + file.getFileName().toStdString() + "\"";
}

Result ImportAudioClipCommand::validate() const
{
    // A recording's takes are imported only after it has stopped (AppController::finishRecording).
    if (session.isRecording())
        return Result::fail ("Stop recording first");

    if (auto r = session.checkAudioFile (session.resolveImportFile (file)); r.failed())
        return r;

    if (! isValidTime (start))
        return Result::fail ("Clip start must be zero or later");

    if (targetTrack != 0 && session.getTrackIndex (targetTrack) < 0)
        return Result::fail ("The track no longer exists");

    return Result::ok();
}

Result ImportAudioClipCommand::apply()
{
    // Redo: the same track and clip again. A Redo after the original was
    // deleted uses the copy a save made of it (the restore does that).
    if (! imported.isEmpty())
        return targetTrack != 0 ? session.restoreClip (imported) : session.restoreTrack (imported);

    const auto source = session.resolveImportFile (file);

    if (targetTrack != 0)
    {
        if (auto r = session.insertAudioClipOnTrack (source, targetTrack, start, clipId); r.failed())
            return r;

        trackId = targetTrack;
        imported = session.snapshotClip (clipId);
        return Result::ok();
    }

    if (auto r = session.insertAudioClip (source, start, clipId); r.failed())
        return r;

    const auto clip = session.findAudioClip (clipId);
    trackId = clip ? clip->trackId : 0;
    imported = session.snapshotTrack (trackId);
    return Result::ok();
}

void ImportAudioClipCommand::revert()
{
    if (targetTrack != 0)
        session.removeClip (clipId);
    else
        session.removeTrack (trackId);
}

//==============================================================================
MoveClipCommand::MoveClipCommand (EditSession& s, ClipId c, TrackId t, double newStartSeconds)
    : session (s), clipId (c), toTrack (t), newStart (newStartSeconds)
{
}

Result MoveClipCommand::validate() const
{
    if (auto r = clipMustExist (session, clipId); r.failed())
        return r;
    if (session.getTrackIndex (toTrack) < 0)
        return Result::fail ("The track no longer exists");
    if (session.findMidiClip (clipId) && ! session.isInstrumentTrack (toTrack))
        return Result::fail ("A MIDI clip can only go onto an instrument track");
    if (! isValidTime (newStart))
        return Result::fail ("Clip start must be zero or later");
    return Result::ok();
}

Result MoveClipCommand::apply()
{
    before = session.snapshotClip (clipId);
    return session.moveClip (clipId, toTrack, newStart);
}

void MoveClipCommand::revert()
{
    (void) session.restoreClip (before);
}

//==============================================================================
TrimClipCommand::TrimClipCommand (EditSession& s, ClipId c, double newStartSeconds, double newLengthSeconds)
    : session (s), clipId (c), newStart (newStartSeconds), newLength (newLengthSeconds)
{
}

Result TrimClipCommand::validate() const
{
    if (session.isRecording())
        return Result::fail ("Stop recording first");

    if (! isValidTime (newStart) || ! std::isfinite (newLength) || newLength < EditSession::minClipSeconds)
        return Result::fail ("A clip must start at zero or later and be at least 10 ms long");

    const auto clip = session.findAudioClip (clipId);
    if (! clip)
        return session.findMidiClip (clipId) ? Result::ok()   // MIDI: no source length (start limit checked by trimClip)
                                             : Result::fail ("The clip no longer exists");

    const auto offset = clip->offsetSeconds + (newStart - clip->startSeconds);
    if (offset < -1.0e-6 || offset + newLength > clip->sourceSeconds + 1.0e-6)
        return Result::fail ("A clip cannot be longer than its audio file");

    return Result::ok();
}

Result TrimClipCommand::apply()
{
    before = session.snapshotClip (clipId);
    return session.trimClip (clipId, newStart, newLength);
}

void TrimClipCommand::revert()
{
    (void) session.restoreClip (before);
}

//==============================================================================
SplitClipCommand::SplitClipCommand (EditSession& s, ClipId c, double atSeconds)
    : session (s), clipId (c), at (atSeconds)
{
}

Result SplitClipCommand::validate() const
{
    if (session.isRecording())
        return Result::fail ("Stop recording first");

    double start = 0.0, length = 0.0;
    if (const auto clip = session.findAudioClip (clipId))
        std::tie (start, length) = std::pair (clip->startSeconds, clip->lengthSeconds);
    else if (const auto midi = session.findMidiClip (clipId))
        std::tie (start, length) = std::pair (midi->startSeconds, midi->lengthSeconds);
    else
        return Result::fail ("The clip no longer exists");

    if (! std::isfinite (at)
         || at < start + EditSession::minClipSeconds
         || at > start + length - EditSession::minClipSeconds)
        return Result::fail ("The split point must be inside the clip");

    return Result::ok();
}

Result SplitClipCommand::apply()
{
    before = session.snapshotClip (clipId);

    if (! rightAfter.isEmpty())   // redo: the same two clips as the first time
    {
        if (auto r = session.restoreClip (leftAfter); r.failed())
            return r;
        if (auto r = session.restoreClip (rightAfter); r.failed())
        {
            (void) session.restoreClip (before);
            return r;
        }
        return Result::ok();
    }

    if (auto r = session.splitClip (clipId, at, rightClipId); r.failed())
        return r;

    leftAfter = session.snapshotClip (clipId);
    rightAfter = session.snapshotClip (rightClipId);
    return Result::ok();
}

void SplitClipCommand::revert()
{
    session.removeClip (rightClipId);
    (void) session.restoreClip (before);
}

//==============================================================================
DeleteClipCommand::DeleteClipCommand (EditSession& s, ClipId c)
    : session (s), clipId (c)
{
    if (const auto clip = s.findAudioClip (c))
        clipName = clip->name;
    else if (const auto midi = s.findMidiClip (c))
        clipName = midi->name;
}

std::string DeleteClipCommand::getDescription() const
{
    return clipName.empty() ? "Delete Clip" : "Delete Clip \"" + clipName + "\"";
}

Result DeleteClipCommand::validate() const
{
    return clipMustExist (session, clipId);
}

Result DeleteClipCommand::apply()
{
    deleted = session.snapshotClip (clipId);
    if (deleted.isEmpty() || ! session.removeClip (clipId))
        return Result::fail ("Could not delete the clip");
    return Result::ok();
}

void DeleteClipCommand::revert()
{
    (void) session.restoreClip (deleted);
}

//==============================================================================
DuplicateClipCommand::DuplicateClipCommand (EditSession& s, EditItemSnapshot original, TrackId track,
                                            double start, std::string why)
    : session (s), source (std::move (original)), targetTrack (track), startSeconds (start),
      description (std::move (why))
{
}

Result DuplicateClipCommand::validate() const
{
    if (! std::isfinite (startSeconds) || startSeconds < 0.0)
        return Result::fail ("Clip start must be zero or later");
    return session.checkCanDuplicateClip (source, targetTrack);
}

Result DuplicateClipCommand::apply()
{
    if (! created.isEmpty())
        return session.restoreClip (created);

    if (auto r = session.duplicateClip (source, targetTrack, startSeconds, createdClipId); r.failed())
        return r;

    created = session.snapshotClip (createdClipId);
    if (created.isEmpty())
    {
        session.removeClip (createdClipId);
        createdClipId = 0;
        return Result::fail ("Could not save the copied clip for undo");
    }
    return Result::ok();
}

void DuplicateClipCommand::revert()
{
    session.removeClip (createdClipId);
}

//==============================================================================
RepeatClipCommand::RepeatClipCommand (EditSession& s, ClipId clip, int count)
    : session (s), source (s.snapshotClip (clip)), times (count)
{
    if (const auto audio = s.findAudioClip (clip))
    {
        sourceTrack = audio->trackId;
        sourceStartSeconds = audio->startSeconds;
        sourceLengthSeconds = audio->lengthSeconds;
    }
    else if (const auto midi = s.findMidiClip (clip))
    {
        sourceIsMidi = true;
        sourceTrack = midi->trackId;
        sourceStartSeconds = midi->startSeconds;
        sourceLengthSeconds = midi->lengthSeconds;
        sourceStartBeat = midi->startBeat;
        sourceLengthBeats = midi->lengthBeats;
    }
}

Result RepeatClipCommand::validate() const
{
    if (times < 1 || times > 64)
        return Result::fail ("Repeat count must be between 1 and 64");
    if (source.isEmpty() || ! std::isfinite (sourceStartSeconds) || sourceStartSeconds < 0.0)
        return Result::fail ("The clip no longer exists");
    if (sourceIsMidi)
    {
        const auto endBeat = sourceStartBeat + sourceLengthBeats * (times + 1);
        if (! std::isfinite (sourceStartBeat) || sourceStartBeat < 0.0
             || ! std::isfinite (sourceLengthBeats) || sourceLengthBeats < EditSession::minMidiClipBeats
             || ! std::isfinite (endBeat) || ! std::isfinite (session.beatsToSeconds (endBeat)))
            return Result::fail ("The repeated clips would be too far along the timeline");
    }
    else if (! std::isfinite (sourceLengthSeconds) || sourceLengthSeconds < EditSession::minClipSeconds
             || ! std::isfinite (sourceStartSeconds + sourceLengthSeconds * (times + 1)))
    {
        return Result::fail ("The repeated clips would be too far along the timeline");
    }
    if (auto r = session.checkCanDuplicateClip (source, sourceTrack); r.failed())
        return r;
    return Result::ok();
}

Result RepeatClipCommand::apply()
{
    if (! created.empty())
    {
        std::size_t restored = 0;
        for (; restored < created.size(); ++restored)
            if (auto r = session.restoreClip (created[restored]); r.failed())
            {
                while (restored > 0)
                    session.removeClip (createdIds[--restored]);
                return r;
            }
        return Result::ok();
    }

    for (int i = 0; i < times; ++i)
    {
        ClipId id = 0;
        const auto start = sourceIsMidi ? session.beatsToSeconds (sourceStartBeat + sourceLengthBeats * (i + 1))
                                        : sourceStartSeconds + sourceLengthSeconds * (i + 1);
        if (auto r = session.duplicateClip (source, sourceTrack, start, id); r.failed())
        {
            for (auto it = createdIds.rbegin(); it != createdIds.rend(); ++it)
                session.removeClip (*it);
            created.clear();
            createdIds.clear();
            return r;
        }

        auto snapshot = session.snapshotClip (id);
        if (snapshot.isEmpty())
        {
            session.removeClip (id);
            for (auto it = createdIds.rbegin(); it != createdIds.rend(); ++it)
                session.removeClip (*it);
            created.clear();
            createdIds.clear();
            return Result::fail ("Could not save the repeated clip for undo");
        }
        createdIds.push_back (id);
        created.push_back (std::move (snapshot));
    }
    return Result::ok();
}

void RepeatClipCommand::revert()
{
    for (auto it = createdIds.rbegin(); it != createdIds.rend(); ++it)
        session.removeClip (*it);
}

} // namespace aurora::engine
