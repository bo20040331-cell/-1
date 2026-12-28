// SPDX-License-Identifier: AGPL-3.0-only
// M6a engine tests: the agent's tools on a real project (EditSession +
// ProjectDocument), from a typed sentence to one undoable change.

#include "aurora/agent/Agent.h"
#include "aurora/agent/DawTools.h"
#include "aurora/agent/PartWork.h"
#include "aurora/agent/RuleBasedIntentParser.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/MidiCommands.h"
#include "aurora/engine/TrackCommands.h"
#include "aurora/engine/testing/HostedAudio.h"
#include "aurora/project/ProjectCommands.h"
#include "EngineTestHost.h"
#include "EngineTestUtils.h"

#include <algorithm>
#include <set>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <vector>
#include <cstdlib>
#include <chrono>

using namespace aurora;
using agent::Json;
using Catch::Approx;

namespace
{
    struct Project
    {
        engine::EditSession session { tests::getEngineHost() };
        project::ProjectDocument document;
        agent::ToolRegistry tools;
        agent::Agent agent { tools, document.getCommandBus() };
        int lifecycleCalls = 0;

        Project()
        {
            agent::ProjectActions actions;
            actions.createNew = [this] { ++lifecycleCalls; return core::Result::ok(); };
            actions.open = [this] (const std::filesystem::path&) { ++lifecycleCalls; return core::Result::ok(); };
            actions.save = [this] (const std::optional<std::filesystem::path>&) { ++lifecycleCalls; return core::Result::ok(); };
            REQUIRE (agent::registerDawTools (tools, session, document, std::move (actions)).wasOk());
        }

        /** Parses, prepares and approves; returns the report. */
        agent::ExecutionReport run (const std::string& text)
        {
            agent::Plan plan;
            const auto parsed = agent::RuleBasedIntentParser().parse (text, tools, plan);
            INFO (text << ": " << parsed.getError());
            REQUIRE (parsed.wasOk());

            agent::PendingChange change;
            const auto prepared = agent.prepare (plan, change);
            INFO (prepared.getError());
            REQUIRE (prepared.wasOk());
            return agent.approve (std::move (change));
        }

        agent::Plan plan (const std::string& tool, const Json& args)
        {
            agent::Plan p;
            p.steps.push_back ({ tool, args, "" });
            return p;
        }

        Json readProject()
        {
            Json answer;
            REQUIRE (agent.read ("get_project", Json::object(), answer).wasOk());
            return answer;
        }
    };
}

TEST_CASE ("DAW tools: every tool has a spec AI clients can use", "[engine][agent]")
{
    Project p;
    const auto specs = p.tools.list();
    CHECK (specs.size() == 32);

    for (const auto* spec : specs)
    {
        CHECK_FALSE (spec->description.empty());
        CHECK (spec->inputSchema()["type"] == "object");
    }

    CHECK_FALSE (p.tools.find ("get_project")->spec.modifiesProject);
    CHECK (p.tools.find ("set_track_mute")->spec.modifiesProject);
    CHECK (p.tools.find ("set_instrument")->spec.modifiesProject);
    CHECK (p.tools.find ("duplicate_clip")->spec.modifiesProject);
    CHECK (p.tools.find ("add_midi_clip")->spec.modifiesProject);
    CHECK (p.tools.find ("add_notes")->spec.modifiesProject);
    CHECK (p.tools.find ("remove_notes")->spec.modifiesProject);
    CHECK (p.tools.find ("set_track_volume")->spec.modifiesProject);
    CHECK (p.tools.find ("set_track_pan")->spec.modifiesProject);
    CHECK (p.tools.find ("undo")->spec.requiresApproval);
    CHECK (p.tools.find ("redo")->spec.requiresApproval);
    CHECK (p.tools.find ("export_wav")->spec.requiresApproval);
    CHECK (p.tools.find ("import_audio")->spec.modifiesProject);
    CHECK_FALSE (p.tools.find ("get_clip_notes")->spec.modifiesProject);
}

TEST_CASE ("Project lifecycle actions use injected callbacks and protect unsaved work", "[engine][agent]")
{
    Project p;
    agent::PendingChange pending;
    for (const auto* name : { "new_project", "open_project", "save_project" })
    {
        Json args = Json::object();
        if (std::string (name) != "new_project") args["path"] = (std::filesystem::temp_directory_path() / "aurora-action-not-created.aurora").string();
        REQUIRE (p.agent.prepareAction (name, args, pending).wasOk());
        CHECK (p.agent.approve (std::move (pending)).succeeded);
    }
    CHECK (p.lifecycleCalls == 3);
    REQUIRE (p.agent.prepareAction ("open_project", Json { { "path", "relative-project" } }, pending).wasOk());
    CHECK_FALSE (p.agent.approve (std::move (pending)).succeeded);
    CHECK (p.agent.prepareAction ("save_project", Json { { "path", std::filesystem::temp_directory_path().string() } }, pending).failed()); // an existing location is never overwritten
    CHECK (p.lifecycleCalls == 3);
    const auto uniqueSuffix = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto appearsAfterPreview = std::filesystem::temp_directory_path()
                                     / ("aurora-save-action-appears-after-preview-" + std::to_string (uniqueSuffix));
    std::error_code pathError;
    REQUIRE_FALSE (std::filesystem::exists (appearsAfterPreview, pathError));
    REQUIRE (p.agent.prepareAction ("save_project", Json { { "path", appearsAfterPreview.string() } }, pending).wasOk());
    REQUIRE (std::filesystem::create_directory (appearsAfterPreview, pathError));
    CHECK_FALSE (p.agent.approve (std::move (pending)).succeeded);
    CHECK (p.lifecycleCalls == 3);
    std::filesystem::remove_all (appearsAfterPreview, pathError);
    REQUIRE (p.document.execute (std::make_unique<project::RenameProjectCommand> (p.document.getSettingsForCommands(), "Changed")).wasOk());
    CHECK (p.agent.prepareAction ("new_project", Json::object(), pending).failed());
    CHECK (p.agent.prepareAction ("open_project", Json { { "path", std::filesystem::temp_directory_path().string() } }, pending).failed());

    for (const auto* name : { "new_project", "open_project" })
    {
        Project changedAfterPreview;
        Json args = Json::object();
        if (std::string (name) == "open_project") args["path"] = std::filesystem::temp_directory_path().string();
        REQUIRE (changedAfterPreview.agent.prepareAction (name, args, pending).wasOk());
        REQUIRE (changedAfterPreview.document.execute (std::make_unique<project::RenameProjectCommand> (
            changedAfterPreview.document.getSettingsForCommands(), "Unsaved after preview")).wasOk());
        CHECK_FALSE (changedAfterPreview.agent.approve (std::move (pending)).succeeded);
        CHECK (changedAfterPreview.lifecycleCalls == 0);
    }
}

