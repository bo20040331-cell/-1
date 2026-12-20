// SPDX-License-Identifier: AGPL-3.0-only
// Engine tests: EditSession and ImportAudioClipCommand against a real
// Tracktion Engine. Audio is checked by rendering the Edit offline, so no
// audio device is needed.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/TrackCommands.h"
#include "EngineTestHost.h"
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectDocument.h"
#include "aurora/project/ProjectFile.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>

using namespace aurora;
using Catch::Approx;

namespace
{
    engine::EngineHost& getHost()   { return tests::getEngineHost(); }

    /** Temporary folder, deleted at the end of the test. */
    struct TempFolder
    {
        TempFolder()  { folder.createDirectory(); }
        ~TempFolder() { folder.deleteRecursively(); }
        juce::File folder = juce::File::createTempFile ("aurora-engine-test");
    };

    juce::File writeSineWav (const juce::File& file, double seconds, float amplitude = 0.5f)
    {
        constexpr double sampleRate = 44100.0;
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto v = amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * i / sampleRate);
            buffer.setSample (0, i, v);
            buffer.setSample (1, i, v);
        }

        REQUIRE (file.getParentDirectory().createDirectory());
        juce::WavAudioFormat wav;
        auto stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sampleRate, 2, 16, {}, 0));
        REQUIRE (writer != nullptr);
        stream.release();   // owned by the writer
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        return file;
    }

    float renderPeak (engine::EditSession& session, double endSeconds)
    {
        return session.measureOutputPeak (0.0, endSeconds);
    }
}

TEST_CASE ("EditSession starts empty", "[engine]")
{
    engine::EditSession session (getHost());

    CHECK (session.getNumAudioTracks() == 0);
    CHECK (session.getAudioClips().empty());
    CHECK (session.getContentEndSeconds() == 0.0);
    CHECK_FALSE (session.isPlaying());
}

TEST_CASE ("Import audio adds one track and clip; undo and redo", "[engine][commands]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("sine.wav"), 1.0);

    engine::EditSession session (getHost());
    commands::CommandBus bus;

    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav, 2.0)).wasOk());

    REQUIRE (session.getNumAudioTracks() == 1);
    const auto clips = session.getAudioClips();
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].name == "sine");
    CHECK (clips[0].trackIndex == 0);
    CHECK (clips[0].startSeconds == Approx (2.0));
    CHECK (clips[0].lengthSeconds == Approx (1.0).margin (0.001));
    CHECK (engine::fileFromUtf8 (clips[0].sourceFileUtf8) == wav);
    CHECK (session.getContentEndSeconds() == Approx (3.0).margin (0.001));
    CHECK (bus.getUndoDescription() == "Import Audio \"sine.wav\"");

    REQUIRE (bus.undo().wasOk());
    CHECK (session.getNumAudioTracks() == 0);
    CHECK (session.getAudioClips().empty());

    REQUIRE (bus.redo().wasOk());
    CHECK (session.getNumAudioTracks() == 1);
    CHECK (session.getAudioClips().size() == 1);
}

TEST_CASE ("Each import goes on its own new track", "[engine][commands]")
{
    TempFolder temp;
    const auto a = writeSineWav (temp.folder.getChildFile ("a.wav"), 0.5);
    const auto b = writeSineWav (temp.folder.getChildFile ("b.wav"), 1.5);

    engine::EditSession session (getHost());
    commands::CommandBus bus;

    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, a)).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, b)).wasOk());

    const auto clips = session.getAudioClips();
    REQUIRE (clips.size() == 2);
    CHECK (clips[0].trackIndex == 0);
    CHECK (clips[1].trackIndex == 1);
    CHECK (clips[1].name == "b");
    CHECK (session.getContentEndSeconds() == Approx (1.5).margin (0.001));

    REQUIRE (bus.undo().wasOk());   // removes b only
    REQUIRE (session.getAudioClips().size() == 1);
    CHECK (session.getAudioClips()[0].name == "a");
}

