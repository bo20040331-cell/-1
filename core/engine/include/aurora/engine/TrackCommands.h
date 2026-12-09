// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"
#include "aurora/engine/EditSession.h"

namespace aurora::engine
{

// All track commands are refused while recording (EditSession::isRecording):
// the recording adds its own track when it stops.

/** Adds an empty audio track. Command name: "add_track".

    The track goes to position `index` among the audio tracks (-1 or past the
    end: at the bottom). Redo puts back the same track (same id). */
class AddTrackCommand final : public commands::Command
{
public:
    explicit AddTrackCommand (EditSession&, int index = -1);

    std::string getName() const override         { return "add_track"; }
    std::string getDescription() const override  { return "Add Track"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

    /** The track created by the last successful apply(). */
    TrackId getTrackId() const noexcept { return trackId; }

private:
    EditSession& session;
    int index;
    TrackId trackId = 0;
    EditItemSnapshot added;   ///< for redo
};

/** Deletes an audio track and its clips. Command name: "delete_track".
    Undo puts the track back at its old position with its clips, mute and solo. */
class DeleteTrackCommand final : public commands::Command
{
public:
    DeleteTrackCommand (EditSession&, TrackId);

    std::string getName() const override         { return "delete_track"; }
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId;
    std::string trackName;
    EditItemSnapshot deleted;
};

/** Turns a track's mute or solo on or off.
    Command names: "set_track_mute", "set_track_solo". */
class SetTrackFlagCommand final : public commands::Command
{
public:
    enum class Flag { mute, solo };

    SetTrackFlagCommand (EditSession&, TrackId, Flag, bool on);

    std::string getName() const override;
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    core::Result set (bool) const;
    bool get() const;

    EditSession& session;
    TrackId trackId;
    Flag flag;
    bool on;
    bool wasOn = false;
};

} // namespace aurora::engine
