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
    // Write into a fresh temporary slot, then swap it in, so a crash while
    // autosaving never destroys the previous complete snapshot.
    auto temp = slot;
    temp += ".tmp";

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

    fs::remove_all (slot, ec);
    fs::rename (temp, slot, ec);
    if (ec)
        return Result::fail ("Could not write the autosave: " + ec.message());

    return Result::ok();
}

bool Autosave::hasRecovery() const
{
    std::error_code ec;
    return fs::is_regular_file (slot / ProjectFile::pathFromUtf8 (ProjectFile::metadataFileName), ec)
        && fs::is_regular_file (slot / ProjectFile::pathFromUtf8 (recoveryFileName), ec);
}

std::optional<fs::path> Autosave::getRecoveryOriginalFolder() const
{
    std::ifstream in (slot / ProjectFile::pathFromUtf8 (recoveryFileName), std::ios::binary);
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
    if (! hasRecovery())
        return Result::fail ("There is no autosave to recover");

    return document.openRecovered (slot, getRecoveryOriginalFolder());
}

void Autosave::discard()
{
    std::error_code ec;
    fs::remove_all (slot, ec);
    auto temp = slot;
    temp += ".tmp";
    fs::remove_all (temp, ec);
}

} // namespace aurora::project