TEST_CASE ("Import rejects missing and non-audio files without changing anything", "[engine][commands]")
{
    TempFolder temp;
    const auto text = temp.folder.getChildFile ("notes.wav");
    REQUIRE (text.replaceWithText ("this is not audio"));

    engine::EditSession session (getHost());
    commands::CommandBus bus;

    CHECK (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, temp.folder.getChildFile ("missing.wav"))).failed());
    CHECK (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, text)).failed());

    const auto wav = writeSineWav (temp.folder.getChildFile ("ok.wav"), 0.5);
    CHECK (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav, -1.0)).failed());

    CHECK (session.getNumAudioTracks() == 0);
    CHECK_FALSE (bus.canUndo());
}

TEST_CASE ("applySettings copies tempo and time signature into the Edit", "[engine]")
{
    engine::EditSession session (getHost());

    project::ProjectSettings settings;
    settings.tempoBpm = 96.5;
    settings.timeSignature = { 6, 8 };
    session.applySettings (settings);

    CHECK (session.getTempoBpm() == Approx (96.5));
    CHECK (session.getTimeSignature() == project::TimeSignature { 6, 8 });
}

TEST_CASE ("Rendering the Edit plays the imported audio", "[engine][render]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("sine.wav"), 1.0, 0.5f);

    engine::EditSession session (getHost());
    CHECK (renderPeak (session, 1.0) == 0.0f);   // empty project renders silence

    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());

    const auto peak = renderPeak (session, 1.0);
    CHECK (peak > 0.3f);    // the sine is at 0.5; the default track/master gain may change it a little
    CHECK (peak < 0.8f);
}

TEST_CASE ("reset() throws the content away", "[engine]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("sine.wav"), 0.5);

    engine::EditSession session (getHost());
    engine::ClipId id = 0;
    REQUIRE (session.insertAudioClip (wav, 0.0, id).wasOk());
    REQUIRE (session.getNumAudioTracks() == 1);

    REQUIRE (id != 0);

    session.reset();
    CHECK (session.getNumAudioTracks() == 0);
    CHECK_FALSE (session.removeAudioClip (id));
}

TEST_CASE ("Transport position can be moved while stopped", "[engine]")
{
    engine::EditSession session (getHost());
    session.setPositionSeconds (4.25);
    CHECK (session.getPositionSeconds() == Approx (4.25));
    session.setPositionSeconds (-3.0);
    CHECK (session.getPositionSeconds() == Approx (0.0));
}

TEST_CASE ("Playback stops by itself at the end of the content", "[engine][transport]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("sine.wav"), 1.0);

    engine::EditSession session (getHost());
    CHECK_FALSE (session.stopIfPastEnd());          // not playing: nothing to do

    session.play();                                 // empty project: plays, never auto-stops
    CHECK (session.isPlaying());
    CHECK_FALSE (session.stopIfPastEnd());
    session.stop();

    engine::ClipId id = 0;
    REQUIRE (session.insertAudioClip (wav, 0.0, id).wasOk());

    session.setPositionSeconds (0.5);
    session.play();
    CHECK_FALSE (session.stopIfPastEnd());          // still inside the clip
    CHECK (session.isPlaying());

    session.setPositionSeconds (1.01);              // past the end of the 1 s clip
    CHECK (session.stopIfPastEnd());
    CHECK_FALSE (session.isPlaying());
    CHECK_FALSE (session.stopIfPastEnd());          // already stopped
}

TEST_CASE ("Play at or past the end starts again from 0; elsewhere it continues", "[engine][transport]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("sine.wav"), 1.0);

    engine::EditSession session (getHost());
    engine::ClipId id = 0;
    REQUIRE (session.insertAudioClip (wav, 0.0, id).wasOk());

    session.setPositionSeconds (2.0);
    session.playFromStartIfAtEnd();
    CHECK (session.isPlaying());
    CHECK (session.getPositionSeconds() < 0.5);
    session.stop();

    session.setPositionSeconds (0.4);
    session.playFromStartIfAtEnd();
    CHECK (session.getPositionSeconds() >= 0.4 - 1e-6);
    session.stop();
}

TEST_CASE ("measureOutputPeak of an empty range is silence", "[engine][render]")
{
    engine::EditSession session (getHost());
    CHECK (session.measureOutputPeak (1.0, 1.0) == 0.0f);
    CHECK (session.measureOutputPeak (2.0, 1.0) == 0.0f);
}

