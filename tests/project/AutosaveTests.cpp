// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/project/Autosave.h"
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectFile.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>

using namespace aurora::project;
namespace fs = std::filesystem;

namespace
{
    struct TempDir
    {
        TempDir()
        {
            static std::atomic<int> counter { 0 };
            const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
            path = fs::temp_directory_path() / ("aurora_autosave_test_" + std::to_string (stamp) + "_" + std::to_string (counter++));
            fs::create_directories (path);
        }
        ~TempDir() { std::error_code ec; fs::remove_all (path, ec); }
        fs::path path;
    };

    /** Records what ProjectDocument asks of its content. */
    struct FakeContent final : ProjectContent
    {
        aurora::core::Result saveContent (const fs::path&) override      { ++saves; return aurora::core::Result::ok(); }
        aurora::core::Result loadContent (const fs::path& f, int v) override { loadedFrom = f; loadedVersion = v; return failLoad ? aurora::core::Result::fail ("broken") : aurora::core::Result::ok(); }
        aurora::core::Result writeSnapshot (const fs::path& f) override  { snapshotTo = f; return aurora::core::Result::ok(); }
        void clearContent() override                                     { ++clears; }

        int saves = 0, clears = 0;
        bool failLoad = false;
        fs::path loadedFrom, snapshotTo;
        int loadedVersion = 0;
    };
}

TEST_CASE ("Autosave writes a snapshot and recovers it as unsaved work", "[project][autosave]")
{
    TempDir dir;
    FakeContent content;
    ProjectDocument document;
    document.setContent (&content);

    REQUIRE (document.saveAs (dir.path / "Song").wasOk());
    REQUIRE (document.execute (std::make_unique<SetTempoCommand> (document.getSettingsForCommands(), 133.0)).wasOk());

    Autosave autosave (dir.path / "slot");
    CHECK_FALSE (autosave.hasRecovery());
    REQUIRE (autosave.write (document).wasOk());
    CHECK (autosave.hasRecovery());
    CHECK (content.snapshotTo.filename() == "slot.tmp");   // written aside, then swapped in
    CHECK_FALSE (fs::exists (dir.path / "slot.tmp"));
    REQUIRE (autosave.getRecoveryOriginalFolder().has_value());
    CHECK (*autosave.getRecoveryOriginalFolder() == dir.path / "Song.aurora");

    // The document itself is unchanged by autosaving.
    CHECK (document.hasUnsavedChanges());
    CHECK (*document.getFolder() == dir.path / "Song.aurora");

    document.createNew();
    REQUIRE (autosave.recover (document).wasOk());
    CHECK (content.loadedFrom == dir.path / "slot");
    CHECK (content.loadedVersion == ProjectFile::currentVersion);
    CHECK (document.getSettings().tempoBpm == 133.0);
    CHECK (document.hasUnsavedChanges());                          // recovered work is unsaved
    CHECK (*document.getFolder() == dir.path / "Song.aurora");     // Save goes back to the original project
    CHECK_FALSE (document.getCommandBus().canUndo());

    REQUIRE (document.save().wasOk());
    CHECK_FALSE (document.hasUnsavedChanges());
    CHECK (ProjectFile::load (dir.path / "Song.aurora").settings->tempoBpm == 133.0);

    autosave.discard();
    CHECK_FALSE (autosave.hasRecovery());
    CHECK_FALSE (fs::exists (dir.path / "slot"));
    document.setContent (nullptr);
}

TEST_CASE ("Recovering a never-saved project asks for a location on save", "[project][autosave]")
{
    TempDir dir;
    ProjectDocument document;
    REQUIRE (document.execute (std::make_unique<SetTempoCommand> (document.getSettingsForCommands(), 90.0)).wasOk());

    Autosave autosave (dir.path / "slot");
    REQUIRE (autosave.write (document).wasOk());
    CHECK_FALSE (autosave.getRecoveryOriginalFolder().has_value());

    ProjectDocument other;
    REQUIRE (autosave.recover (other).wasOk());
    CHECK (other.getSettings().tempoBpm == 90.0);
    CHECK (other.hasUnsavedChanges());
    CHECK_FALSE (other.hasFile());
    CHECK (other.save().failed());   // never saved: Save As is needed
}

TEST_CASE ("A failed content load leaves the open project untouched", "[project][autosave]")
{
    TempDir dir;
    FakeContent content;
    ProjectDocument document;
    document.setContent (&content);

    REQUIRE (document.execute (std::make_unique<SetTempoCommand> (document.getSettingsForCommands(), 150.0)).wasOk());
    REQUIRE (document.saveAs (dir.path / "A").wasOk());
    CHECK (content.saves == 1);

    ProjectDocument other;
    REQUIRE (other.execute (std::make_unique<SetTempoCommand> (other.getSettingsForCommands(), 70.0)).wasOk());
    REQUIRE (other.saveAs (dir.path / "B").wasOk());

    content.failLoad = true;
    CHECK (document.open (dir.path / "B.aurora").failed());
    CHECK (document.getSettings().tempoBpm == 150.0);
    CHECK (*document.getFolder() == dir.path / "A.aurora");

    Autosave autosave (dir.path / "slot");
    REQUIRE (autosave.write (other).wasOk());
    CHECK (autosave.recover (document).failed());
    CHECK (document.getSettings().tempoBpm == 150.0);
    CHECK_FALSE (document.hasUnsavedChanges());

    document.createNew();
    CHECK (content.clears == 1);
    document.setContent (nullptr);
}

