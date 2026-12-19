// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/project/ProjectDocument.h"

#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectFile.h"

namespace aurora::project
{

using core::Result;

namespace
{
    constexpr const char* unfinishedEditMessage = "Finish the current edit first (an undo step is still open)";
}

ProjectDocument::ProjectDocument()
{
    bus.addListener ([this] { notify(); });
    resetHistoryAsSaved();
}

ProjectDocument::~ProjectDocument() = default;

Result ProjectDocument::setLoopEnabled (bool enabled)
{
    if (settings.loopEnabled == enabled)
        return Result::ok();

    settings.loopEnabled = enabled;
    notify();
    return Result::ok();
}

void ProjectDocument::createNew()
{
    bus.rollbackTransaction();   // the old project is thrown away anyway
    settings = ProjectSettings {};
    folder.reset();
    if (content != nullptr)
        content->clearContent();
    resetHistoryAsSaved();
    notify();
}

Result ProjectDocument::open (const std::filesystem::path& path)
{
    if (bus.isInTransaction())
        return Result::fail (unfinishedEditMessage);

    auto loaded = ProjectFile::load (path);
    if (! loaded)
        return Result::fail (loaded.error);

    std::error_code ec;
    const auto projectFolder = std::filesystem::is_directory (path, ec) ? path : path.parent_path();

    if (content != nullptr)
        if (auto r = content->loadContent (projectFolder, loaded.fileVersion); r.failed())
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

    // A save in the middle of a transaction would record the half-done change
    // as saved, so a later Undo could leave a "clean" project that differs
    // from its file. The UI commits its transaction (fader drag) first.
    if (bus.isInTransaction())
        return Result::fail (unfinishedEditMessage);

    if (content != nullptr)
        if (auto r = content->saveContent (*folder); r.failed())
            return r;

    if (auto r = ProjectFile::save (settings, *folder); r.failed())
        return r;

    savedPosition = bus.getHistoryPosition();
    savedLoopEnabled = settings.loopEnabled;
    recoveredUnsaved = false;
    notify();
    return Result::ok();
}

Result ProjectDocument::saveAs (const std::filesystem::path& target)
{
    if (bus.isInTransaction())
        return Result::fail (unfinishedEditMessage);

    const auto newFolder = ProjectFile::withFolderExtension (target);

    // The project takes the name of its folder ("My Song.aurora" -> "My Song"),
    // so the title bar shows what the user typed in the save dialog.
    const auto folderName = ProjectFile::pathToUtf8 (newFolder.stem());
    const bool rename = folderName != settings.name
                     && validateName (folderName).wasOk();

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
    savedLoopEnabled = settings.loopEnabled;
    recoveredUnsaved = false;
    notify();
    return Result::ok();
}

bool ProjectDocument::hasUnsavedChanges() const noexcept
{
    return recoveredUnsaved || bus.hasUncommittedChanges() || bus.getHistoryPosition() != savedPosition
        || settings.loopEnabled != savedLoopEnabled;
}

Result ProjectDocument::writeSnapshot (const std::filesystem::path& snapshotFolder) const
{
    if (auto r = ProjectFile::save (settings, snapshotFolder); r.failed())
        return r;

    if (content != nullptr)
        return content->writeSnapshot (snapshotFolder);

    return Result::ok();
}

Result ProjectDocument::openRecovered (const std::filesystem::path& snapshotFolder,
                                       const std::optional<std::filesystem::path>& originalFolder)
{
    if (bus.isInTransaction())
        return Result::fail (unfinishedEditMessage);

    auto loaded = ProjectFile::load (snapshotFolder);
    if (! loaded)
        return Result::fail (loaded.error);

    if (content != nullptr)
        if (auto r = content->loadContent (snapshotFolder, loaded.fileVersion); r.failed())
            return r;

    settings = std::move (*loaded.settings);
    folder = originalFolder;
    resetHistoryAsSaved();
    recoveredUnsaved = true;
    notify();
    return Result::ok();
}

void ProjectDocument::addListener (Listener l)
{
    listeners.push_back (std::move (l));
}

void ProjectDocument::resetHistoryAsSaved()
{
    bus.clearHistory();
    savedPosition = bus.getHistoryPosition();
    savedLoopEnabled = settings.loopEnabled;
    recoveredUnsaved = false;
}

void ProjectDocument::notify()
{
    const auto current = listeners;
    for (const auto& l : current)
        if (l)
            l();
}

} // namespace aurora::project
