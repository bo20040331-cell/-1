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
        s.tempoChanges = { { 12.0, 140.0 }, { 30.5, 72.25 } };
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
    CHECK (text.find ("\"version\": 3") != std::string::npos);
    CHECK (text.find ("\"tempo_changes\": []") != std::string::npos);
    CHECK (text.find ("\"loop_enabled\": false") != std::string::npos);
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
    CHECK (r.settings->tempoChanges.empty());
    CHECK_FALSE (r.settings->loopEnabled);
    CHECK_FALSE (r.settings->loopRange.has_value());
}

TEST_CASE ("Invalid project.json is rejected with a reason", "[project][format]")
{
    auto errorFor = [] (const char* json) { return ProjectFile::fromJson (json).error; };

    CHECK (errorFor ("{ not json").find ("not valid JSON") != std::string::npos);
    CHECK (errorFor ("[]").find ("JSON object") != std::string::npos);
    CHECK (errorFor (R"({"format":"other","version":1})").find ("Not an AURORA project") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project"})").find ("version") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project","version":4,"project":{}})").find ("newer AURORA") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project","version":1})").find ("\"project\"") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project","version":1,"project":{"name":"a","sample_rate":48000,"time_signature":[4,4]}})").find ("tempo") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project","version":1,"project":{"name":"a","sample_rate":48000,"tempo":120,"time_signature":[4]}})").find ("time_signature") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project","version":1,"project":{"name":"a","sample_rate":48000,"tempo":5,"time_signature":[4,4]}})").find ("Tempo must be") != std::string::npos);
}

TEST_CASE ("Cycle range is serialized and version 2 projects migrate with cycling off", "[project][format]")
{
    auto settings = sample();
    settings.loopRange = LoopRange { 16.0, 32.0 };
    settings.loopEnabled = true;
    const auto loaded = ProjectFile::fromJson (ProjectFile::toJson (settings));
    REQUIRE (loaded);
    CHECK (*loaded.settings == settings);
    CHECK (ProjectFile::toJson (settings).find ("\"start_beat\": 16") != std::string::npos);
    CHECK (ProjectFile::toJson (settings).find ("\"tempo_changes\"") != std::string::npos);

    const auto old = ProjectFile::fromJson (R"({"format":"aurora-project","version":2,"project":{"name":"Old","sample_rate":48000,"tempo":120,"time_signature":[4,4]}})");
    REQUIRE (old);
    CHECK_FALSE (old.settings->loopEnabled);
    CHECK_FALSE (old.settings->loopRange.has_value());
    CHECK (old.fileVersion == 2);
}

TEST_CASE ("ProjectDocument saves and reloads cycle range and enabled state", "[project][document][cycle]")
{
    TempDir dir;
    ProjectDocument document;
    REQUIRE (document.execute (std::make_unique<SetLoopRangeCommand> (document.getSettingsForCommands(), LoopRange { 8.0, 24.0 })));
    REQUIRE (document.execute (std::make_unique<SetLoopEnabledCommand> (document, true)));
    REQUIRE (document.saveAs (dir.path / "Cycle Song"));

    ProjectDocument reopened;
    REQUIRE (reopened.open (dir.path / "Cycle Song.aurora"));
    CHECK (reopened.getSettings().loopRange == LoopRange { 8.0, 24.0 });
    CHECK (reopened.getSettings().loopEnabled);
    CHECK_FALSE (reopened.hasUnsavedChanges());
}

