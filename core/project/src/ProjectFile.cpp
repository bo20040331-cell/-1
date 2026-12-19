// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/project/ProjectFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <limits>
#include <sstream>
#include <system_error>

namespace aurora::project::ProjectFile
{

using core::Result;
using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
    LoadResult failure (std::string message)
    {
        LoadResult r;
        r.error = std::move (message);
        return r;
    }

    template <typename T>
    std::optional<T> getField (const json& object, const char* key)
    {
        const auto it = object.find (key);
        if (it == object.end())
            return std::nullopt;

        if constexpr (std::is_same_v<T, std::string>)
            return it->is_string() ? std::optional<T> (it->template get<std::string>()) : std::nullopt;
        else if constexpr (std::is_same_v<T, double>)
            return it->is_number() ? std::optional<T> (it->template get<double>()) : std::nullopt;
        else
        {
            // Reject values that do not fit, so a huge number cannot wrap
            // around into the valid range.
            if (it->is_number_unsigned())
            {
                const auto v = it->template get<std::uint64_t>();
                return v <= static_cast<std::uint64_t> (std::numeric_limits<T>::max())
                           ? std::optional<T> (static_cast<T> (v)) : std::nullopt;
            }
            if (it->is_number_integer())
            {
                const auto v = it->template get<std::int64_t>();
                return v >= std::numeric_limits<T>::min() && v <= std::numeric_limits<T>::max()
                           ? std::optional<T> (static_cast<T> (v)) : std::nullopt;
            }
            return std::nullopt;
        }
    }

    /** Upgrades older documents in place, one version at a time. */
    Result migrateToCurrent (json& document, int fileVersion)
    {
        // 1 -> 2: project.json itself is unchanged. Version 2 adds the Edit
        // (edit.tracktionedit) and audio/ next to it; a version 1 folder has
        // neither and opens with no tracks.
        if (fileVersion == 1)
        {
            document["version"] = 2;
            fileVersion = 2;
        }

        // 2 -> 3: adds tempo changes. Existing projects have one tempo. Any
        // Cycle fields already present are preserved; missing fields default
        // to disabled with no range when parsed below.
        if (fileVersion == 2)
        {
            if (auto project = document.find ("project"); project != document.end() && project->is_object())
                (*project)["tempo_changes"] = json::array();
            document["version"] = 3;
            fileVersion = 3;
        }

        if (fileVersion == currentVersion)
            return Result::ok();

        return Result::fail ("No migration from project format version " + std::to_string (fileVersion));
    }
}

//==============================================================================
std::string toJson (const ProjectSettings& s)
{
    json project {
        { "name", s.name },
        { "sample_rate", s.sampleRate },
        { "tempo", s.tempoBpm },
        { "time_signature", { s.timeSignature.numerator, s.timeSignature.denominator } },
        { "loop_enabled", s.loopEnabled }
    };

    if (s.loopRange)
        project["loop_range"] = { { "start_beat", s.loopRange->startBeat },
                                  { "end_beat", s.loopRange->endBeat } };

    auto tempoChanges = json::array();
    for (const auto& c : s.tempoChanges)
        tempoChanges.push_back ({ { "beat", c.beat }, { "bpm", c.bpm } });
    project["tempo_changes"] = std::move (tempoChanges);

    const json document {
        { "format", formatId },
        { "version", currentVersion },
        { "project", std::move (project) }
    };

    // Invalid UTF-8 in the name is replaced instead of throwing, so saving never crashes.
    return document.dump (2, ' ', false, json::error_handler_t::replace) + "\n";
}

