// SPDX-License-Identifier: AGPL-3.0-only
// Engine tests: EditSession and ImportAudioClipCommand against a real
// Tracktion Engine. Audio is checked by rendering the Edit offline, so no
// audio device is needed.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "EngineTestHost.h"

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