TEST_CASE ("Approved action tools execute without opening an undo transaction", "[engine][agent]")
{
    Project p;
    auto& bus = p.document.getCommandBus();
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (p.session)).wasOk());
    agent::PendingChange pending;
    REQUIRE (p.agent.prepareAction ("undo", Json::object(), pending).wasOk());
    const auto historyBefore = bus.getHistoryPosition();
    const auto report = p.agent.approve (std::move (pending));
    CHECK (report.succeeded);
    CHECK (report.action);
    CHECK (report.undoDescription == "Undid Add Track");
    CHECK (bus.getHistoryPosition() != historyBefore); // undo changes history position, action creates no additional step
    CHECK (bus.getNumUndoSteps() == 0);
    REQUIRE (p.agent.prepareAction ("redo", Json::object(), pending).wasOk());
    CHECK (p.agent.approve (std::move (pending)).succeeded);
    CHECK (bus.getNumUndoSteps() == 1);

    CHECK (p.agent.prepareAction ("redo", Json::object(), pending).failed()); // nothing left to redo
    REQUIRE (bus.beginTransaction ("test").wasOk());
    CHECK (p.agent.prepareAction ("undo", Json::object(), pending).failed());
    bus.rollbackTransaction();
}

TEST_CASE ("Undo and redo actions refuse while recording", "[engine][agent][record]")
{
    engine::testing::HostedAudio audio (tests::getEngineHost(), 44100.0, 512, 2);
    Project p;
    p.session.setRecordingFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("aurora-agent-action-recording"));
    juce::AudioBuffer<float> input (2, audio.getBlockSize());
    input.clear();
    audio.process (input);
    const auto inputs = p.session.getAudioInputs();
    REQUIRE_FALSE (inputs.empty());
    REQUIRE (p.session.startRecording (0).wasOk());
    for (const auto* name : { "undo", "redo" })
    {
        agent::PendingChange pending;
        const auto prepared = p.agent.prepareAction (name, Json::object(), pending);
        CHECK (prepared.failed());
        CHECK (prepared.getError().find ("recording") != std::string::npos);
    }
    (void) p.session.stopRecording();

    REQUIRE (p.document.getCommandBus().execute (std::make_unique<engine::AddTrackCommand> (p.session)).wasOk());
    agent::PendingChange pending;
    REQUIRE (p.agent.prepareAction ("undo", Json::object(), pending).wasOk());
    REQUIRE (p.session.startRecording (0).wasOk());
    const auto report = p.agent.approve (std::move (pending));
    CHECK_FALSE (report.succeeded);
    CHECK (report.error.find ("recording") != std::string::npos);
    (void) p.session.stopRecording();
}

TEST_CASE ("WAV action rejects unsafe target paths before rendering", "[engine][agent]")
{
    Project p;
    const auto* exportTool = p.tools.find ("export_wav");
    REQUIRE (exportTool != nullptr);
    const auto root = std::filesystem::temp_directory_path();
    std::string result;
    auto call = [&] (const std::string& path, const std::string& directory)
    {
        return exportTool->act (Json { { "path", path }, { "directory", directory } }, result);
    };
    CHECK (call ("relative.wav", root.string()).failed());
    CHECK (call ((root / "outside.wav").string(), (root / "missing-aurora-export-dir").string()).failed());
    CHECK (call ((root / "wrong.mp3").string(), root.string()).failed());
    tests::TempFolder temp;
    REQUIRE (temp.folder.createDirectory());
    auto existing = temp.folder.getChildFile ("aurora-existing.wav");
    REQUIRE (existing.replaceWithText ("keep this original WAV placeholder"));
    REQUIRE (existing.existsAsFile());
    CHECK (call (existing.getFullPathName().toStdString(), temp.folder.getFullPathName().toStdString()).failed());
    CHECK (existing.loadFileAsString() == "keep this original WAV placeholder");
    agent::PendingChange pending;
    CHECK (p.agent.prepareAction ("export_wav", Json { { "path", (root / "bad.mp3").string() }, { "directory", root.string() } }, pending).failed());
    CHECK (p.agent.prepareAction ("export_wav", Json { { "path", (root / "missing-aurora-export-dir" / "bad.wav").string() }, { "directory", (root / "missing-aurora-export-dir").string() } }, pending).failed());
    if (const auto* systemRoot = std::getenv ("SystemRoot"); systemRoot != nullptr)
        CHECK (call ((std::filesystem::path (systemRoot) / "aurora-rejected.wav").string(), systemRoot).failed());
}

TEST_CASE ("WAV directory containment handles roots and boundaries", "[engine][agent]")
{
#if defined (_WIN32)
    CHECK_FALSE (agent::isInsideDirectory (R"(D:\exports)", R"(C:\Windows)"));
    CHECK (agent::isInsideDirectory (R"(C:\Windows\Logs)", R"(C:\Windows)"));
    CHECK (agent::isInsideDirectory (R"(C:\Windows)", R"(C:\Windows)"));
    CHECK_FALSE (agent::isInsideDirectory (R"(C:\)", R"(C:\Windows)"));
#else
    CHECK (agent::isInsideDirectory ("/tmp/exports/logs", "/tmp/exports"));
    CHECK (agent::isInsideDirectory ("/tmp/exports", "/tmp/exports"));
    CHECK_FALSE (agent::isInsideDirectory ("/tmp", "/tmp/exports"));
#endif
}

TEST_CASE ("WAV action prepare rejects recording and transactions", "[engine][agent][record]")
{
    engine::testing::HostedAudio audio (tests::getEngineHost(), 44100.0, 512, 2);
    Project p;
    tests::TempFolder temp;
    REQUIRE (temp.folder.createDirectory());
    const auto path = temp.folder.getChildFile ("aurora-recording-export.wav").getFullPathName().toStdString();
    const auto directory = temp.folder.getFullPathName().toStdString();
    const Json args { { "path", path }, { "directory", directory } };
    agent::PendingChange pending;
    p.session.setRecordingFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("aurora-agent-export-recording"));
    juce::AudioBuffer<float> input (2, audio.getBlockSize());
    input.clear();
    audio.process (input);
    REQUIRE_FALSE (p.session.getAudioInputs().empty());
    REQUIRE (p.session.startRecording (0).wasOk());
    const auto recording = p.agent.prepareAction ("export_wav", args, pending);
    CHECK (recording.failed());
    CHECK (recording.getError().find ("recording") != std::string::npos);
    (void) p.session.stopRecording();
    REQUIRE (p.document.getCommandBus().beginTransaction ("test").wasOk());
    CHECK (p.agent.prepareAction ("export_wav", args, pending).failed());
    p.document.getCommandBus().rollbackTransaction();
}

TEST_CASE ("DAW tools: track volume and pan require approval and undo", "[engine][agent][mixer]")
{
    Project p;
    REQUIRE (p.run ("add a track").succeeded);
    agent::PendingChange pending;
    REQUIRE (p.agent.prepare (p.plan ("set_track_volume", { { "track", 1 }, { "db", -6.0 } }), pending).wasOk());
    REQUIRE (p.agent.approve (std::move (pending)).succeeded);
    CHECK (p.session.getAudioTracks()[0].volumeDb == Approx (-6.0f).margin (0.01));
    REQUIRE (p.agent.prepare (p.plan ("set_track_pan", { { "track", 1 }, { "pan", 0.5 } }), pending).wasOk());
    REQUIRE (p.agent.approve (std::move (pending)).succeeded);
    CHECK (p.session.getAudioTracks()[0].pan == Approx (0.5f).margin (0.01));
    REQUIRE (p.document.getCommandBus().undo().wasOk());
    CHECK (p.session.getAudioTracks()[0].pan == Approx (0.0f).margin (0.01));
    REQUIRE (p.document.getCommandBus().undo().wasOk());
    CHECK (p.session.getAudioTracks()[0].volumeDb == Approx (0.0f).margin (0.01));
}