//==============================================================================
// Saving and opening the Edit (format version 2, M1b)

namespace
{
    std::filesystem::path toPath (const juce::File& f)
    {
        return project::ProjectFile::pathFromUtf8 (f.getFullPathName().toStdString());
    }
}

TEST_CASE ("Save copies audio into the project and Open brings the clips back", "[engine][project]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("source/drums.wav"), 1.0);
    const auto projectFolder = temp.folder.getChildFile ("Song.aurora");

    {
        engine::EditSession session (getHost());
        commands::CommandBus bus;
        REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav, 0.5)).wasOk());
        REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav, 2.0)).wasOk());

        REQUIRE (session.saveContent (toPath (projectFolder)).wasOk());

        CHECK (projectFolder.getChildFile ("edit.tracktionedit").existsAsFile());
        CHECK_FALSE (projectFolder.getChildFile ("edit.tracktionedit.tmp").exists());
        CHECK (projectFolder.getChildFile ("audio/drums.wav").existsAsFile());
        CHECK_FALSE (projectFolder.getChildFile ("audio/drums 2.wav").exists());   // one copy for both clips

        // Saving does not change the open Edit (no change outside the CommandBus):
        // its clips still play the original file. Only the saved file uses the copy.
        for (const auto& clip : session.getAudioClips())
            CHECK (engine::fileFromUtf8 (clip.sourceFileUtf8) == wav);

        // Saving again reuses the identical copy instead of making "drums 2.wav".
        REQUIRE (session.saveContent (toPath (projectFolder)).wasOk());
        CHECK_FALSE (projectFolder.getChildFile ("audio/drums 2.wav").exists());

        const auto text = projectFolder.getChildFile ("edit.tracktionedit").loadFileAsString();
        CHECK (text.contains ("\"audio/drums.wav\""));
        CHECK_FALSE (text.contains (temp.folder.getFullPathName()));
    }

    engine::EditSession reopened (getHost());
    REQUIRE (reopened.loadContent (toPath (projectFolder), 2).wasOk());

    const auto clips = reopened.getAudioClips();
    REQUIRE (clips.size() == 2);
    CHECK (clips[0].startSeconds == Approx (0.5));
    CHECK (clips[1].startSeconds == Approx (2.0));
    CHECK (clips[0].lengthSeconds == Approx (1.0).margin (0.001));
    CHECK (reopened.getMissingAudioFiles().empty());
    CHECK (reopened.measureOutputPeak (0.5, 1.5) > 0.3f);   // the reopened clip really plays
}

TEST_CASE ("A saved project still opens after the folder is moved", "[engine][project]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 0.5);
    const auto original = temp.folder.getChildFile ("A.aurora");
    const auto moved = temp.folder.getChildFile ("moved/B.aurora");

    {
        engine::EditSession session (getHost());
        engine::ClipId id = 0;
        REQUIRE (session.insertAudioClip (wav, 0.0, id).wasOk());
        REQUIRE (session.saveContent (toPath (original)).wasOk());
    }

    REQUIRE (moved.getParentDirectory().createDirectory());
    REQUIRE (original.moveFileTo (moved));
    REQUIRE (wav.deleteFile());   // only the project's own copy is left

    engine::EditSession session (getHost());
    REQUIRE (session.loadContent (toPath (moved), 2).wasOk());
    REQUIRE (session.getAudioClips().size() == 1);
    CHECK (engine::fileFromUtf8 (session.getAudioClips()[0].sourceFileUtf8) == moved.getChildFile ("audio/tone.wav"));
    CHECK (session.getMissingAudioFiles().empty());
}

TEST_CASE ("Track recording arm survives saving and reopening", "[engine][project][tracks]")
{
    TempFolder temp;
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    const auto armedId = session.getAudioTracks()[1].trackId;
    REQUIRE (bus.execute (std::make_unique<engine::SetTrackFlagCommand> (
        session, armedId, engine::SetTrackFlagCommand::Flag::recordArm, true)).wasOk());
    const auto folder = temp.folder.getChildFile ("Armed.aurora");
    REQUIRE (session.saveContent (toPath (folder)).wasOk());

    engine::EditSession reopened (getHost());
    REQUIRE (reopened.loadContent (toPath (folder), 2).wasOk());
    const auto tracks = reopened.getAudioTracks();
    REQUIRE (tracks.size() == 2);
    CHECK_FALSE (tracks[0].recordArmed);
    CHECK (tracks[1].recordArmed);
}