TEST_CASE ("Format version 2 projects migrate to 3 with no tempo changes", "[project][format]")
{
    const auto parsed = ProjectFile::fromJson (
        R"({"format":"aurora-project","version":2,"project":{"name":"Old","sample_rate":48000,"tempo":99,"time_signature":[3,4]}})");
    REQUIRE (parsed);
    CHECK (parsed.fileVersion == 2);   // what the file said, before migration
    CHECK (parsed.settings->tempoBpm == 99.0);
    CHECK (parsed.settings->tempoChanges.empty());
    CHECK_FALSE (parsed.settings->loopEnabled);
    CHECK_FALSE (parsed.settings->loopRange.has_value());

    // A version 2 file with a stray "tempo_changes" is still treated as having none.
    const auto stray = ProjectFile::fromJson (
        R"({"format":"aurora-project","version":2,"project":{"name":"Old","sample_rate":48000,"tempo":99,"time_signature":[3,4],"tempo_changes":[{"beat":4,"bpm":100}]}})");
    REQUIRE (stray);
    CHECK (stray.settings->tempoChanges.empty());

    // Cycle fields were added on the integration side before the version bump;
    // keep them while migrating and still seed a single-tempo map.
    const auto cycle = ProjectFile::fromJson (
        R"({"format":"aurora-project","version":2,"project":{"name":"Old","sample_rate":48000,"tempo":99,"time_signature":[4,4],"loop_enabled":true,"loop_range":{"start_beat":8,"end_beat":24},"tempo_changes":[{"beat":4,"bpm":100}]}})");
    REQUIRE (cycle);
    CHECK (cycle.settings->loopEnabled);
    CHECK (cycle.settings->loopRange == LoopRange { 8.0, 24.0 });
    CHECK (cycle.settings->tempoChanges.empty());

    // Saved again, it is version 3.
    CHECK (ProjectFile::toJson (*parsed.settings).find ("\"version\": 3") != std::string::npos);
}

TEST_CASE ("Version 3 without Cycle fields uses the Cycle defaults", "[project][format][cycle]")
{
    const auto parsed = ProjectFile::fromJson (
        R"({"format":"aurora-project","version":3,"project":{"name":"PR18","sample_rate":48000,"tempo":120,"time_signature":[4,4],"tempo_changes":[{"beat":8,"bpm":90}]}})");
    REQUIRE (parsed);
    CHECK (parsed.fileVersion == 3);
    CHECK (parsed.settings->tempoChanges == std::vector<TempoChange> { { 8.0, 90.0 } });
    CHECK_FALSE (parsed.settings->loopEnabled);
    CHECK_FALSE (parsed.settings->loopRange.has_value());
}

TEST_CASE ("Tempo changes in project.json are checked", "[project][format]")
{
    auto errorFor = [] (const std::string& changes)
    {
        const auto r = ProjectFile::fromJson (R"({"format":"aurora-project","version":3,"project":{"name":"a","sample_rate":48000,"tempo":120,"time_signature":[4,4],"tempo_changes":)"
                                              + changes + "}}");
        return r ? std::string() : r.error;
    };

    CHECK (errorFor (R"([])").empty());
    CHECK (errorFor (R"([{"beat":8,"bpm":90},{"beat":16,"bpm":150}])").empty());
    CHECK (errorFor (R"({})").find ("tempo_changes") != std::string::npos);
    CHECK (errorFor (R"([[8,90]])").find ("tempo_changes") != std::string::npos);
    CHECK (errorFor (R"([{"beat":8}])").find ("tempo_changes") != std::string::npos);
    CHECK (errorFor (R"([{"beat":"8","bpm":90}])").find ("tempo_changes") != std::string::npos);
    CHECK (errorFor (R"([{"beat":0,"bpm":90}])").find ("Tempo changes must") != std::string::npos);    // the start has "tempo"
    CHECK (errorFor (R"([{"beat":16,"bpm":90},{"beat":8,"bpm":90}])").find ("Tempo changes must") != std::string::npos);
    CHECK (errorFor (R"([{"beat":8,"bpm":90},{"beat":8,"bpm":100}])").find ("Tempo changes must") != std::string::npos);
    CHECK (errorFor (R"([{"beat":8,"bpm":5}])").find ("Tempo must be") != std::string::npos);

    // A version 3 file must have the tempo map (it is always written).
    CHECK_FALSE (ProjectFile::fromJson (R"({"format":"aurora-project","version":3,"project":{"name":"a","sample_rate":48000,"tempo":120,"time_signature":[4,4]}})"));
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
    CHECK (ProjectFile::withFolderExtension ("Song.AURORA") == fs::path ("Song.AURORA"));
    CHECK (ProjectFile::withFolderExtension ("v1.2") == fs::path ("v1.2.aurora"));
}