TEST_CASE ("DAW tools: import_audio is an approved undoable command", "[engine][agent][audio]")
{
    Project p;
    tests::TempFolder temp;
    const auto wav = tests::writeSineWav (temp.folder.getChildFile ("mcp-import.wav"), 0.25);
    agent::PendingChange pending;
    REQUIRE (p.agent.prepare (p.plan ("import_audio", { { "path", engine::toUtf8 (wav) } }), pending).wasOk());
    REQUIRE (p.agent.approve (std::move (pending)).succeeded);
    REQUIRE (p.session.getAudioClips().size() == 1);
    REQUIRE (p.document.getCommandBus().undo().wasOk());
    CHECK (p.session.getAudioClips().empty());
}

TEST_CASE ("DAW tools: MIDI clip and note tools use approval and undoable commands", "[engine][agent][midi]")
{
    Project p;
    REQUIRE (p.run ("add an instrument track").succeeded);
    auto tracks = p.session.getAudioTracks();
    REQUIRE (tracks.size() == 1);
    agent::PendingChange pending;
    REQUIRE (p.agent.prepare (p.plan ("add_midi_clip", { { "track", 1 }, { "start_beat", 2.0 }, { "length_beats", 8.0 } }), pending).wasOk());
    REQUIRE (p.agent.approve (std::move (pending)).succeeded);
    auto clips = p.session.getMidiClips();
    REQUIRE (clips.size() == 1);
    const auto id = clips.front().clipId;
    REQUIRE (p.agent.prepare (p.plan ("add_notes", { { "clip_id", id }, { "pitch", 64 }, { "start_beat", 1.0 }, { "length_beats", 0.5 }, { "velocity", 91 } }), pending).wasOk());
    REQUIRE (p.agent.approve (std::move (pending)).succeeded);
    Json notes;
    REQUIRE (p.agent.read ("get_clip_notes", { { "clip_id", id } }, notes).wasOk());
    REQUIRE (notes.size() == 1);
    CHECK (notes[0]["pitch"] == 64);
    CHECK (notes[0]["start_beat"] == 1.0);
    CHECK (notes[0]["length_beats"] == 0.5);
    CHECK (notes[0]["velocity"] == 91);
    REQUIRE (p.agent.prepare (p.plan ("remove_notes", { { "clip_id", id }, { "pitch", 64 }, { "start_beat", 1.0 } }), pending).wasOk());
    REQUIRE (p.agent.approve (std::move (pending)).succeeded);
    REQUIRE (p.agent.read ("get_clip_notes", { { "clip_id", id } }, notes).wasOk());
    CHECK (notes.empty());
    REQUIRE (p.document.getCommandBus().undo().wasOk());
    REQUIRE (p.agent.read ("get_clip_notes", { { "clip_id", id } }, notes).wasOk());
    CHECK (notes.size() == 1);
    REQUIRE (notes.size() == 1);
    CHECK (notes[0]["pitch"] == 64);
    CHECK (notes[0]["start_beat"] == 1.0);
    CHECK (notes[0]["length_beats"] == 0.5);
    CHECK (notes[0]["velocity"] == 91);
}

TEST_CASE ("DAW tools: invalid inputs fail without changing the project", "[engine][agent]")
{
    Project p;
    REQUIRE (p.run ("add an audio track").succeeded);
    const auto undoSteps = p.document.getCommandBus().getNumUndoSteps();

    agent::PendingChange change;
    auto result = p.agent.prepare (p.plan ("set_track_volume", { { "track", 1 }, { "db", engine::EditSession::maxTrackVolumeDb + 1.0 } }), change);
    CHECK (result.failed());
    result = p.agent.prepare (p.plan ("set_track_pan", { { "track", 1 }, { "pan", 1.1 } }), change);
    CHECK (result.failed());
    CHECK (p.session.getAudioTracks()[0].volumeDb == Approx (0.0f).margin (0.01));
    CHECK (p.session.getAudioTracks()[0].pan == Approx (0.0f));
    result = p.agent.prepare (p.plan ("import_audio", { { "path", "missing-file.WAV" } }), change);
    CHECK (result.failed());
    CHECK (result.getError().find ("does not exist") != std::string::npos);
    result = p.agent.prepare (p.plan ("import_audio", { { "path", "unsupported.txt" } }), change);
    CHECK (result.failed());
    CHECK (result.getError().find ("supported extensions") != std::string::npos);

    REQUIRE (p.run ("add an instrument track").succeeded);
    REQUIRE (p.agent.prepare (p.plan ("add_midi_clip", { { "track", 2 }, { "start_beat", 0.0 }, { "length_beats", 4.0 } }), change).wasOk());
    REQUIRE (p.agent.approve (std::move (change)).succeeded);
    const auto clip = p.session.getMidiClips().front();
    const auto beforeMidi = p.session.getMidiClips();
    const auto beforeTracks = p.session.getAudioTracks();
    const auto stepsBeforeFailures = p.document.getCommandBus().getNumUndoSteps();

    result = p.agent.prepare (p.plan ("add_notes", { { "clip_id", 999999 }, { "pitch", 64 }, { "start_beat", 0.0 }, { "length_beats", 1.0 }, { "velocity", 91 } }), change);
    CHECK (result.failed());
    result = p.agent.prepare (p.plan ("add_notes", { { "clip_id", clip.clipId }, { "pitch", 64 }, { "start_beat", 3.5 }, { "length_beats", 1.0 }, { "velocity", 91 } }), change);
    CHECK (result.failed());
    CHECK (result.getError().find ("4.000000") != std::string::npos);
    result = p.agent.prepare (p.plan ("add_midi_clip", { { "track", 1 }, { "start_beat", 0.0 }, { "length_beats", 4.0 } }), change);
    CHECK (result.failed());

    CHECK (p.session.getMidiClips().size() == beforeMidi.size());
    CHECK (p.session.getMidiClips()[0].clipId == beforeMidi[0].clipId);
    CHECK (p.session.getMidiClips()[0].notes.empty());
    CHECK (p.session.getAudioClips().empty());
    CHECK (p.session.getAudioTracks().size() == beforeTracks.size());
    CHECK (p.document.getCommandBus().getNumUndoSteps() == stepsBeforeFailures);
    CHECK (stepsBeforeFailures == undoSteps + 2);   // added instrument track and MIDI clip
}

TEST_CASE ("DAW tools: set_instrument uses an undoable command", "[engine][agent][midi]")
{
    Project p;
    REQUIRE (p.run ("add an instrument track").succeeded);
    REQUIRE (p.run ("set track 1 to bass").succeeded);
    REQUIRE (p.session.getAudioTracks().size() == 1);
    CHECK (p.session.getAudioTracks()[0].instrumentPreset == "Bass");
    CHECK (p.document.getCommandBus().getUndoDescription().find ("Set Instrument") == 0);

    REQUIRE (p.document.getCommandBus().undo().wasOk());
    CHECK (p.session.getAudioTracks()[0].instrumentPreset == "Piano");
    REQUIRE (p.document.getCommandBus().redo().wasOk());
    CHECK (p.session.getAudioTracks()[0].instrumentPreset == "Bass");
}

