// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"
#include "aurora/project/ProjectSettings.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace aurora::project
{

/** Reading and writing the .aurora project format (see docs/PROJECT_FORMAT.md).

    A project is a folder named "<Name>.aurora" containing project.json.
    Format version 2 (M1b) adds the Edit and audio/ next to it; those are
    written by the ProjectContent (engine::EditSession), not by this file.
    Format version 3 (M3g) adds "tempo_changes" and the Cycle fields to
    project.json. Cycle fields may be absent in earlier version 3 files and
    then default to disabled with no range. Versions 1 and 2 are migrated on
    load. */
namespace ProjectFile
{
    inline constexpr std::string_view formatId = "aurora-project";
    inline constexpr int currentVersion = 3;
    inline constexpr std::string_view folderExtension = ".aurora";
    inline constexpr std::string_view metadataFileName = "project.json";

    struct LoadResult
    {
        std::optional<ProjectSettings> settings;  ///< set on success
        int fileVersion = 0;                       ///< format version written in the file, before migration
        std::string error;                         ///< set on failure
        explicit operator bool() const noexcept { return settings.has_value(); }
    };

    /** Serialises to pretty-printed UTF-8 JSON. */
    std::string toJson (const ProjectSettings&);

    /** Parses and validates project.json text. Rejects other formats,
        unknown newer versions and out-of-range values. */
    LoadResult fromJson (std::string_view json);

    /** Writes <projectFolder>/project.json atomically: the new content goes to
        a temporary file which then replaces the old one, so a crash during
        saving never leaves a half-written project.json. Creates the folder
        if needed. The settings are validated first. */
    core::Result save (const ProjectSettings&, const std::filesystem::path& projectFolder);

    /** Accepts either the .aurora folder or its project.json. */
    LoadResult load (const std::filesystem::path& projectFolderOrMetadataFile);

    /** Appends ".aurora" unless the path already ends with it. */
    std::filesystem::path withFolderExtension (std::filesystem::path);

    /** UTF-8 <-> path conversions that also work for non-ASCII names on Windows. */
    std::filesystem::path pathFromUtf8 (std::string_view utf8);
    std::string pathToUtf8 (const std::filesystem::path&);
}

} // namespace aurora::project
