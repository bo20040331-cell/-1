// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"
#include "aurora/engine/EditSession.h"

#include <vector>

namespace aurora::engine
{

/** Imports an audio file as a clip. Command name: "import_audio".

    Without a target track the clip goes on a new audio track at the bottom;
    with one (dropping a file onto a track) it goes on that track.
    apply() adds the clip (and track); revert() removes them again. A redo puts
    back the same track and clip (same ids), so later commands that refer to
    them still work after undo and redo. */
class ImportAudioClipCommand final : public commands::Command
{
public:
    ImportAudioClipCommand (EditSession&, juce::File audioFile, double startSeconds = 0.0, TrackId targetTrack = 0);

    std::string getName() const override         { return "import_audio"; }
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

    /** The clip created by the last successful apply(). */
    ClipId getClipId() const noexcept { return clipId; }

private:
    EditSession& session;
    juce::File file;
    double start;
    TrackId targetTrack;
    ClipId clipId = 0;
    TrackId trackId = 0;
    EditItemSnapshot imported;   ///< the new track with its clip (or the clip alone), for redo
};

/** Moves a clip in time and/or to another track. Command name: "move_clip".
    Undo puts the clip back where it was (same id). */
class MoveClipCommand final : public commands::Command
{
public:
    MoveClipCommand (EditSession&, ClipId, TrackId toTrack, double newStartSeconds);

    std::string getName() const override         { return "move_clip"; }
    std::string getDescription() const override  { return "Move Clip"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    ClipId clipId;
    TrackId toTrack;
    double newStart;
    EditItemSnapshot before;
};

/** Changes where a clip starts and ends without moving its audio in time
    (dragging a clip's left or right edge). Command name: "trim_clip". */
class TrimClipCommand final : public commands::Command
{
public:
    TrimClipCommand (EditSession&, ClipId, double newStartSeconds, double newLengthSeconds);

    std::string getName() const override         { return "trim_clip"; }
    std::string getDescription() const override  { return "Trim Clip"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    ClipId clipId;
    double newStart, newLength;
    EditItemSnapshot before;
};

/** Splits a clip in two at a time inside it. Command name: "split_clip".
    Redo gives the right-hand part the same id as the first time. */
class SplitClipCommand final : public commands::Command
{
public:
    SplitClipCommand (EditSession&, ClipId, double atSeconds);

    std::string getName() const override         { return "split_clip"; }
    std::string getDescription() const override  { return "Split Clip"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

    /** The right-hand clip made by the last successful apply(). */
    ClipId getRightClipId() const noexcept { return rightClipId; }

private:
    EditSession& session;
    ClipId clipId;
    double at;
    ClipId rightClipId = 0;
    EditItemSnapshot before, leftAfter, rightAfter;
};

/** Deletes one clip; its track stays. Command name: "delete_clip". */
class DeleteClipCommand final : public commands::Command
{
public:
    DeleteClipCommand (EditSession&, ClipId);

    std::string getName() const override         { return "delete_clip"; }
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    ClipId clipId;
    std::string clipName;
    EditItemSnapshot deleted;
};

/** Creates a new clip from a saved clip snapshot. Audio clips continue to
    reference their original file; undo removes the copy and redo restores its
    original id. */
class DuplicateClipCommand final : public commands::Command
{
public:
    DuplicateClipCommand (EditSession&, EditItemSnapshot source, TrackId targetTrack, double startSeconds,
                          std::string description = "Duplicate Clip");

    std::string getName() const override         { return "duplicate_clip"; }
    std::string getDescription() const override  { return description; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

    ClipId getCreatedClipId() const noexcept { return createdClipId; }

private:
    EditSession& session;
    EditItemSnapshot source, created;
    TrackId targetTrack;
    double startSeconds;
    std::string description;
    ClipId createdClipId = 0;
};

/** Repeats a live clip `times` times, immediately after the original. The
    whole repeat is one command, including on undo and redo. */
class RepeatClipCommand final : public commands::Command
{
public:
    RepeatClipCommand (EditSession&, ClipId sourceClip, int times);

    std::string getName() const override         { return "repeat_clip"; }
    std::string getDescription() const override  { return "Repeat Clip"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    EditItemSnapshot source;
    TrackId sourceTrack = 0;
    double sourceStartSeconds = 0.0, sourceLengthSeconds = 0.0;
    double sourceStartBeat = 0.0, sourceLengthBeats = 0.0;
    bool sourceIsMidi = false;
    int times;
    std::vector<EditItemSnapshot> created;
    std::vector<ClipId> createdIds;
};

} // namespace aurora::engine
