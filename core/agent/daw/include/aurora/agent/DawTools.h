// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/ToolRegistry.h"
#include "aurora/engine/EditSession.h"
#include "aurora/project/ProjectDocument.h"

#include <functional>

namespace aurora::agent
{

/** Registers the tools that read and change an AURORA project. Each modifying
    tool builds one of the existing commands (ProjectCommands.h,
    TrackCommands.h, MixerCommands.h), so an AI change is validated and
    undone exactly like the same change made with the mouse.

    Tools (see docs/AI_AGENT.md for the arguments):
      get_project (read only), set_tempo, set_time_signature, rename_project,
      set_master_volume, add_track, delete_track, set_track_mute, set_track_solo.

    Tracks are named by "track" (1 = top track, as in the Arrange view) or
    "track_name" (case-insensitive, must match exactly one track).

    The session and document must outlive the registry. Message thread only. */
core::Result registerDawTools (ToolRegistry&, engine::EditSession&, project::ProjectDocument&,
                               std::function<core::Result (const engine::MetronomeSettings&)> onSetMetronomeSettings = {});

/** The track a tool's arguments name, or a user-readable error. */
core::Result resolveTrack (const engine::EditSession&, const Json& arguments, engine::TrackId& out);

} // namespace aurora::agent