TEST_CASE ("Numbers that do not fit an int are rejected, not wrapped", "[project][format]")
{
    auto errorFor = [] (const std::string& json) { return ProjectFile::fromJson (json).error; };
    const std::string head = R"({"format":"aurora-project","version":1,"project":{"name":"a","tempo":120,)";

    // 4294967296 + 48000 would wrap to 48000 if read straight into an int.
    CHECK (errorFor (head + R"("sample_rate":4295015296,"time_signature":[4,4]}})").find ("sample_rate") != std::string::npos);
    CHECK (errorFor (head + R"("sample_rate":-4294919296,"time_signature":[4,4]}})").find ("sample_rate") != std::string::npos);
    CHECK (errorFor (head + R"("sample_rate":48000,"time_signature":[4294967300,4]}})").find ("time_signature") != std::string::npos);
    CHECK (errorFor (head + R"("sample_rate":48000.5,"time_signature":[4,4]}})").find ("sample_rate") != std::string::npos);
    CHECK (errorFor (R"({"format":"aurora-project","version":4294967297,"project":{}})").find ("version") != std::string::npos);
    CHECK (ProjectFile::fromJson (head + R"("sample_rate":48000,"time_signature":[7,8]}})"));
}

TEST_CASE ("A name with invalid UTF-8 does not make saving throw", "[project][format]")
{
    auto s = sample();
    s.name = "bad\xff name";
    std::string text;
    CHECK_NOTHROW (text = ProjectFile::toJson (s));
    CHECK (ProjectFile::fromJson (text));
}

TEST_CASE ("Save As keeps the name when it already matches or the folder name is unusable", "[project][document]")
{
    TempDir dir;
    ProjectDocument doc;

    REQUIRE (doc.saveAs (dir.path / "Untitled"));
    CHECK_FALSE (doc.getCommandBus().canUndo());   // same name: no rename step
    CHECK_FALSE (doc.hasUnsavedChanges());

    REQUIRE (doc.saveAs (dir.path / "Copy.aurora"));
    CHECK (doc.getSettings().name == "Copy");
    CHECK (doc.getFolder()->filename() == "Copy.aurora");
    CHECK_FALSE (doc.hasUnsavedChanges());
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
    CHECK (doc.getSettings().name == "Song");                       // named after its folder
    CHECK (ProjectFile::load (dir.path / "Song.aurora").settings->name == "Song");
    CHECK (doc.getCommandBus().getUndoDescription() == "Rename Project to \"Song\"");

    REQUIRE (doc.getCommandBus().undo());
    CHECK (doc.hasUnsavedChanges());   // undoing past the save point is a change
    CHECK (doc.getSettings().name == "Untitled");
    REQUIRE (doc.getCommandBus().undo());
    CHECK (doc.getSettings().tempoBpm == 120.0);
    REQUIRE (doc.save());
    CHECK_FALSE (doc.hasUnsavedChanges());

    ProjectDocument other;
    REQUIRE (other.open (dir.path / "Song.aurora"));
    CHECK (other.getSettings().tempoBpm == 120.0);
    CHECK (other.getSettings().name == "Untitled");
    CHECK_FALSE (other.hasUnsavedChanges());
    CHECK_FALSE (other.getCommandBus().canUndo());

    CHECK (other.open (dir.path / "Missing.aurora").failed());
    CHECK (other.getSettings().tempoBpm == 120.0);   // unchanged after a failed open

    doc.createNew();
    CHECK_FALSE (doc.hasFile());
    CHECK (doc.getSettings() == ProjectSettings {});
}
