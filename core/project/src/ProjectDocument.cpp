// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/project/ProjectDocument.h"

#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectFile.h"

namespace aurora::project
{

using core::Result;

ProjectDocument::ProjectDocument()
{
    bus.addListener ([this] { notify(); });
    resetHistoryAsSaved();
}

ProjectDocument::~ProjectDocument() = default;

void ProjectDocument::createNew()
{
    settings = ProjectSettings {};
    folder.reset();
    if (content != nullptr)
        content->clearContent();
    resetHistoryAsSaved();
    notify();
}

Result ProjectDocument::open (const std::filesystem::path& path)
{
    auto loaded = ProjectFile::load (path);
    if (! loaded)
        return Result::fail (loaded.error);

    std::error_code ec;
    const auto projectFolder = std::filesystem::is_directory (path, ec) ? path : path.parent_path();

    if (content != nullptr)
        if (auto r = content->loadContent (projectFolder); r.failed())
            return r;

    settings = std::move (*loaded.settings);
    folder = projectFolder;

    resetHistoryAsSaved();
    notify();
    return Result::ok();
}

Result ProjectDocument::save()
{
    if (! folder)
        return Result::fail ("This project has not been saved yet; use Save As");

    if (content != nullptr)
        if (auto r = content->saveContent (*folder); r.failed())
            return r;

    if (auto r = ProjectFile::save (settings, *folder); r.failed())
        return r;

    savedPosition = bus.getHistoryPosition();
    notify();
    return Result::ok();
}

Result ProjectDocument::saveAs (const std::filesystem::path& target)
{
    const auto newFolder = ProjectFile::withFolderExtension (target);

    // The project takes the name of its folder ("My Song.aurora" -> "My Song"),
    // so the title bar shows what the user typed in the save dialog.
    const auto folderName = ProjectFile::pathToUtf8 (newFolder.stem());
    const bool rename = folderName != settings.name
                     && validateName (folderName).wasOk()
                     && ! bus.isInTransaction();

    auto toSave = settings;
    if (rename)
        toSave.name = folderName;

    if (content != nullptr)
        if (auto r = content->saveContent (newFolder); r.failed())
            return r;

    if (auto r = ProjectFile::save (toSave, newFolder); r.failed())
        return r;

    // Through the command bus, so the rename is one undo step like any other change.
    if (rename)
        if (auto r = bus.execute (std::make_unique<RenameProjectCommand> (settings, folderName)); r.failed())
            return r;   // cannot happen: the name was validated above

    folder = newFolder;
    savedPosition = bus.getHistoryPosition();
    notify();
    return Result::ok();
}

bool ProjectDocument::hasUnsavedChanges() const noexcept
{
    return bus.getHistoryPosition() != savedPosition;
}

void ProjectDocument::addListener (Listener l)
{
    listeners.push_back (std::move (l));
}

void ProjectDocument::resetHistoryAsSaved()
{
    bus.clearHistory();
    savedPosition = bus.getHistoryPosition();
}

void ProjectDocument::notify()
{
    const auto current = listeners;
    for (const auto& l : current)
        if (l)
            l();
}

} // namespace aurora::project