LoadResult fromJson (std::string_view text)
{
    json document = json::parse (text, nullptr, false);

    if (document.is_discarded())
        return failure ("project.json is not valid JSON");

    if (! document.is_object())
        return failure ("project.json must contain a JSON object");

    if (getField<std::string> (document, "format") != std::string (formatId))
        return failure ("Not an AURORA project (\"format\" must be \"" + std::string (formatId) + "\")");

    const auto version = getField<int> (document, "version");
    if (! version || *version < 1)
        return failure ("Missing or invalid project format version");

    if (*version > currentVersion)
        return failure ("This project was saved by a newer AURORA (format version "
                        + std::to_string (*version) + "). Please update AURORA to open it.");

    if (auto r = migrateToCurrent (document, *version); r.failed())
        return failure (r.getError());

    const auto projectIt = document.find ("project");
    if (projectIt == document.end() || ! projectIt->is_object())
        return failure ("Missing \"project\" section");

    const auto& p = *projectIt;
    ProjectSettings s;

    const auto name = getField<std::string> (p, "name");
    const auto sampleRate = getField<int> (p, "sample_rate");
    const auto tempo = getField<double> (p, "tempo");

    if (! name)       return failure ("Missing or invalid \"project.name\"");
    if (! sampleRate) return failure ("Missing or invalid \"project.sample_rate\"");
    if (! tempo)      return failure ("Missing or invalid \"project.tempo\"");

    const auto tsIt = p.find ("time_signature");
    std::optional<int> numerator, denominator;
    if (tsIt != p.end() && tsIt->is_array() && tsIt->size() == 2)
    {
        const json pair { { "n", (*tsIt)[0] }, { "d", (*tsIt)[1] } };
        numerator = getField<int> (pair, "n");
        denominator = getField<int> (pair, "d");
    }
    if (! numerator || ! denominator)
        return failure ("Missing or invalid \"project.time_signature\" (expected [numerator, denominator])");

    const auto changesIt = p.find ("tempo_changes");
    if (changesIt == p.end() || ! changesIt->is_array())
        return failure ("Missing or invalid \"project.tempo_changes\" (expected a list)");
    for (const auto& c : *changesIt)
    {
        const auto beat = c.is_object() ? getField<double> (c, "beat") : std::nullopt;
        const auto bpm = c.is_object() ? getField<double> (c, "bpm") : std::nullopt;
        if (! beat || ! bpm)
            return failure ("Invalid entry in \"project.tempo_changes\" (expected {\"beat\": ..., \"bpm\": ...})");
        s.tempoChanges.push_back ({ *beat, *bpm });
    }

    s.name = *name;
    s.sampleRate = *sampleRate;
    s.tempoBpm = *tempo;
    s.timeSignature = { *numerator, *denominator };

    if (const auto enabled = p.find ("loop_enabled"); enabled != p.end())
    {
        if (! enabled->is_boolean())
            return failure ("Invalid \"project.loop_enabled\"");
        s.loopEnabled = enabled->get<bool>();
    }

    if (const auto loop = p.find ("loop_range"); loop != p.end())
    {
        if (! loop->is_object())
            return failure ("Invalid \"project.loop_range\"");

        const auto start = getField<double> (*loop, "start_beat");
        const auto end = getField<double> (*loop, "end_beat");
        if (! start || ! end)
            return failure ("Invalid \"project.loop_range\" (expected start_beat and end_beat)");
        s.loopRange = LoopRange { *start, *end };
    }

    if (auto r = validate (s); r.failed())
        return failure (r.getError());

    LoadResult result;
    result.settings = std::move (s);
    result.fileVersion = *version;
    return result;
}

//==============================================================================
Result save (const ProjectSettings& settings, const fs::path& folder)
{
    if (auto r = validate (settings); r.failed())
        return r;

    std::error_code ec;
    fs::create_directories (folder, ec);
    if (ec)
        return Result::fail ("Cannot create project folder " + pathToUtf8 (folder) + ": " + ec.message());

    const auto target = folder / pathFromUtf8 (metadataFileName);
    auto temp = target;
    temp += ".tmp";

    {
        std::ofstream out (temp, std::ios::binary | std::ios::trunc);
        if (! out)
            return Result::fail ("Cannot write " + pathToUtf8 (temp));

        out << toJson (settings);
        out.flush();

        if (! out)
        {
            out.close();
            fs::remove (temp, ec);
            return Result::fail ("Writing " + pathToUtf8 (temp) + " failed");
        }
    }

    fs::rename (temp, target, ec);   // replaces an existing project.json
    if (ec)
    {
        std::error_code ignored;
        fs::remove (temp, ignored);
        return Result::fail ("Cannot replace " + pathToUtf8 (target) + ": " + ec.message());
    }

    return Result::ok();
}

LoadResult load (const fs::path& input)
{
    std::error_code ec;
    const auto file = fs::is_directory (input, ec) ? input / pathFromUtf8 (metadataFileName) : input;

    std::ifstream in (file, std::ios::binary);
    if (! in)
        return failure ("Cannot open " + pathToUtf8 (file));

    std::ostringstream content;
    content << in.rdbuf();
    return fromJson (content.str());
}

fs::path withFolderExtension (fs::path p)
{
    // Case-insensitive, so "Song.AURORA" on Windows is not turned into "Song.AURORA.aurora".
    auto ext = pathToUtf8 (p.extension());
    std::transform (ext.begin(), ext.end(), ext.begin(), [] (unsigned char c) { return (char) std::tolower (c); });

    if (ext != folderExtension)
        p += pathFromUtf8 (folderExtension);
    return p;
}

fs::path pathFromUtf8 (std::string_view utf8)
{
    return fs::path (std::u8string (utf8.begin(), utf8.end()));
}

std::string pathToUtf8 (const fs::path& p)
{
    const auto u8 = p.u8string();
    return std::string (u8.begin(), u8.end());
}

} // namespace aurora::project::ProjectFile
