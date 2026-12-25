// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"
#include "aurora/engine/EditSession.h"

namespace aurora::engine
{

// All track commands are refused while recording (EditSession::isRecording):
// the recording adds its own track when it stops.

/** What kind of track AddTrackCommand adds. */
enum class TrackKind
{
    audio,        ///< audio clips (imported or recorded)
    instrument,   ///< the built-in synth, for MIDI clips (M3)
    bus           ///< no clips; other tracks send their sound to it (M4e)
};

/** Adds an empty track. Command name: "add_track" (audio),
    "add_instrument_track" (with the built-in synth, for MIDI clips) or
    "add_bus" (M4e).

    The track goes to position `index` among the tracks (-1 or past the
    end: at the bottom). Redo puts back the same track (same id). */
class AddTrackCommand final : public commands::Command
{
public:
    explicit AddTrackCommand (EditSession&, int index = -1, TrackKind = TrackKind::audio);

    std::string getName() const override
    {
        return kind == TrackKind::instrument ? "add_instrument_track" : kind == TrackKind::bus ? "add_bus" : "add_track";
    }
    std::string getDescription() const override
    {
        return kind == TrackKind::instrument ? "Add Instrument Track" : kind == TrackKind::bus ? "Add Bus" : "Add Track";
    }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

    /** The track created by the last successful apply(). */
    TrackId getTrackId() const noexcept { return trackId; }

private:
    EditSession& session;
    int index;
    TrackKind kind;
    TrackId trackId = 0;
    EditItemSnapshot added;   ///< for redo
};

/** Deletes an audio track and its clips. Command name: "delete_track".
    Undo puts the track back at its old position with its clips, mute and solo.
    M4e: deleting a bus first sends the tracks that went to it to the master;
    undo sends them to the bus again. */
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
    std::vector<TrackId> rerouted;   ///< tracks that went to the deleted bus
};

/** Sends a track's sound to the master (destination 0) or to a bus (M4e).
    Command name: "set_track_output". Refused if it would make a loop. */
class SetTrackOutputCommand final : public commands::Command
{
public:
    SetTrackOutputCommand (EditSession&, TrackId, TrackId destination);

    std::string getName() const override         { return "set_track_output"; }
    std::string getDescription() const override  { return "Set Track Output"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId, destination, previous = 0;
};

/** Turns a track's mute, solo or recording arm on or off.
    Command names: "set_track_mute", "set_track_solo", "set_track_record_arm". */
class SetTrackFlagCommand final : public commands::Command
{
public:
    enum class Flag { mute, solo, recordArm };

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

/** Gives a track another name. Command name: "rename_track". */
class RenameTrackCommand final : public commands::Command
{
public:
    RenameTrackCommand (EditSession&, TrackId, std::string name);

    std::string getName() const override   { return "rename_track"; }
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId;
    std::string name, before;
};

/** Changes a MIDI track's built-in instrument. Command name: "set_instrument".
    Undo restores the whole prior track snapshot, including the exact plug-in
    state, MIDI clips and track parameters. */
class SetInstrumentCommand final : public commands::Command
{
public:
    SetInstrumentCommand (EditSession&, TrackId, InstrumentPreset);

    std::string getName() const override         { return "set_instrument"; }
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId;
    InstrumentPreset preset;
    EditItemSnapshot previous;
};

} // namespace aurora::engine