TEST_CASE ("DAW tools: duplicate_clip repeats a clip in one undoable change", "[engine][agent][clips]")
{
    Project p;
    tests::TempFolder temp;
    const auto wav = tests::writeSineWav (temp.folder.getChildFile ("repeat.wav"), 0.5);
    REQUIRE (p.document.execute (std::make_unique<engine::AddTrackCommand> (p.session)).wasOk());
    REQUIRE (p.document.execute (std::make_unique<engine::AddTrackCommand> (p.session)).wasOk());
    const auto track = p.session.getAudioTracks()[1].trackId;
    REQUIRE (p.document.execute (std::make_unique<engine::ImportAudioClipCommand> (p.session, wav, 0.0, track)).wasOk());
    const auto original = p.session.getAudioClips()[0];
    const auto steps = p.document.getCommandBus().getNumUndoSteps();

    const auto report = p.run ("把第二轨的片段重复 4 次");
    REQUIRE (report.succeeded);
    CHECK (p.session.getAudioClips().size() == 5);
    CHECK (p.document.getCommandBus().getNumUndoSteps() == steps + 1);
    std::vector<double> starts;
    for (const auto& clip : p.session.getAudioClips())
        starts.push_back (clip.startSeconds);
    std::sort (starts.begin(), starts.end());
    REQUIRE (starts.size() == 5);
    for (std::size_t i = 0; i < starts.size(); ++i)
        CHECK (starts[i] == Approx ((double) i * 0.5).margin (0.01));

    REQUIRE (p.document.getCommandBus().undo().wasOk());
    REQUIRE (p.session.getAudioClips().size() == 1);
    CHECK (p.session.getAudioClips()[0].clipId == original.clipId);
    REQUIRE (p.document.getCommandBus().redo().wasOk());
    CHECK (p.session.getAudioClips().size() == 5);
}

TEST_CASE ("DAW tools: duplicate_clip addresses a MIDI clip by track sequence", "[engine][agent][midi]")
{
    Project p;
    auto trackCommand = std::make_unique<engine::AddTrackCommand> (p.session, -1, engine::TrackKind::instrument);
    auto* trackRaw = trackCommand.get();
    REQUIRE (p.document.execute (std::move (trackCommand)).wasOk());
    auto clipCommand = std::make_unique<engine::CreateMidiClipCommand> (p.session, trackRaw->getTrackId(), 0.0, 4.0);
    auto* clipRaw = clipCommand.get();
    REQUIRE (p.document.execute (std::move (clipCommand)).wasOk());
    REQUIRE (p.document.execute (std::make_unique<engine::AddNotesCommand> (p.session, clipRaw->getClipId(),
                                                                           std::vector { engine::MidiNoteInfo { 60, 0.0, 1.0, 100 } })).wasOk());
    const auto steps = p.document.getCommandBus().getNumUndoSteps();

    agent::PendingChange change;
    REQUIRE (p.agent.prepare (p.plan ("duplicate_clip", { { "track", 1 }, { "sequence", 1 }, { "times", 2 } }), change).wasOk());
    const auto report = p.agent.approve (std::move (change));
    REQUIRE (report.succeeded);
    auto clips = p.session.getMidiClips();
    REQUIRE (clips.size() == 3);
    std::sort (clips.begin(), clips.end(), [] (const auto& a, const auto& b) { return a.startBeat < b.startBeat; });
    CHECK (clips[0].startBeat == Approx (0.0));
    CHECK (clips[1].startBeat == Approx (4.0));
    CHECK (clips[2].startBeat == Approx (8.0));
    CHECK (clips[0].notes == clips[1].notes);
    CHECK (clips[0].notes == clips[2].notes);
    CHECK (p.document.getCommandBus().getNumUndoSteps() == steps + 1);

    REQUIRE (p.document.getCommandBus().undo().wasOk());
    CHECK (p.session.getMidiClips().size() == 1);
}

TEST_CASE ("DAW tools: one sentence becomes one undoable change", "[engine][agent]")
{
    Project p;

    agent::Plan plan;
    REQUIRE (agent::RuleBasedIntentParser().parse ("加两条乐器轨，然后把第二轨静音，速度设为 90", p.tools, plan).wasOk());
    agent::PendingChange change;
    REQUIRE (p.agent.prepare (plan, change).wasOk());
    CHECK (change.isCheckedWhenRun (2));   // track 2 does not exist yet
    CHECK_FALSE (change.isCheckedWhenRun (3));
    CHECK (p.session.getAudioTracks().empty());   // preparing changes nothing

    const auto report = p.agent.approve (std::move (change));
    REQUIRE (report.succeeded);
    CHECK (report.stepsApplied == 4);

    const auto tracks = p.session.getAudioTracks();
    REQUIRE (tracks.size() == 2);
    CHECK (tracks[0].instrument);
    CHECK (tracks[1].instrument);
    CHECK_FALSE (tracks[0].muted);
    CHECK (tracks[1].muted);
    CHECK (p.document.getSettings().tempoBpm == Approx (90.0));

    auto& bus = p.document.getCommandBus();
    CHECK (bus.getNumUndoSteps() == 1);
    CHECK (bus.getUndoDescription().rfind ("AI: ", 0) == 0);

    REQUIRE (p.agent.undoLastChange().wasOk());
    CHECK (p.session.getAudioTracks().empty());
    CHECK (p.document.getSettings().tempoBpm == Approx (120.0));

    REQUIRE (bus.redo().wasOk());
    CHECK (p.session.getAudioTracks().size() == 2);
    CHECK (p.session.getAudioTracks()[1].muted);
}

TEST_CASE ("DAW tools: get_project describes the project", "[engine][agent]")
{
    Project p;
    REQUIRE (p.run ("add an audio track and add an instrument track").succeeded);
    REQUIRE (p.run ("solo track 2").succeeded);

    const auto j = p.readProject();
    CHECK (j["name"] == "Untitled");
    CHECK (j["tempo_bpm"] == 120.0);
    CHECK (j["time_signature"] == "4/4");
    CHECK (j["master_volume_db"] == 0.0);
    REQUIRE (j["tracks"].size() == 2);
    CHECK (j["tracks"][0]["track"] == 1);
    CHECK (j["tracks"][0]["name"] == "Track 1");
    CHECK (j["tracks"][0]["kind"] == "audio");
    CHECK (j["tracks"][0]["instrument"] == "");
    CHECK (j["tracks"][1]["kind"] == "instrument");
    CHECK (j["tracks"][1]["instrument"] == "Piano");
    CHECK (j["tracks"][1]["solo"] == true);
    CHECK (j["tracks"][1]["midi_clips"] == 0);
}