TEST_CASE ("Save As to a second folder copies the audio again", "[engine][project]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 0.5);

    engine::EditSession session (getHost());
    engine::ClipId id = 0;
    REQUIRE (session.insertAudioClip (wav, 0.0, id).wasOk());
    REQUIRE (session.saveContent (toPath (temp.folder.getChildFile ("One.aurora"))).wasOk());
    REQUIRE (session.saveContent (toPath (temp.folder.getChildFile ("Two.aurora"))).wasOk());

    CHECK (temp.folder.getChildFile ("Two.aurora/audio/tone.wav").existsAsFile());
    CHECK (temp.folder.getChildFile ("Two.aurora/edit.tracktionedit").loadFileAsString().contains ("\"audio/tone.wav\""));

    // Save As from an opened project copies from the first project's folder.
    engine::EditSession reopened (getHost());
    REQUIRE (reopened.loadContent (toPath (temp.folder.getChildFile ("One.aurora")), 2).wasOk());
    CHECK (engine::fileFromUtf8 (reopened.getAudioClips()[0].sourceFileUtf8) == temp.folder.getChildFile ("One.aurora/audio/tone.wav"));
    REQUIRE (reopened.saveContent (toPath (temp.folder.getChildFile ("Three.aurora"))).wasOk());
    CHECK (temp.folder.getChildFile ("Three.aurora/audio/tone.wav").existsAsFile());
}

TEST_CASE ("Different files with the same name get numbered copies", "[engine][project]")
{
    TempFolder temp;
    const auto a = writeSineWav (temp.folder.getChildFile ("a/take.wav"), 0.5);
    const auto b = writeSineWav (temp.folder.getChildFile ("b/take.wav"), 0.7);

    engine::EditSession session (getHost());
    engine::ClipId id = 0;
    REQUIRE (session.insertAudioClip (a, 0.0, id).wasOk());
    REQUIRE (session.insertAudioClip (b, 0.0, id).wasOk());
    REQUIRE (session.saveContent (toPath (temp.folder.getChildFile ("P.aurora"))).wasOk());

    CHECK (temp.folder.getChildFile ("P.aurora/audio/take.wav").existsAsFile());
    CHECK (temp.folder.getChildFile ("P.aurora/audio/take 2.wav").existsAsFile());
}

TEST_CASE ("Missing audio is reported, damaged track data is refused", "[engine][project]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 0.5);
    const auto projectFolder = temp.folder.getChildFile ("P.aurora");

    {
        engine::EditSession session (getHost());
        engine::ClipId id = 0;
        REQUIRE (session.insertAudioClip (wav, 0.0, id).wasOk());
        REQUIRE (session.saveContent (toPath (projectFolder)).wasOk());
    }
    REQUIRE (projectFolder.getChildFile ("audio/tone.wav").deleteFile());

    engine::EditSession session (getHost());
    REQUIRE (session.loadContent (toPath (projectFolder), 2).wasOk());
    CHECK (session.getAudioClips().size() == 1);   // kept, plays silence
    CHECK (session.getMissingAudioFiles().size() == 1);

    // Damaged edit file: refused, and the open content stays as it was.
    REQUIRE (projectFolder.getChildFile ("edit.tracktionedit").replaceWithText ("<not really xml"));
    CHECK (session.loadContent (toPath (projectFolder), 2).failed());
    CHECK (session.getAudioClips().size() == 1);
}

