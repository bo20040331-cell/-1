// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/MixerCommands.h"

#include <cmath>
#include <algorithm>
#include <cstdio>
#include <optional>

namespace aurora::engine
{

using core::Result;

SetMasterVolumeCommand::SetMasterVolumeCommand (EditSession& s, float db)
    : session (s), newDb (db)
{
}

std::string SetMasterVolumeCommand::getDescription() const
{
    char text[64];
    std::snprintf (text, sizeof (text), "Set Master Volume to %.1f dB", (double) newDb);
    return text;
}

Result SetMasterVolumeCommand::validate() const
{
    if (! std::isfinite (newDb) || newDb < EditSession::minMasterVolumeDb || newDb > EditSession::maxMasterVolumeDb)
        return Result::fail ("Master volume must be between -60 dB and +6 dB");

    return Result::ok();
}

Result SetMasterVolumeCommand::apply()
{
    oldDb = session.getMasterVolumeDb();
    return session.setMasterVolumeDb (newDb);
}

void SetMasterVolumeCommand::revert()
{
    // oldDb came from the Edit, but clamp in case an old project stored a
    // level outside AURORA's range (setMasterVolumeDb refuses those).
    (void) session.setMasterVolumeDb (std::clamp (oldDb, EditSession::minMasterVolumeDb, EditSession::maxMasterVolumeDb));
}

//==============================================================================
namespace
{
    std::optional<AudioTrackInfo> findTrack (const EditSession& session, TrackId id)
    {
        for (const auto& t : session.getAudioTracks())
            if (t.trackId == id)
                return t;
        return std::nullopt;
    }

    Result checkTrack (const EditSession& session, TrackId id)
    {
        if (session.isRecording())
            return Result::fail ("Stop recording first");
        return findTrack (session, id) ? Result::ok() : Result::fail ("The track no longer exists");
    }
}

SetTrackVolumeCommand::SetTrackVolumeCommand (EditSession& s, TrackId t, float db) : session (s), trackId (t), newDb (db) {}

Result SetTrackVolumeCommand::validate() const
{
    if (! std::isfinite (newDb) || newDb < EditSession::minTrackVolumeDb || newDb > EditSession::maxTrackVolumeDb)
        return Result::fail ("Track volume must be between -60 dB and +6 dB");
    return checkTrack (session, trackId);
}

Result SetTrackVolumeCommand::apply()
{
    oldDb = findTrack (session, trackId).value_or (AudioTrackInfo {}).volumeDb;
    return session.setTrackVolumeDb (trackId, newDb);
}

void SetTrackVolumeCommand::revert()
{
    (void) session.setTrackVolumeDb (trackId, std::clamp (oldDb, EditSession::minTrackVolumeDb, EditSession::maxTrackVolumeDb));
}

SetTrackPanCommand::SetTrackPanCommand (EditSession& s, TrackId t, float p) : session (s), trackId (t), newPan (p) {}

Result SetTrackPanCommand::validate() const
{
    if (! std::isfinite (newPan) || newPan < -1.0f || newPan > 1.0f)
        return Result::fail ("Pan must be between -1 (left) and +1 (right)");
    return checkTrack (session, trackId);
}

Result SetTrackPanCommand::apply()
{
    oldPan = findTrack (session, trackId).value_or (AudioTrackInfo {}).pan;
    return session.setTrackPan (trackId, newPan);
}

void SetTrackPanCommand::revert()
{
    (void) session.setTrackPan (trackId, std::clamp (oldPan, -1.0f, 1.0f));
}

} // namespace aurora::engine