TEST_CASE ("DAW tools: relative changes start from the current value and stay in range", "[engine][agent]")
{
    Project p;

    REQUIRE (p.run ("总音量调小 4 dB").succeeded);
    CHECK (p.session.getMasterVolumeDb() == Approx (-4.0f));
    REQUIRE (p.run ("总音量调小 4 dB").succeeded);
    CHECK (p.session.getMasterVolumeDb() == Approx (-8.0f));
    REQUIRE (p.run ("总音量调大 30 dB").succeeded);
    CHECK (p.session.getMasterVolumeDb() == Approx (engine::EditSession::maxMasterVolumeDb));   // clamped

    REQUIRE (p.run ("速度放慢 20").succeeded);
    CHECK (p.document.getSettings().tempoBpm == Approx (100.0));

    REQUIRE (p.run ("拍号改成 6/8").succeeded);
    CHECK (p.document.getSettings().timeSignature == project::TimeSignature { 6, 8 });

    REQUIRE (p.run ("把项目改名为“夏天”").succeeded);
    CHECK (p.document.getSettings().name == "夏天");
}

TEST_CASE ("DAW tools: tracks by name, and clear errors for missing tracks", "[engine][agent]")
{
    Project p;
    REQUIRE (p.run ("加两条轨").succeeded);

    agent::PendingChange change;
    REQUIRE (p.agent.prepare (p.plan ("set_track_mute", { { "track_name", "track 2" }, { "muted", true } }), change).wasOk());
    REQUIRE (p.agent.approve (std::move (change)).succeeded);
    CHECK (p.session.getAudioTracks()[1].muted);

    const auto noTrack = p.agent.prepare (p.plan ("delete_track", { { "track", 5 } }), change);
    REQUIRE (noTrack.failed());
    CHECK (noTrack.getError().find ("no track 5") != std::string::npos);

    CHECK (p.agent.prepare (p.plan ("delete_track", { { "track_name", "Vocal" } }), change).failed());
    CHECK (p.agent.prepare (p.plan ("set_tempo", { { "bpm", 5 } }), change).failed());              // below 20 BPM
    CHECK (p.agent.prepare (p.plan ("set_time_signature", { { "numerator", 3 }, { "denominator", 5 } }), change).failed());
    CHECK (p.session.getAudioTracks().size() == 2);

    REQUIRE (p.run ("删除第一轨").succeeded);
    REQUIRE (p.session.getAudioTracks().size() == 1);
    CHECK (p.session.getAudioTracks()[0].muted);   // the old track 2 is left
}

TEST_CASE ("DAW tools: a failing step rolls back the earlier ones", "[engine][agent]")
{
    Project p;
    REQUIRE (p.run ("add a track").succeeded);

    // Step 2 deletes the only track; step 3 is built when it runs, finds no
    // track 1 any more and fails, and everything is put back.
    agent::Plan plan;
    plan.steps = { { "set_tempo", { { "bpm", 140 } }, "" },
                   { "delete_track", { { "track", 1 } }, "" },
                   { "set_track_mute", { { "track", 1 }, { "muted", true } }, "" } };

    agent::PendingChange change;
    REQUIRE (p.agent.prepare (plan, change).wasOk());

    const auto report = p.agent.approve (std::move (change));
    CHECK_FALSE (report.succeeded);
    CHECK (report.failedStep == 2);
    CHECK (report.error.find ("Step 3") != std::string::npos);
    CHECK (p.document.getSettings().tempoBpm == Approx (120.0));
    CHECK (p.session.getAudioTracks().size() == 1);
    CHECK (p.document.getCommandBus().getNumUndoSteps() == 1);   // only "add a track"
}

TEST_CASE ("DAW tools: a whole part is written in one undoable step", "[engine][agent][midi]")
{
    Project p;
    REQUIRE (p.run ("add an instrument track").succeeded);
    const auto apply = [&p] (const std::string& tool, const Json& args)
    {
        agent::PendingChange change;
        const auto prepared = p.agent.prepare (p.plan (tool, args), change);
        INFO (prepared.getError());
        return prepared.wasOk() && p.agent.approve (std::move (change)).succeeded;
    };

    REQUIRE (apply ("write_midi_clip", { { "track", 1 }, { "start_beat", 4 }, { "length_beats", 8 }, { "name", "Hook" }, { "notes", "60:0:1 64:1.5:0.5:90  67:7:1" } }));
    auto clips = p.session.getMidiClips();
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].startBeat == Approx (4.0));
    CHECK (clips[0].name == "Hook");
    REQUIRE (clips[0].notes.size() == 3);
    CHECK (clips[0].notes[1].pitch == 64);
    CHECK (clips[0].notes[1].startBeat == Approx (1.5));
    CHECK (clips[0].notes[1].velocity == 90);

    auto& bus = p.document.getCommandBus();
    REQUIRE (bus.undo().wasOk());
    CHECK (p.session.getMidiClips().empty());
    REQUIRE (bus.redo().wasOk());
    REQUIRE (p.session.getMidiClips().size() == 1);
    CHECK (p.session.getMidiClips()[0].notes.size() == 3);

    // Nonsense changes nothing.
    for (const auto* notes : { "", "60", "60:0", "60:0:1:90:1", "60:x:1", "128:0:1", "60:-1:1", "60:0:0", "60.5:0:1", "60:0:1:0", "60:7.5:1", "60:0:1 60:0:1", "60:0:1:" })
    {
        INFO (notes);
        CHECK_FALSE (apply ("write_midi_clip", { { "track", 1 }, { "start_beat", 0 }, { "length_beats", 8 }, { "notes", notes } }));
        CHECK (p.session.getMidiClips().size() == 1);
    }

    // Cut, move, delete by the ID that get_project gives.
    const auto id = p.readProject()["midi_clips"][0]["clip_id"];
    CHECK_FALSE (apply ("split_clip", { { "clip_id", id }, { "beat", 2 } }));      // outside the clip
    REQUIRE (apply ("split_clip", { { "clip_id", id }, { "beat", 6 } }));
    clips = p.session.getMidiClips();
    REQUIRE (clips.size() == 2);
    REQUIRE (apply ("move_clip", { { "clip_id", id }, { "start_beat", 20 } }));
    CHECK (p.session.findMidiClip (id.get<engine::ClipId>())->startBeat == Approx (20.0));
    CHECK_FALSE (apply ("move_clip", { { "clip_id", id } }));
    REQUIRE (apply ("delete_clip", { { "clip_id", id } }));
    CHECK (p.session.getMidiClips().size() == 1);
    CHECK_FALSE (apply ("delete_clip", { { "clip_id", id } }));
    REQUIRE (bus.undo().wasOk());
    CHECK (p.session.getMidiClips().size() == 2);
}

