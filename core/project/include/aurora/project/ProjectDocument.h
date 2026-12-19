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

    /** Low-level state update used by SetLoopEnabledCommand; call that command to preserve Undo. */
    core::Result setLoopEnabled (bool enabled);

    commands::CommandBus& getCommandBus() noexcept       { return bus; }
    core::Result execute (std::unique_ptr<commands::Command> c) { return bus.execute (std::move (c)); }

    //==============================================================================
    /** Connects the content stored next to project.json (the Edit). Optional:
        without it only project.json is read and written. Not owned; it must
        outlive this document or be disconnected with nullptr. */
    void setContent (ProjectContent* newContent) noexcept { content = newContent; }

    /** Replaces the project with a fresh, unsaved one. An open CommandBus
        transaction is rolled back (its changes are thrown away with the project).

        open(), save(), saveAs() and openRecovered() fail while a transaction is
        open: commit or roll it back first (AppController does this for a fader drag). */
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

    /** Writes project.json and a content snapshot into folder (autosave). The
        document itself (file location, saved state) does not change. */
    core::Result writeSnapshot (const std::filesystem::path& folder) const;

    /** Opens a snapshot written by writeSnapshot() as unsaved work. Save goes to
        originalFolder if given (the project the snapshot was made from), otherwise
        Save asks for a location. On failure the current project is left untouched. */
    core::Result openRecovered (const std::filesystem::path& snapshotFolder,
                                const std::optional<std::filesystem::path>& originalFolder);

    //==============================================================================
    /** Also true while an open transaction has applied changes not yet committed. */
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
    bool savedLoopEnabled = false;
    bool recoveredUnsaved = false;   ///< opened from an autosave: unsaved until the next save
    std::vector<Listener> listeners;
};

} // namespace aurora::project
