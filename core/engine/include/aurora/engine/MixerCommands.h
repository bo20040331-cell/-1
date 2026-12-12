// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"
#include "aurora/engine/EditSession.h"

namespace aurora::engine
{

/** Sets the project's master volume in dB. Command name: "set_master_volume".

    Valid range: EditSession::minMasterVolumeDb .. maxMasterVolumeDb.
    revert() restores the level from before apply(). A fader drag executes
    one of these per movement inside a CommandBus transaction, so the whole
    drag is one undo step. */
class SetMasterVolumeCommand final : public commands::Command
{
public:
    SetMasterVolumeCommand (EditSession&, float newDb);

    std::string getName() const override         { return "set_master_volume"; }
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    float newDb;
    float oldDb = 0.0f;
};

/** Sets one track's fader in dB. Command name: "set_track_volume". A fader
    drag is one undo step (CommandBus transaction), as for the master. */
class SetTrackVolumeCommand final : public commands::Command
{
public:
    SetTrackVolumeCommand (EditSession&, TrackId, float newDb);

    std::string getName() const override         { return "set_track_volume"; }
    std::string getDescription() const override  { return "Set Track Volume"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId;
    float newDb, oldDb = 0.0f;
};

/** Sets one track's pan, -1 (left) .. +1 (right). Command name: "set_track_pan". */
class SetTrackPanCommand final : public commands::Command
{
public:
    SetTrackPanCommand (EditSession&, TrackId, float newPan);

    std::string getName() const override         { return "set_track_pan"; }
    std::string getDescription() const override  { return "Set Track Pan"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId;
    float newPan, oldPan = 0.0f;
};

} // namespace aurora::engine
