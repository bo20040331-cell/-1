// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/CommandBus.h"
#include "aurora/project/ProjectContent.h"
#include "aurora/project/ProjectSettings.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

namespace aurora::project
{

/** The open project: its settings, its command history and where it is saved.

    UI code reads getSettings() and changes the project only through
    execute()/the CommandBus. Tracks that the "unsaved changes" state
    follows undo/redo (undoing back to the saved state makes it clean).
    Message thread only. */
class ProjectDocument
{
public:
    ProjectDocument();
    ~ProjectDocument();

    ProjectDocument (const ProjectDocument&) = delete;
    ProjectDocument& operator= (const ProjectDocument&) = delete;

    const ProjectSettings& getSettings() const noexcept  { return settings; }

    /** Mutable access for constructing commands. Do not modify it directly. */
    ProjectSettings& getSettingsForCommands() noexcept   { return settings; }

    commands::CommandBus& getCommandBus() noexcept       { return bus; }
    core::Result execute (std::unique_ptr<commands::Command> c) { return bus.execute (std::move (c)); }

    //==============================================================================
    /** Connects the content stored next to project.json (the Edit). Optional:
        without it only project.json is read and written. Not owned; it must
        outlive this document or be disconnected with nullptr. */
    void setContent (ProjectContent* newContent) noexcept { content = newContent; }

    /** Replaces the project with a fresh, unsaved one. */
    void createNew();

    /** Loads a project (project.json, then the content); on failure the
        current project is left untouched. */
    core::Result open (const std::filesystem::path& projectFolderOrMetadataFile);

    /** Saves to the current folder. Fails if the project was never saved. */
    core::Result save();

    /** Saves to a new folder (".aurora" is appended if missing) and makes it current.
        The project is renamed after the folder ("My Song.aurora" -> "My Song")
        through a RenameProjectCommand, so the rename can be undone. */
    core::Result saveAs (const std::filesystem::path& projectFolder);

    //==============================================================================
    bool hasUnsavedChanges() const noexcept;
    bool hasFile() const noexcept                         { return folder.has_value(); }
    const std::optional<std::filesystem::path>& getFolder() const noexcept { return folder; }

    //==============================================================================
    /** Called after any change to settings, history, file or saved state. */
    using Listener = std::function<void()>;
    void addListener (Listener);

private:
    void resetHistoryAsSaved();
    void notify();

    ProjectSettings settings;
    commands::CommandBus bus;
    std::optional<std::filesystem::path> folder;
    ProjectContent* content = nullptr;
    commands::CommandBus::HistoryPosition savedPosition = 0;
    std::vector<Listener> listeners;
};

} // namespace aurora::project
