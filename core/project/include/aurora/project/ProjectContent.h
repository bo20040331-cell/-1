// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"

#include <filesystem>

namespace aurora::project
{

/** Project content that lives next to project.json in the .aurora folder:
    from M1b the Tracktion Edit (tracks, clips) and its audio files.

    ProjectDocument owns project.json and calls this interface so that
    core/project does not depend on the engine. The engine module
    (engine::EditSession) implements it. Message thread only. */
class ProjectContent
{
public:
    virtual ~ProjectContent() = default;

    /** Writes the content into projectFolder (copying media in as needed).
        Called before project.json is written. On failure the content still
        refers to valid files and nothing the user sees has changed. */
    virtual core::Result saveContent (const std::filesystem::path& projectFolder) = 0;

    /** Loads the content of projectFolder. All or nothing: on failure the
        current content is untouched. A folder without content files (format
        version 1) loads as empty content. */
    virtual core::Result loadContent (const std::filesystem::path& projectFolder) = 0;

    /** Writes a copy of the content into folder for autosave/recovery, without
        copying media and without changing what the open content refers to
        (media paths in the copy are absolute). */
    virtual core::Result writeSnapshot (const std::filesystem::path& folder) = 0;

    /** Empty content for a new, unsaved project. */
    virtual void clearContent() = 0;
};

} // namespace aurora::project