TEST_CASE ("DAW tools: patterns repeat, and a stretch can go silent and come back", "[engine][agent]")
{
    Project p;
    REQUIRE (p.run ("add an instrument track").succeeded);
    REQUIRE (p.run ("add an instrument track").succeeded);
    const auto apply = [&p] (const std::string& tool, const Json& args)
    {
        agent::PendingChange change;
        const auto prepared = p.agent.prepare (p.plan (tool, args), change);
        INFO (prepared.getError());
        return prepared.wasOk() && p.agent.approve (std::move (change)).succeeded;
    };
    /** Start beats heard on a track, as the player would count them. */
    const auto heard = [&p] (int track)
    {
        std::vector<double> beats;
        for (const auto& c : p.session.getMidiClips())
            for (const auto& n : c.notes)
                if (c.trackIndex + 1 == track && n.startBeat >= c.contentStartBeat - 1.0e-6 && n.startBeat < c.contentEndBeat - 1.0e-6)
                    beats.push_back (std::round ((c.startBeat + n.startBeat - c.contentStartBeat) * 1000.0) / 1000.0);
        std::sort (beats.begin(), beats.end());
        return beats;
    };

    // Four notes written once fill ten beats: two and a half times. The long note is cut where the pattern begins again.
    REQUIRE (apply ("write_midi_clip", { { "track", 1 }, { "start_beat", 4 }, { "length_beats", 10 }, { "repeat_beats", 4 }, { "notes", "36:0:1 38:1:1 36:2:1 38:3:9" } }));
    CHECK (heard (1) == std::vector<double> { 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 });
    for (const auto& n : p.session.getMidiClips()[0].notes) CHECK (n.lengthBeats == Approx (1.0));
    CHECK_FALSE (apply ("write_midi_clip", { { "track", 1 }, { "start_beat", 40 }, { "length_beats", 8 }, { "repeat_beats", 4 }, { "notes", "36:4:1" } }));
    CHECK_FALSE (apply ("write_midi_clip", { { "track", 1 }, { "start_beat", 40 }, { "length_beats", 1000000 }, { "repeat_beats", 1 }, { "notes", "36:0:1" } }));
    CHECK (p.session.getMidiClips().size() == 1);

    // Only the drums stop for two beats and come back; the other track goes on.
    REQUIRE (apply ("write_midi_clip", { { "track", 2 }, { "start_beat", 0 }, { "length_beats", 16 }, { "repeat_beats", 4 }, { "notes", "60:0:4" } }));
    REQUIRE (apply ("silence_range", { { "track", 1 }, { "from_beat", 7 }, { "to_beat", 9 } }));
    CHECK (heard (1) == std::vector<double> { 4, 5, 6, 9, 10, 11, 12, 13 });
    CHECK (heard (2) == std::vector<double> { 0, 4, 8, 12 });
    const auto ids = [&p] { std::set<engine::ClipId> all; for (const auto& c : p.session.getMidiClips()) all.insert (c.clipId); return all; };
    const auto afterFirst = ids();

    // One undo step, and redo gives the same clips again.
    auto& bus = p.document.getCommandBus();
    REQUIRE (bus.undo().wasOk());
    CHECK (heard (1).size() == 10);
    CHECK (p.session.getMidiClips().size() == 2);
    REQUIRE (bus.redo().wasOk());
    CHECK (heard (1).size() == 8);
    CHECK (ids() == afterFirst);

    // Everybody stops, also across several clips and clip ends; a clip inside goes away whole.
    REQUIRE (apply ("silence_range", { { "from_beat", 8 }, { "to_beat", 200 } }));
    CHECK (heard (1) == std::vector<double> { 4, 5, 6 });
    CHECK (heard (2) == std::vector<double> { 0, 4 });
    for (int i = 0; i < 2; ++i)
    {
        REQUIRE (bus.undo().wasOk());
        CHECK (ids() == afterFirst);
        CHECK (heard (2).size() == 4);
        REQUIRE (bus.redo().wasOk());
        CHECK (heard (1).size() == 3);
    }

    // Nothing there, or the wrong way round: nothing changes.
    CHECK_FALSE (apply ("silence_range", { { "from_beat", 100 }, { "to_beat", 104 } }));
    CHECK_FALSE (apply ("silence_range", { { "from_beat", 6 }, { "to_beat", 4 } }));
    CHECK_FALSE (apply ("silence_range", { { "track", 9 }, { "from_beat", 0 }, { "to_beat", 4 } }));
    CHECK (heard (1).size() == 3);
}

TEST_CASE ("DAW tools: only undoable and harmless steps may run unasked", "[engine][agent]")
{
    Project p;
    for (const auto* spec : p.tools.list())
    {
        INFO (spec->name);
        const bool always = spec->name == "export_wav" || spec->name == "new_project" || spec->name == "open_project" || spec->name == "save_project"
                            || spec->name == "get_project" || spec->name == "get_clip_notes" || spec->name == "get_notes" || spec->name == "listen_back";
        CHECK (agent::mayRunUnasked (p.plan (spec->name, Json::object()), p.tools) == ! always);
    }
    CHECK_FALSE (agent::mayRunUnasked ({}, p.tools));
    CHECK_FALSE (agent::mayRunUnasked (p.plan ("no_such_tool", Json::object()), p.tools));
    auto mixed = p.plan ("set_tempo", { { "bpm", 90 } });
    mixed.steps.push_back ({ "save_project", Json::object(), "" });
    CHECK_FALSE (agent::mayRunUnasked (mixed, p.tools));
}

TEST_CASE ("DAW tools: one call reads the mix and everybody's notes", "[engine][agent]")
{
    Project p;
    const auto apply = [&p] (const char* tool, Json args)
    {
        agent::PendingChange change;
        return p.agent.prepare (p.plan (tool, std::move (args)), change).wasOk() && p.agent.approve (std::move (change)).succeeded;
    };
    REQUIRE (apply ("add_track", { { "kind", "instrument" } }));
    REQUIRE (apply ("add_track", { { "kind", "instrument" } }));
    REQUIRE (apply ("write_midi_clip", { { "track", 1 }, { "start_beat", 8 }, { "length_beats", 8 }, { "notes", "62:4:1 60:1.5:1" } }));
    REQUIRE (apply ("write_midi_clip", { { "track", 2 }, { "start_beat", 0 }, { "length_beats", 4 }, { "notes", "40:0:2:90" } }));
    REQUIRE (apply ("set_track_volume", { { "track", 2 }, { "db", -7.5 } }));
    REQUIRE (apply ("set_track_pan", { { "track", 2 }, { "pan", 0.25 } }));

    Json project;
    REQUIRE (p.agent.read ("get_project", Json::object(), project).wasOk());
    CHECK (project["chords"].empty());   // one note at a time says no chord
    CHECK (project["unsaved_changes"] == true);
    CHECK (project["saved_before"] == false);
    CHECK (project["tracks"][1]["volume_db"] == -7.5);
    CHECK (project["tracks"][1]["pan"] == 0.25);
    CHECK (project["tracks"][1]["output"] == "Master");
    CHECK (project["tracks"][1]["effects"] == Json::array());

    Json notes;
    REQUIRE (p.agent.read ("get_notes", Json::object(), notes).wasOk());
    REQUIRE (notes["tracks"].size() == 2);
    CHECK (notes["tracks"][0]["notes"][0] == Json::array ({ 60, 9.5, 1.0, 100 }));   // in time order
    CHECK (notes["tracks"][0]["notes"][1][0] == 62);
    CHECK (notes["tracks"][1]["notes"].size() == 1);

    REQUIRE (p.agent.read ("get_notes", { { "from_beat", 0 }, { "to_beat", 8 } }, notes).wasOk());
    CHECK (notes["tracks"].size() == 1);
    REQUIRE (p.agent.read ("get_notes", { { "track", 1 } }, notes).wasOk());
    CHECK (notes["tracks"].size() == 1);
    CHECK (p.agent.read ("get_notes", { { "from_beat", 8 }, { "to_beat", 8 } }, notes).failed());
}