TEST_CASE ("Version 1 projects open empty; a version 2 project without track data is refused", "[engine][project]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 0.5);

    // A real version 1 project folder: only project.json, written by M0b.
    const auto oldProject = temp.folder.getChildFile ("Old.aurora");
    REQUIRE (oldProject.getChildFile ("project.json").create());
    REQUIRE (oldProject.getChildFile ("project.json").replaceWithText (
        R"({"format":"aurora-project","version":1,"project":{"name":"Old","sample_rate":48000,"tempo":99,"time_signature":[3,4]}})"));

    engine::EditSession session (getHost());
    project::ProjectDocument document;
    document.setContent (&session);

    REQUIRE (document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    REQUIRE (document.open (toPath (oldProject)).wasOk());
    CHECK (session.getNumAudioTracks() == 0);
    CHECK (document.getSettings().tempoBpm == Approx (99.0));

    // A version 2 project whose edit.tracktionedit was deleted: refused, nothing replaced,
    // so a later save cannot overwrite the lost tracks with an empty Edit.
    const auto newProject = temp.folder.getChildFile ("New.aurora");
    REQUIRE (document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    REQUIRE (document.saveAs (toPath (newProject)).wasOk());
    REQUIRE (newProject.getChildFile ("edit.tracktionedit").deleteFile());

    document.createNew();
    REQUIRE (document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto result = document.open (toPath (newProject));
    CHECK (result.failed());
    CHECK (result.getError().find ("missing") != std::string::npos);
    CHECK (session.getNumAudioTracks() == 1);   // the unsaved work is still there
    CHECK_FALSE (document.hasFile());

    document.setContent (nullptr);
}

TEST_CASE ("ProjectDocument saves and opens project.json and the Edit together", "[engine][project]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 0.5);
    const auto projectFolder = temp.folder.getChildFile ("Doc.aurora");

    engine::EditSession session (getHost());
    project::ProjectDocument document;
    document.setContent (&session);

    REQUIRE (document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    REQUIRE (document.execute (std::make_unique<project::SetTempoCommand> (document.getSettingsForCommands(), 100.0)).wasOk());
    REQUIRE (document.saveAs (toPath (projectFolder)).wasOk());
    CHECK_FALSE (document.hasUnsavedChanges());

    document.createNew();
    CHECK (session.getNumAudioTracks() == 0);

    REQUIRE (document.open (toPath (projectFolder)).wasOk());
    CHECK (session.getNumAudioTracks() == 1);
    CHECK (document.getSettings().tempoBpm == Approx (100.0));
    CHECK (document.getSettings().name == "Doc");

    // A failed open leaves both the settings and the Edit alone.
    CHECK (document.open (toPath (temp.folder.getChildFile ("nothing.aurora"))).failed());
    CHECK (session.getNumAudioTracks() == 1);

    document.setContent (nullptr);
}

TEST_CASE ("Autosave snapshot uses absolute paths and leaves the Edit alone", "[engine][project][autosave]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 0.5);
    const auto projectFolder = temp.folder.getChildFile ("P.aurora");
    const auto snapshot = temp.folder.getChildFile ("snap");

    engine::EditSession session (getHost());
    engine::ClipId id = 0;
    REQUIRE (session.insertAudioClip (wav, 0.0, id).wasOk());
    REQUIRE (session.saveContent (toPath (projectFolder)).wasOk());

    // An opened project: its clips point into the project's audio folder.
    engine::EditSession opened (getHost());
    REQUIRE (opened.loadContent (toPath (projectFolder), 2).wasOk());
    const auto inProject = projectFolder.getChildFile ("audio/tone.wav");

    REQUIRE (opened.writeSnapshot (toPath (snapshot)).wasOk());
    CHECK_FALSE (snapshot.getChildFile ("audio").exists());           // no audio copied
    CHECK (snapshot.getChildFile ("edit.tracktionedit").loadFileAsString().contains (inProject.getFullPathName()));
    CHECK (engine::fileFromUtf8 (opened.getAudioClips()[0].sourceFileUtf8) == inProject);   // open Edit unchanged

    engine::EditSession recovered (getHost());
    REQUIRE (recovered.loadContent (toPath (snapshot), 2).wasOk());
    REQUIRE (recovered.getAudioClips().size() == 1);
    CHECK (recovered.getMissingAudioFiles().empty());
    CHECK (engine::fileFromUtf8 (recovered.getAudioClips()[0].sourceFileUtf8) == inProject);
}

TEST_CASE ("Redo of an import works after the original file was deleted", "[engine][project][commands]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("outside/loop.wav"), 0.5);
    const auto projectFolder = temp.folder.getChildFile ("P.aurora");

    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    REQUIRE (session.saveContent (toPath (projectFolder)).wasOk());
    REQUIRE (wav.deleteFile());

    REQUIRE (bus.undo().wasOk());
    CHECK (session.getNumAudioTracks() == 0);
    REQUIRE (bus.redo().wasOk());   // the project's copy is used
    REQUIRE (session.getAudioClips().size() == 1);
    CHECK (engine::fileFromUtf8 (session.getAudioClips()[0].sourceFileUtf8) == projectFolder.getChildFile ("audio/loop.wav"));
    CHECK (session.getMissingAudioFiles().empty());
}

TEST_CASE ("A failed open keeps the current Edit playing", "[engine][project][transport]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0);
    const auto broken = temp.folder.getChildFile ("Broken.aurora");
    REQUIRE (broken.getChildFile ("edit.tracktionedit").create());
    REQUIRE (broken.getChildFile ("edit.tracktionedit").replaceWithText ("garbage"));

    engine::EditSession session (getHost());
    engine::ClipId id = 0;
    REQUIRE (session.insertAudioClip (wav, 0.0, id).wasOk());
    session.play();
    REQUIRE (session.isPlaying());

    CHECK (session.loadContent (toPath (broken), 2).failed());
    CHECK (session.isPlaying());
    CHECK (session.getNumAudioTracks() == 1);
    session.stop();
}

TEST_CASE ("Saving again after the original was deleted keeps using the project copy", "[engine][project]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("outside/vox.wav"), 0.5);
    const auto projectFolder = temp.folder.getChildFile ("P.aurora");
    const auto copy = projectFolder.getChildFile ("audio/vox.wav");

    engine::EditSession session (getHost());
    engine::ClipId id = 0;
    REQUIRE (session.insertAudioClip (wav, 0.0, id).wasOk());
    REQUIRE (session.saveContent (toPath (projectFolder)).wasOk());
    REQUIRE (wav.deleteFile());

    // Save again (e.g. after a tempo change): the written Edit still uses the copy.
    REQUIRE (session.saveContent (toPath (projectFolder)).wasOk());
    const auto text = projectFolder.getChildFile ("edit.tracktionedit").loadFileAsString();
    CHECK (text.contains ("\"audio/vox.wav\""));
    CHECK_FALSE (text.contains (wav.getFullPathName()));

    // So does an autosave snapshot.
    const auto snapshot = temp.folder.getChildFile ("snap");
    REQUIRE (session.writeSnapshot (toPath (snapshot)).wasOk());
    CHECK (snapshot.getChildFile ("edit.tracktionedit").loadFileAsString().contains (copy.getFullPathName()));

    engine::EditSession reopened (getHost());
    REQUIRE (reopened.loadContent (toPath (projectFolder), 2).wasOk());
    CHECK (reopened.getMissingAudioFiles().empty());

    engine::EditSession recovered (getHost());
    REQUIRE (recovered.loadContent (toPath (snapshot), 2).wasOk());
    CHECK (recovered.getMissingAudioFiles().empty());
}

TEST_CASE ("Redo finds the audio after the original and the first project are deleted (Save As)", "[engine][project][commands]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("outside/hat.wav"), 0.5);
    const auto first = temp.folder.getChildFile ("A.aurora");
    const auto second = temp.folder.getChildFile ("B.aurora");

    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    REQUIRE (session.saveContent (toPath (first)).wasOk());
    REQUIRE (wav.deleteFile());

    REQUIRE (session.saveContent (toPath (second)).wasOk());   // Save As: copies A's copy into B
    REQUIRE (second.getChildFile ("audio/hat.wav").existsAsFile());
    REQUIRE (first.deleteRecursively());

    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.redo().wasOk());
    REQUIRE (session.getAudioClips().size() == 1);
    CHECK (engine::fileFromUtf8 (session.getAudioClips()[0].sourceFileUtf8) == second.getChildFile ("audio/hat.wav"));
    CHECK (session.getMissingAudioFiles().empty());
}
