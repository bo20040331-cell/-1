// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/TrackCommands.h"

namespace aurora::engine
{

using core::Result;

namespace
{
    /** A recording adds its own track when it stops; tracks are not changed meanwhile. */
    Result notWhileRecording (const EditSession& session)
    {
        return session.isRecording() ? Result::fail ("Stop recording first") : Result::ok();
    }

    std::string nameOfTrack (const EditSession& session, TrackId id)
    {
        for (const auto& t : session.getAudioTracks())
            if (t.trackId == id)
                return t.name;
        return {};
    }
}

//==============================================================================
AddTrackCommand::AddTrackCommand (EditSession& s, int i, TrackKind k) : session (s), index (i), kind (k) {}

Result AddTrackCommand::validate() const
{
    return notWhileRecording (session);   // any index is fine: it is clamped
}

Result AddTrackCommand::apply()
{
    if (! added.isEmpty())
        return session.restoreTrack (added);   // redo: the same track

    const auto position = index < 0 ? session.getNumAudioTracks() : index;
    if (auto r = kind == TrackKind::instrument ? session.insertInstrumentTrack (position, trackId)
               : kind == TrackKind::bus        ? session.insertBusTrack (position, trackId)
                                               : session.insertAudioTrack (position, trackId);
        r.failed())
        return r;

    added = session.snapshotTrack (trackId);
    return Result::ok();
}

void AddTrackCommand::revert()
{
    session.removeTrack (trackId);
}

//==============================================================================
DeleteTrackCommand::DeleteTrackCommand (EditSession& s, TrackId id)
    : session (s), trackId (id), trackName (nameOfTrack (s, id))
{
}

std::string DeleteTrackCommand::getDescription() const
{
    return trackName.empty() ? "Delete Track" : "Delete Track \"" + trackName + "\"";
}

Result DeleteTrackCommand::validate() const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;
    if (session.getTrackIndex (trackId) < 0)
        return Result::fail ("The track no longer exists");
    return Result::ok();
}

Result DeleteTrackCommand::apply()
{
    rerouted = session.getTracksRoutedTo (trackId);
    for (auto source : rerouted)
        (void) session.setTrackOutput (source, 0);

    deleted = session.snapshotTrack (trackId);
    if (deleted.isEmpty() || ! session.removeTrack (trackId))
    {
        for (auto source : rerouted)
            (void) session.setTrackOutput (source, trackId);
        return Result::fail ("Could not delete the track");
    }
    return Result::ok();
}

void DeleteTrackCommand::revert()
{
    if (session.restoreTrack (deleted).wasOk())
        for (auto source : rerouted)
            (void) session.setTrackOutput (source, trackId);
}

//==============================================================================
SetTrackOutputCommand::SetTrackOutputCommand (EditSession& s, TrackId t, TrackId d)
    : session (s), trackId (t), destination (d)
{
}

Result SetTrackOutputCommand::validate() const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;
    if (session.getTrackIndex (trackId) < 0)
        return Result::fail ("The track no longer exists");
    if (destination != 0 && ! session.isBusTrack (destination))
        return Result::fail ("A track can only send its sound to a bus or to the master");
    return Result::ok();
}

Result SetTrackOutputCommand::apply()
{
    previous = session.getTrackOutput (trackId);
    return session.setTrackOutput (trackId, destination);
}

void SetTrackOutputCommand::revert()
{
    (void) session.setTrackOutput (trackId, previous);
}

//==============================================================================
SetTrackFlagCommand::SetTrackFlagCommand (EditSession& s, TrackId id, Flag f, bool value)
    : session (s), trackId (id), flag (f), on (value)
{
}

std::string SetTrackFlagCommand::getName() const
{
    return flag == Flag::mute ? "set_track_mute" : flag == Flag::solo ? "set_track_solo" : "set_track_record_arm";
}

std::string SetTrackFlagCommand::getDescription() const
{
    const auto name = nameOfTrack (session, trackId);
    return std::string (flag == Flag::mute ? (on ? "Mute" : "Unmute") : flag == Flag::solo ? (on ? "Solo" : "Unsolo") : (on ? "Arm recording on" : "Disarm recording on"))
         + (name.empty() ? std::string() : " \"" + name + "\"");
}

Result SetTrackFlagCommand::validate() const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;
    if (session.getTrackIndex (trackId) < 0)
        return Result::fail ("The track no longer exists");
    return Result::ok();
}

bool SetTrackFlagCommand::get() const
{
    for (const auto& t : session.getAudioTracks())
        if (t.trackId == trackId)
            return flag == Flag::mute ? t.muted : flag == Flag::solo ? t.solo : t.recordArmed;
    return false;
}

Result SetTrackFlagCommand::set (bool value) const
{
    return flag == Flag::mute ? session.setTrackMute (trackId, value)
         : flag == Flag::solo ? session.setTrackSolo (trackId, value)
                              : session.setTrackRecordArmed (trackId, value);
}

Result SetTrackFlagCommand::apply()
{
    wasOn = get();
    return set (on);
}

void SetTrackFlagCommand::revert()
{
    (void) set (wasOn);
}

//==============================================================================
RenameTrackCommand::RenameTrackCommand (EditSession& s, TrackId id, std::string n)
    : session (s), trackId (id), name (std::move (n))
{
}

std::string RenameTrackCommand::getDescription() const
{
    return "Rename Track to \"" + name + "\"";
}

Result RenameTrackCommand::validate() const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;
    if (session.getTrackIndex (trackId) < 0)
        return Result::fail ("The track no longer exists");
    return Result::ok();
}

Result RenameTrackCommand::apply()
{
    before = nameOfTrack (session, trackId);
    return session.renameTrack (trackId, name);
}

void RenameTrackCommand::revert()
{
    (void) session.renameTrack (trackId, before);
}

//==============================================================================
SetInstrumentCommand::SetInstrumentCommand (EditSession& s, TrackId id, InstrumentPreset p)
    : session (s), trackId (id), preset (p)
{
}

std::string SetInstrumentCommand::getDescription() const
{
    return std::string ("Set Instrument to ") + instrumentPresetName (preset);
}

Result SetInstrumentCommand::validate() const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;
    if (! session.isInstrumentTrack (trackId))
        return Result::fail ("Choose an instrument track first");
    if (! parseInstrumentPreset (instrumentPresetId (preset)))
        return Result::fail ("Unknown built-in instrument");
    return Result::ok();
}

Result SetInstrumentCommand::apply()
{
    if (previous.isEmpty())
        previous = session.snapshotTrack (trackId);
    if (previous.isEmpty())
        return Result::fail ("The track no longer exists");
    return session.setInstrumentPreset (trackId, preset);
}

void SetInstrumentCommand::revert()
{
    if (previous.isEmpty())
        return;
    (void) session.removeTrack (trackId);
    (void) session.restoreTrack (previous);
}

} // namespace aurora::engine