TEST_CASE ("DAW tools: the project says where its chords change", "[engine][agent][chords]")
{
    Project p;
    const auto apply = [&p] (const char* tool, Json args)
    {
        agent::PendingChange change;
        return p.agent.prepare (p.plan (tool, std::move (args)), change).wasOk() && p.agent.approve (std::move (change)).succeeded;
    };
    REQUIRE (apply ("add_track", { { "kind", "instrument" } }));
    REQUIRE (apply ("add_track", { { "kind", "instrument" } }));
    REQUIRE (apply ("set_instrument", { { "track", 2 }, { "instrument", "drum_kit" } }));
    REQUIRE (apply ("write_midi_clip", { { "track", 1 }, { "start_beat", 4 }, { "length_beats", 8 }, { "notes", "57:0:4 60:0:4 64:0:4 53:4:4 57:4:4 60:4:4" } }));
    REQUIRE (apply ("write_midi_clip", { { "track", 2 }, { "start_beat", 0 }, { "length_beats", 12 }, { "notes", "36:0:4 38:0:4 42:0:4" } }));   // drums are no chord

    Json project;
    REQUIRE (p.agent.read ("get_project", Json::object(), project).wasOk());
    REQUIRE (project["chords"].size() == 2);
    CHECK (project["chords"][0][0] == 4.0);
    CHECK (project["chords"][0][1] == "Am");
    CHECK (project["chords"][1][0] == 8.0);
    CHECK (project["chords"][1][1] == "F");

    REQUIRE (apply ("set_track_mute", { { "track", 1 }, { "muted", true } }));
    REQUIRE (p.agent.read ("get_project", Json::object(), project).wasOk());
    CHECK (project["chords"].empty());
}

TEST_CASE ("DAW tools: listening back needs something that was played", "[engine][agent][listen]")
{
    Project p;
    auto& history = tests::getEngineHost().getOutputHistory();
    history.clear();
    Json heard;
    CHECK (p.agent.read ("listen_back", Json::object(), heard).failed());

    history.prepare (48000.0);
    std::vector<float> block (480);
    for (int b = 0; b < 400; ++b)   // four seconds of A minor
    {
        for (std::size_t i = 0; i < block.size(); ++i)
        {
            const auto t = (b * 480.0 + static_cast<double> (i)) / 48000.0;
            block[i] = static_cast<float> (0.15 * (std::sin (t * 6.283185307 * 220.0) + std::sin (t * 6.283185307 * 261.63) + std::sin (t * 6.283185307 * 329.63)));
        }
        history.push (block.data(), block.data(), block.size());
    }
    const auto started = std::chrono::steady_clock::now();
    REQUIRE (p.agent.read ("listen_back", { { "seconds", 20 } }, heard).wasOk());
    WARN ("listen_back of 4 s took " << std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count() << " s");
    CHECK (heard["seconds"] == 4.0);
    REQUIRE (heard["chords_heard"].size() >= 1);
    CHECK (heard["chords_heard"][0]["chord"] == "Am");
    CHECK_FALSE (heard.contains ("to_beat"));   // not playing
    CHECK (p.agent.read ("listen_back", { { "seconds", 500 } }, heard).failed());
    history.clear();
}

TEST_CASE ("DAW tools: AIs that play along see the playhead, how far each track is written, and can name their track", "[engine][agent]")
{
    Project p;
    const auto apply = [&p] (const char* tool, Json args)
    {
        agent::PendingChange change;
        return p.agent.prepare (p.plan (tool, std::move (args)), change).wasOk() && p.agent.approve (std::move (change)).succeeded;
    };
    REQUIRE (apply ("add_track", { { "kind", "instrument" } }));
    REQUIRE (apply ("write_midi_clip", { { "track", 1 }, { "start_beat", 224 }, { "length_beats", 32 }, { "notes", "60:1.5:1" } }));

    Json project;
    REQUIRE (p.agent.read ("get_project", Json::object(), project).wasOk());
    CHECK (project["playing"] == false);
    CHECK (project["playhead_beat"] == 0.0);
    CHECK (project["tracks"][0]["written_until_beat"] == 256.0);
    CHECK (project["midi_clips"][0]["start_beat"] == 224.0);
    CHECK (project["midi_clips"][0]["length_beats"] == 32.0);

    Json notes;
    REQUIRE (p.agent.read ("get_clip_notes", { { "clip_id", project["midi_clips"][0]["clip_id"] } }, notes).wasOk());
    CHECK (notes[0]["start_beat"] == 1.5);
    CHECK (notes[0]["project_beat"] == 225.5);

    const auto before = p.session.getAudioTracks()[0].name;
    REQUIRE (apply ("rename_track", { { "track", 1 }, { "name", " GPT 貝斯 " } }));
    CHECK (p.session.getAudioTracks()[0].name == "GPT 貝斯");
    REQUIRE (p.document.getCommandBus().undo().wasOk());
    CHECK (p.session.getAudioTracks()[0].name == before);
    CHECK_FALSE (apply ("rename_track", { { "track", 1 }, { "name", "  " } }));
    CHECK_FALSE (apply ("rename_track", { { "track", 1 }, { "name", std::string (61, 'x') } }));
    CHECK_FALSE (apply ("rename_track", { { "track", 9 }, { "name", "x" } }));
}

//==============================================================================
// Aurora writes a part, looks at it again, and tries another way (PartWork).

namespace
{
    struct Workshop : Project
    {
        agent::parts::Listen ears = [this] (int track, double from, double to) -> double
        {
            ++listened;
            const auto tracks = session.getAudioTracks();
            return session.measureTrackPeak (tracks.at (static_cast<std::size_t> (track) - 1).trackId, session.beatsToSeconds (from), session.beatsToSeconds (to));
        };
        int listened = 0;

        agent::parts::Outcome work (const std::string& text, const agent::parts::Listen& listen)
        {
            const auto before = readProject();
            const auto wish = agent::parts::read (text, before);
            INFO (text << " " << wish.question);
            REQUIRE (wish.goal);
            agent::PendingChange change;
            const auto r = agent.prepare (agent::parts::plan (*wish.goal, before, 0), change);
            INFO (r.getError());
            REQUIRE (r.wasOk());
            for (const auto& line : change.describeSteps())
                CHECK (line.size() < 200);
            return agent::parts::workUntilRight (agent, *wish.goal, std::move (change), listen);
        }
    };
}

TEST_CASE ("A written part is right, in time and heard, and one undo takes it away", "[agent][parts][engine]")
{
    for (const auto* text : { "写 C G Am F 的和弦加鼓", "写八小节 Bb F Gm Eb 的和弦", "写 Dm7 G7 Cmaj7 的和弦", "写两小节 C G Am F 的和弦", "写A小调的和弦加鼓，速度 90",
                              "来一段舞曲的鼓", "写一段慢歌的鼓", "写一段爵士和弦", "用电钢琴写 32 小节和弦", "写 F# B C#7 G#m 的和弦", "写和弦 BEmAbDbm7" })
    {
        Workshop w;
        const auto before = w.readProject();
        const auto done = w.work (text, w.ears);
        INFO (text << "\n" << done.text);
        CHECK (done.good);
        CHECK (done.attempts == 1);
        CHECK (w.listened > 0);
        REQUIRE (w.agent.undoLastChange().wasOk());
        CHECK (w.readProject().at ("tracks") == before.at ("tracks"));
        CHECK (w.readProject().at ("tempo_bpm") == before.at ("tempo_bpm"));
    }
}

