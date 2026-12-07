// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectDocument.h"
#include "aurora/project/ProjectFile.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <fstream>

using namespace aurora::project;
namespace fs = std::filesystem;

namespace
{
    /** A fresh empty folder under the system temp dir, removed afterwards. */
    struct TempDir
    {
        TempDir()
        {
            static std::atomic<int> counter { 0 };
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            path = fs::temp_directory_path() / ("aurora_test_" + std::to_string (stamp) + "_" + std::to_string (counter++));
            fs::create_directories (path);
        }
        ~TempDir() { std::error_code ec; fs::remove_all (path, ec); }
        fs::path path;
    };

    void writeFile (const fs::path& p, const std::string& text)
    {
        std::ofstream out (p, std::ios::binary);
        out << text;
    }

    ProjectSettings sample()
    {
        ProjectSettings s;
        s.name = "我的歌 Demo";
        s.tempoBpm = 96.5;
        s.timeSignature = { 6, 8 };
        s.sampleRate = 44100;
        return s;
    }
}

TEST_CASE ("project.json has the documented shape", "[project][format]")
{
    const auto parsed = ProjectFile::fromJson (ProjectFile::toJson (sample()));
    REQUIRE (parsed);
    CHECK (*parsed.settings == sample());

    const auto text = ProjectFile::toJson (ProjectSettings {});
    CHECK (text.find ("\"format\": \"aurora-project\"") != std::string::npos);
    CHECK (text.find ("\"version\": 1") != std::string::npos);
    CHECK (text.find ("\"time_signature\"") != std::string::npos);
}

TEST_CASE ("The plan's example project.json loads", "[project][format]")
{
    // From the plan, section 8.2. "tracks" is not part of format v1 yet and is ignored.
    const auto r = ProjectFile::fromJson (R"({
      "format": "aurora-project",
      "version": 1,
      "project": { "name": "MySong", "sample_rate": 48000, "tempo": 120, "time_signature": [4, 4] },
      "tracks": [ { "id": "track_001", "name": "Piano", "type": "midi" } ]
    })");
    REQUIRE (r);
    CHECK (r.settings->name == "MySong");
    CHECK (r.settings->tempoBpm == 120.0);
}

TEST_CASE ("Invalid project.json is rejected with a reason", "[project][format]")
{
    auto errorFor = [] (const char* json) { return ProjectFile::fromJson (json).error; };

    CHECK (errorFor ("{ not json").find ("not valid JSON") != std::string::npos);
    CHECK (errorFor ("[]").find ("JSON object") != std::string::npos);
    CHECK (errorFor (R"({"format":"other","version":1})").find ("Not an AURORA project") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project"})").find ("version") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project","version":2,"project":{}})").find ("newer AURORA") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project","version":1})").find ("\"project\"") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project","version":1,"project":{"name":"a","sample_rate":48000,"time_signature":[4,4]}})").find ("tempo") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project","version":1,"project":{"name":"a","sample_rate":48000,"tempo":120,"time_signature":[4]}})").find ("time_signature") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project","version":1,"project":{"name":"a","sample_rate":48000,"tempo":5,"time_signature":[4,4]}})").find ("Tempo must be") != std::string::npos);
}

TEST_CASE ("Saving and loading a project folder", "[project][format][file]")
{
    TempDir dir;
    const auto folder = dir.path / ProjectFile::pathFromUtf8 ("我的歌.aurora");

    REQUIRE (ProjectFile::save (sample(), folder));
    CHECK (fs::exists (folder / "project.json"));
    CHECK_FALSE (fs::exists (folder / "project.json.tmp"));

    SECTION ("load from the folder")      { CHECK (*ProjectFile::load (folder).settings == sample()); }
    SECTION ("load from project.json")    { CHECK (*ProjectFile::load (folder / "project.json").settings == sample()); }

    SECTION ("saving again replaces the file")
    {
        auto changed = sample();
        changed.tempoBpm = 140.0;
        REQUIRE (ProjectFile::save (changed, folder));
        CHECK (ProjectFile::load (folder).settings->tempoBpm == 140.0);
        CHECK_FALSE (fs::exists (folder / "project.json.tmp"));
    }

    SECTION ("invalid settings are not written")
    {
        auto bad = sample();
        bad.tempoBpm = 0.0;
        CHECK (ProjectFile::save (bad, folder).failed());
        CHECK (*ProjectFile::load (folder).settings == sample());
    }
}

TEST_CASE ("Loading a missing or broken project fails cleanly", "[project][format][file]")
{
    TempDir dir;
    CHECK (ProjectFile::load (dir.path / "nothing.aurora").error.find ("Cannot open") != std::string::npos);

    const auto folder = dir.path / "Broken.aurora";
    fs::create_directories (folder);
    writeFile (folder / "project.json", "{ truncated");
    CHECK_FALSE (ProjectFile::load (folder));
}

TEST_CASE ("Folder extension is added once", "[project][format]")
{
    CHECK (ProjectFile::withFolderExtension ("Song") == fs::path ("Song.aurora"));
    CHECK (ProjectFile::withFolderExtension ("Song.aurora") == fs::path ("Song.aurora"));
}

TEST_CASE ("ProjectDocument tracks unsaved changes through undo and save", "[project][document]")
{
    TempDir dir;
    ProjectDocument doc;
    int notifications = 0;
    doc.addListener ([&] { ++notifications; });

    CHECK_FALSE (doc.hasUnsavedChanges());
    CHECK_FALSE (doc.hasFile());
    CHECK (doc.save().failed());

    REQUIRE (doc.execute (std::make_unique<SetTempoCommand> (doc.getSettingsForCommands(), 90.0)));
    CHECK (doc.hasUnsavedChanges());
    CHECK (notifications > 0);

    REQUIRE (doc.getCommandBus().undo());
    CHECK_FALSE (doc.hasUnsavedChanges());
    REQUIRE (doc.getCommandBus().redo());
    CHECK (doc.hasUnsavedChanges());

    REQUIRE (doc.saveAs (dir.path / "Song"));
    CHECK_FALSE (doc.hasUnsavedChanges());
    REQUIRE (doc.getFolder().has_value());
    CHECK (doc.getFolder()->filename() == "Song.aurora");

    REQUIRE (doc.getCommandBus().undo());
    CHECK (doc.hasUnsavedChanges());   // undoing past the save point is a change
    REQUIRE (doc.save());
    CHECK_FALSE (doc.hasUnsavedChanges());

    ProjectDocument other;
    REQUIRE (other.open (dir.path / "Song.aurora"));
    CHECK (other.getSettings().tempoBpm == 120.0);
    CHECK_FALSE (other.hasUnsavedChanges());
    CHECK_FALSE (other.getCommandBus().canUndo());

    CHECK (other.open (dir.path / "Missing.aurora").failed());
    CHECK (other.getSettings().tempoBpm == 120.0);   // unchanged after a failed open

    doc.createNew();
    CHECK_FALSE (doc.hasFile());
    CHECK (doc.getSettings() == ProjectSettings {});
}
