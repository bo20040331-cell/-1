// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/MixerCommands.h"

#include <cmath>
#include <algorithm>
#include <cstdio>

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

} // namespace aurora::engine