TEST_CASE ("Parts are right in other time signatures", "[agent][parts][engine]")
{
    for (const auto* signature : { "3/4", "6/8", "5/4", "7/8", "2/4", "12/8" })
    {
        Workshop w;
        const auto sig = std::string (signature);
        const auto slash = sig.find ('/');
        agent::PendingChange change;
        REQUIRE (w.agent.prepare (w.plan ("set_time_signature", { { "numerator", std::stoi (sig.substr (0, slash)) }, { "denominator", std::stoi (sig.substr (slash + 1)) } }), change).wasOk());
        REQUIRE (w.agent.approve (std::move (change)).succeeded);
        const auto done = w.work ("写 C G Am F 的和弦加鼓", w.ears);
        INFO (signature << "\n" << done.text);
        CHECK (done.good);
    }
}

TEST_CASE ("Written chords and drums together do not clip, whatever plays them", "[agent][parts][engine]")
{
    for (const auto* text : { "写 Cmaj7 G7 Am7 Fmaj7 的和弦加鼓", "用电钢琴写 Cmaj7 G7 Am7 Fmaj7 的和弦加舞曲的鼓", "用铺底写 C G Am F 的和弦加鼓", "用拨弦写 C G Am F 的和弦加鼓" })
    {
        Workshop w;
        const auto done = w.work (text, w.ears);
        INFO (text << "\n" << done.text);
        CHECK (done.good);
        CHECK (done.attempts == 1);
        const auto chords = w.ears (1, 0.0, 16.0), drums = w.ears (2, 0.0, 16.0);
        CHECK (chords + drums < 1.0);
        CHECK (chords > 0.1);   // and not whispering either
        CHECK (drums > 0.2);
    }
}

TEST_CASE ("A part that is too loud is taken back and written quieter", "[agent][parts][engine]")
{
    Workshop w;
    int calls = 0;
    const auto done = w.work ("写 C G Am F 的和弦", [&] (int t, double a, double b) { return ++calls <= 1 ? 2.1 : w.ears (t, a, b); });
    INFO (done.text);
    CHECK (done.good);
    CHECK (done.attempts == 2);
    CHECK (done.text.find ("太大声") != std::string::npos);
    CHECK (w.readProject().at ("tracks").at (0).at ("volume_db").get<double>() < -16.0);
}

TEST_CASE ("A silent attempt is taken back and written another way", "[agent][parts][engine]")
{
    Workshop w;
    int calls = 0;
    const auto done = w.work ("写 C G Am F 的和弦", [&] (int t, double a, double b) { return ++calls <= 1 ? 0.0 : w.ears (t, a, b); });
    INFO (done.text);
    CHECK (done.good);
    CHECK (done.attempts == 2);
    CHECK (done.text.find ("前面 1 次不对") != std::string::npos);
    CHECK (w.readProject().at ("tracks").size() == 1);   // not one from each attempt
}

TEST_CASE ("After three failures the project is as it was, and Aurora says so", "[agent][parts][engine]")
{
    Workshop w;
    const auto before = w.readProject();
    const auto done = w.work ("写 C G Am F 的和弦加鼓，速度 90", [] (int, double, double) { return 0.0; });
    CHECK_FALSE (done.good);
    CHECK_FALSE (done.changed);
    CHECK (done.attempts == agent::parts::maxAttempts);
    CHECK (done.text.find ("没有声音") != std::string::npos);
    auto after = w.readProject();
    CHECK (after.at ("tracks") == before.at ("tracks"));
    CHECK (after.at ("tempo_bpm") == before.at ("tempo_bpm"));
}

TEST_CASE ("The check finds wrong notes, not only silence", "[agent][parts][engine]")
{
    Workshop w;
    const auto goal = *agent::parts::read ("写 C G Am F 的和弦加鼓", w.readProject()).goal;
    auto wrong = goal;
    wrong.chords[2] = { 2, theory::ChordQuality::minor };   // Dm where Am was asked for
    const auto apply = [&] (const agent::Plan& p)
    {
        agent::PendingChange change;
        REQUIRE (w.agent.prepare (p, change).wasOk());
        REQUIRE (w.agent.approve (std::move (change)).succeeded);
    };
    const auto bad = [&] (int track)
    {
        std::string text;
        for (const auto& f : agent::parts::check (goal, w.agent, track, w.ears))
            if (! f.good) text += f.text + "\n";
        return text;
    };

    apply (agent::parts::plan (wrong, w.readProject(), 0));
    CHECK (bad (1).find ("第 3 小节该是 Am，写出来却是 Dm") != std::string::npos);

    // Notes off the beat, a missing kick, an empty track, a track that is not there.
    apply (agent::parts::plan (goal, w.readProject(), 0));
    REQUIRE (bad (3).empty());
    const auto clips = w.readProject().at ("midi_clips");
    const auto drums = clips.at (3).at ("clip_id");
    apply (w.plan ("remove_notes", { { "clip_id", drums }, { "pitch", 36 }, { "start_beat", 4.0 } }));
    CHECK (bad (3).find ("第一拍没有大鼓") != std::string::npos);
    apply (w.plan ("add_notes", { { "clip_id", drums }, { "pitch", 36 }, { "start_beat", 4.0 }, { "length_beats", 0.25 }, { "velocity", 100 } }));
    REQUIRE (bad (3).empty());
    apply (w.plan ("add_notes", { { "clip_id", clips.at (2).at ("clip_id") }, { "pitch", 60 }, { "start_beat", 1.3 }, { "length_beats", 0.25 }, { "velocity", 100 } }));
    CHECK (bad (3).find ("不在拍子上") != std::string::npos);
    apply (w.plan ("set_track_mute", { { "track", 4 }, { "muted", true } }));
    CHECK (bad (3).find ("鼓没有声音") != std::string::npos);
    CHECK (bad (9).find ("没有写进去") != std::string::npos);
}

TEST_CASE ("Another track's solo is explained, not blamed on the part", "[agent][parts][engine]")
{
    Workshop w;
    REQUIRE (w.run ("加一条音轨").succeeded);
    agent::PendingChange change;
    REQUIRE (w.agent.prepare (w.plan ("set_track_solo", { { "track", 1 }, { "solo", true } }), change).wasOk());
    REQUIRE (w.agent.approve (std::move (change)).succeeded);
    const auto done = w.work ("写一段鼓", w.ears);
    INFO (done.text);
    CHECK (done.good);
    CHECK (done.text.find ("独奏") != std::string::npos);
}

TEST_CASE ("A preview that no longer fits writes nothing", "[agent][parts][engine]")
{
    Workshop w;
    const auto goal = *agent::parts::read ("写一段鼓", w.readProject()).goal;
    agent::PendingChange old, other;
    REQUIRE (w.agent.prepare (agent::parts::plan (goal, w.readProject(), 0), old).wasOk());
    REQUIRE (w.agent.prepare (w.plan ("set_tempo", { { "bpm", 77 } }), other).wasOk());
    REQUIRE (w.agent.approve (std::move (other)).succeeded);
    const auto done = agent::parts::workUntilRight (w.agent, goal, std::move (old), w.ears);
    CHECK_FALSE (done.good);
    CHECK (done.attempts == 0);
    CHECK (w.readProject().at ("tracks").empty());
    CHECK (w.readProject().at ("tempo_bpm") == 77.0);
}