TEST_CASE ("Recovery with no or broken slot fails cleanly", "[project][autosave]")
{
    TempDir dir;
    ProjectDocument document;
    Autosave autosave (dir.path / "nothing");
    CHECK_FALSE (autosave.hasRecovery());
    CHECK (autosave.recover (document).failed());
    autosave.discard();   // no slot: no error
}

TEST_CASE ("A crash while swapping in a new autosave keeps the previous one", "[project][autosave]")
{
    TempDir dir;
    ProjectDocument document;
    REQUIRE (document.execute (std::make_unique<SetTempoCommand> (document.getSettingsForCommands(), 111.0)).wasOk());

    Autosave autosave (dir.path / "slot");
    REQUIRE (autosave.write (document).wasOk());
    REQUIRE (document.execute (std::make_unique<SetTempoCommand> (document.getSettingsForCommands(), 122.0)).wasOk());
    REQUIRE (autosave.write (document).wasOk());   // replaces the first one
    CHECK_FALSE (fs::exists (dir.path / "slot.old"));

    // Simulate AURORA stopping after "slot -> slot.old" but before "slot.tmp -> slot".
    fs::rename (dir.path / "slot", dir.path / "slot.old");
    fs::create_directories (dir.path / "slot.tmp");   // incomplete new snapshot

    CHECK (autosave.hasRecovery());
    ProjectDocument recovered;
    REQUIRE (autosave.recover (recovered).wasOk());
    CHECK (recovered.getSettings().tempoBpm == 122.0);

    // The next autosave must not delete that only complete snapshot before its
    // own one is in place: simulate a second crash right after moving the
    // (repaired) slot aside, before the new snapshot is renamed into place.
    REQUIRE (recovered.execute (std::make_unique<SetTempoCommand> (recovered.getSettingsForCommands(), 133.0)).wasOk());
    REQUIRE (autosave.write (recovered).wasOk());
    CHECK (fs::exists (dir.path / "slot"));
    CHECK_FALSE (fs::exists (dir.path / "slot.old"));
    fs::rename (dir.path / "slot", dir.path / "slot.old");   // crash during the next swap
    REQUIRE (autosave.write (recovered).wasOk());              // repairs first, then writes
    ProjectDocument again;
    REQUIRE (autosave.recover (again).wasOk());
    CHECK (again.getSettings().tempoBpm == 133.0);

    autosave.discard();
    CHECK_FALSE (autosave.hasRecovery());
    CHECK_FALSE (fs::exists (dir.path / "slot.old"));
    CHECK_FALSE (fs::exists (dir.path / "slot.tmp"));
}

TEST_CASE ("A finished new snapshot in .tmp wins over the older .old", "[project][autosave]")
{
    TempDir dir;
    ProjectDocument document;
    REQUIRE (document.execute (std::make_unique<SetTempoCommand> (document.getSettingsForCommands(), 101.0)).wasOk());

    Autosave autosave (dir.path / "slot");
    REQUIRE (autosave.write (document).wasOk());
    fs::rename (dir.path / "slot", dir.path / "slot.old");           // older snapshot moved aside

    REQUIRE (document.execute (std::make_unique<SetTempoCommand> (document.getSettingsForCommands(), 102.0)).wasOk());
    Autosave other (dir.path / "elsewhere");
    REQUIRE (other.write (document).wasOk());
    fs::rename (dir.path / "elsewhere", dir.path / "slot.tmp");     // finished new one, not yet renamed

    ProjectDocument recovered;
    REQUIRE (autosave.recover (recovered).wasOk());
    CHECK (recovered.getSettings().tempoBpm == 102.0);
}

TEST_CASE ("An open transaction counts as unsaved and blocks save until committed", "[project][transaction]")
{
    // A fader drag runs inside a transaction. Saving in the middle of it would
    // record the half-done change as saved; after Undo the project would look
    // clean although its file has the dragged value (Codex review of PR #5).
    TempDir dir;
    ProjectDocument document;
    REQUIRE (document.saveAs (dir.path / "Song").wasOk());
    REQUIRE_FALSE (document.hasUnsavedChanges());

    auto& bus = document.getCommandBus();
    REQUIRE (bus.beginTransaction ("Drag").wasOk());
    CHECK_FALSE (document.hasUnsavedChanges());   // nothing applied yet

    REQUIRE (document.execute (std::make_unique<SetTempoCommand> (document.getSettingsForCommands(), 140.0)).wasOk());
    CHECK (document.hasUnsavedChanges());          // applied, not yet in the history

    CHECK (document.save().failed());
    CHECK (document.saveAs (dir.path / "Other").failed());
    CHECK (document.open (dir.path / "Song").failed());
    CHECK_FALSE (fs::exists (dir.path / "Other.aurora"));

    REQUIRE (bus.commitTransaction().wasOk());
    CHECK (document.hasUnsavedChanges());
    REQUIRE (document.save().wasOk());
    CHECK_FALSE (document.hasUnsavedChanges());

    REQUIRE (bus.undo().wasOk());
    CHECK (document.hasUnsavedChanges());          // file has 140, project now 120

    // New throws an open transaction away.
    REQUIRE (bus.beginTransaction ("Drag").wasOk());
    REQUIRE (document.execute (std::make_unique<SetTempoCommand> (document.getSettingsForCommands(), 150.0)).wasOk());
    document.createNew();
    CHECK_FALSE (bus.isInTransaction());
    CHECK_FALSE (document.hasUnsavedChanges());
}
