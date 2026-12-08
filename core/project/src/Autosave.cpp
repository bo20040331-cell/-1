// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/project/Autosave.h"

#include "aurora/project/ProjectFile.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <sstream>

namespace aurora::project
{

using core::Result;
namespace fs = std::filesystem;
using json = nlohmann::json;

Autosave::Autosave (fs::path slotFolder)
    : slot (std::move (slotFolder))
{
}

Result Autosave::write (const ProjectDocument& document)
{
    // If AURORA stopped in the middle of an earlier swap, first put the newest
    // complete snapshot back in the slot, so the cleanup below never deletes it.
    repairInterruptedSwap();

    // Write into a fresh temporary slot, then swap it in, so a crash while
    // autosaving never destroys the previous complete snapshot.
    const auto temp = withSuffix (".tmp");

    std::error_code ec;
    fs::remove_all (temp, ec);

    if (auto r = document.writeSnapshot (temp); r.failed())
    {
        fs::remove_all (temp, ec);
        return r;
    }

    {
        const json info {
            { "original_folder", document.getFolder() ? ProjectFile::pathToUtf8 (*document.getFolder()) : std::string() }
        };
        std::ofstream out (temp / ProjectFile::pathFromUtf8 (recoveryFileName), std::ios::binary | std::ios::trunc);
        out << info.dump (2);
        if (! out)
        {
            out.close();
            fs::remove_all (temp, ec);
            return Result::fail ("Could not write the autosave");
        }
    }

    // Swap in without a moment where no complete snapshot exists:
    // slot -> slot.old, slot.tmp -> slot, then delete slot.old. After a crash
    // in between, recovery falls back to slot.old (see findSnapshot()).
    const auto old = withSuffix (".old");
    fs::remove_all (old, ec);
    ec.clear();

    if (fs::exists (slot))
    {
        fs::rename (slot, old, ec);
        if (ec)
        {
            fs::remove_all (temp, ec);
            return Result::fail ("Could not replace the autosave: " + ec.message());
        }
    }

    fs::rename (temp, slot, ec);
    if (ec)
    {
        std::error_code ignored;
        fs::rename (old, slot, ignored);   // put the previous snapshot back
        return Result::fail ("Could not write the autosave: " + ec.message());
    }

    fs::remove_all (old, ec);
    return Result::ok();
}

fs::path Autosave::withSuffix (const char* suffix) const
{
    auto p = slot;
    p += suffix;
    return p;
}

bool Autosave::isComplete (const fs::path& folder)
{
    // recovery.json is written last, so its presence means the snapshot is whole.
    std::error_code ec;
    return fs::is_regular_file (folder / ProjectFile::pathFromUtf8 (ProjectFile::metadataFileName), ec)
        && fs::is_regular_file (folder / ProjectFile::pathFromUtf8 (recoveryFileName), ec);
}

std::optional<fs::path> Autosave::findSnapshot() const
{
    if (isComplete (slot))
        return slot;

    // Stopped during a swap (slot already moved to .old): the new snapshot in
    // .tmp is newer than .old if it was finished.
    if (const auto temp = withSuffix (".tmp"); isComplete (temp))
        return temp;

    if (const auto old = withSuffix (".old"); isComplete (old))
        return old;

    return std::nullopt;
}

void Autosave::repairInterruptedSwap()
{
    if (isComplete (slot))
        return;

    if (const auto found = findSnapshot())
    {
        std::error_code ec;
        fs::remove_all (slot, ec);
        fs::rename (*found, slot, ec);
    }
}

bool Autosave::hasRecovery() const
{
    return findSnapshot().has_value();
}

std::optional<fs::path> Autosave::getRecoveryOriginalFolder() const
{
    const auto snapshot = findSnapshot();
    if (! snapshot)
        return std::nullopt;

    std::ifstream in (*snapshot / ProjectFile::pathFromUtf8 (recoveryFileName), std::ios::binary);
    if (! in)
        return std::nullopt;

    std::stringstream text;
    text << in.rdbuf();

    const auto info = json::parse (text.str(), nullptr, false);
    if (! info.is_object() || ! info.contains ("original_folder") || ! info["original_folder"].is_string())
        return std::nullopt;

    const auto original = info["original_folder"].get<std::string>();
    if (original.empty())
        return std::nullopt;

    return ProjectFile::pathFromUtf8 (original);
}

Result Autosave::recover (ProjectDocument& document) const
{
    const auto snapshot = findSnapshot();
    if (! snapshot)
        return Result::fail ("There is no autosave to recover");

    return document.openRecovered (*snapshot, getRecoveryOriginalFolder());
}

void Autosave::discard()
{
    std::error_code ec;
    fs::remove_all (slot, ec);
    fs::remove_all (withSuffix (".tmp"), ec);
    fs::remove_all (withSuffix (".old"), ec);
}

} // namespace aurora::project
