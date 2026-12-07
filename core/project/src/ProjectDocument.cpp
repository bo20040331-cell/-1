// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/project/ProjectDocument.h"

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
    resetHistoryAsSaved();
    notify();
}

Result ProjectDocument::open (const std::filesystem::path& path)
{
    auto loaded = ProjectFile::load (path);
    if (! loaded)
        return Result::fail (loaded.error);

    settings = std::move (*loaded.settings);

    std::error_code ec;
    folder = std::filesystem::is_directory (path, ec) ? path : path.parent_path();

    resetHistoryAsSaved();
    notify();
    return Result::ok();
}

Result ProjectDocument::save()
{
    if (! folder)
        return Result::fail ("This project has not been saved yet; use Save As");

    if (auto r = ProjectFile::save (settings, *folder); r.failed())
        return r;

    savedPosition = bus.getHistoryPosition();
    notify();
    return Result::ok();
}

Result ProjectDocument::saveAs (const std::filesystem::path& target)
{
    const auto newFolder = ProjectFile::withFolderExtension (target);

    if (auto r = ProjectFile::save (settings, newFolder); r.failed())
        return r;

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
