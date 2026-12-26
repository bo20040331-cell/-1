// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/Plan.h"
#include "aurora/agent/ToolRegistry.h"
#include "aurora/engine/EditSession.h"
#include "aurora/project/ProjectDocument.h"
#include "aurora/theory/SongChords.h"

#include <filesystem>
#include <functional>
#include <optional>

namespace aurora::agent
{

/** Desktop project lifecycle supplied by AppController; core tools stay UI independent. */
struct ProjectActions
{
    std::function<core::Result()> createNew;
    std::function<core::Result (const std::filesystem::path&)> open;
    std::function<core::Result (const std::optional<std::filesystem::path>&)> save;
};

/** Registers the tools that read and change an AURORA project. Each modifying
    tool builds one of the existing commands (ProjectCommands.h,
    TrackCommands.h, MixerCommands.h), so an AI change is validated and
    undone exactly like the same change made with the mouse.

    Tools (see docs/AI_AGENT.md for the arguments):
      get_project (read only), set_tempo, set_time_signature, rename_project,
      set_master_volume, add_track, delete_track, set_track_mute, set_track_solo,
      set_track_volume, set_track_pan, import_audio,
      add_midi_clip, add_notes, remove_notes, get_clip_notes,
      write_midi_clip, split_clip, move_clip, delete_clip.
    undo, redo, export_wav, new_project, open_project and save_project are
    approval-gated actions and do not create undoable Commands.

    Tracks are named by "track" (1 = top track, as in the Arrange view) or
    "track_name" (case-insensitive, must match exactly one track).

    The session and document must outlive the registry. Message thread only. */
core::Result registerDawTools (ToolRegistry&, engine::EditSession&, project::ProjectDocument&, ProjectActions = {});

/** The chords of the project, from what its pitched MIDI tracks play (muted
    tracks and drums left out). Beats are project beats. */
theory::SongChords findProjectChords (const engine::EditSession&, const project::ProjectSettings&);

/** The track a tool's arguments name, or a user-readable error. */
core::Result resolveTrack (const engine::EditSession&, const Json& arguments, engine::TrackId& out);

/** True if every step of a change may run without a question once the user has
    let AI apps act by themselves: undoable commands and harmless actions. False
    if it leaves the project or writes files (new, open, save, export): those
    are always asked. */
bool mayRunUnasked (const Plan&, const ToolRegistry&);

/** True when candidate is lexically within directory, including directory itself. */
bool isInsideDirectory (const std::filesystem::path& candidate, const std::filesystem::path& directory);

} // namespace aurora::agent
