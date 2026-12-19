// SPDX-License-Identifier: AGPL-3.0-only
// M1d engine tests: recording through a virtual audio device (no sound card
// needed). A sine wave is fed into the input block by block; the recorded file
// must contain it, and adding it through ImportAudioClipCommand must be undoable.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/TrackCommands.h"
#include "aurora/engine/testing/HostedAudio.h"
#include "EngineTestHost.h"
#include "EngineTestUtils.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>

using namespace aurora;
using Catch::Approx;

namespace
{
    engine::EngineHost& getHost()   { return tests::getEngineHost(); }

    struct TempFolder
    {
        TempFolder()  { folder.createDirectory(); }
        ~TempFolder() { folder.deleteRecursively(); }
        juce::File folder = juce::File::createTempFile ("aurora-record-test");
    };

    /** Feeds `seconds` of a 440 Hz sine (amplitude 0.5) into every input channel. */
    void feedSine (engine::testing::HostedAudio& audio, int numInputs, double seconds, double& phase)
    {
        juce::AudioBuffer<float> buffer (std::max (numInputs, 2), audio.getBlockSize());
        const auto numBlocks = (int) std::ceil (seconds * audio.getSampleRate() / audio.getBlockSize());
        const auto step = juce::MathConstants<double>::twoPi * 440.0 / audio.getSampleRate();

        for (int b = 0; b < numBlocks; ++b)
        {
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const auto v = 0.5f * (float) std::sin (phase);
                phase += step;
                for (int c = 0; c < buffer.getNumChannels(); ++c)
                    buffer.setSample (c, i, v);
            }

            audio.process (buffer);
        }
    }

    double fileSeconds (const juce::File& f)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (f.createInputStream().release(), true));
        REQUIRE (reader != nullptr);
        return (double) reader->lengthInSamples / reader->sampleRate;
    }
}

TEST_CASE ("Recording without an input fails and changes nothing", "[engine][record]")
{
    TempFolder temp;
    engine::EditSession session (getHost());
    session.setRecordingFolder (temp.folder.getChildFile ("rec"));

    CHECK (session.startRecording (99).failed());
    CHECK (session.startRecording (-1).failed());
    CHECK_FALSE (session.isRecording());
    CHECK (session.getNumAudioTracks() == 0);
    CHECK (session.stopRecording().empty());   // nothing running: nothing to stop
}

TEST_CASE ("Record an input, add the take as an undoable clip", "[engine][record][commands]")
{
    TempFolder temp;
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);

    engine::EditSession session (getHost());
    const auto folder = temp.folder.getChildFile ("rec");
    session.setRecordingFolder (folder);

    const auto inputs = session.getAudioInputs();
    REQUIRE_FALSE (inputs.empty());

    double phase = 0.0;
    feedSine (audio, 2, 0.2, phase);   // device running before recording starts

    REQUIRE (session.startRecording (0).wasOk());
    CHECK (session.isRecording());
    CHECK (session.startRecording (0).failed());   // already recording
    CHECK (session.stopIfPastEnd() == false);       // never auto-stops while recording

    feedSine (audio, 2, 1.5, phase);

    const auto takes = session.stopRecording();
    CHECK_FALSE (session.isRecording());
    CHECK (session.getNumAudioTracks() == 0);      // the temporary track is gone again

    REQUIRE (takes.size() == 1);
    CHECK (takes[0].file.existsAsFile());
    CHECK (takes[0].file.isAChildOf (folder));
    CHECK (takes[0].startSeconds == Approx (0.0).margin (0.05));
    CHECK (fileSeconds (takes[0].file) == Approx (1.5).margin (0.3));

    // Adding the take is a normal, undoable import.
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, takes[0].file, takes[0].startSeconds)).wasOk());
    REQUIRE (session.getAudioClips().size() == 1);
    CHECK (session.measureOutputPeak (0.2, 1.2) > 0.3f);   // the recorded sine plays back

    REQUIRE (bus.undo().wasOk());
    CHECK (session.getNumAudioTracks() == 0);
    CHECK (takes[0].file.existsAsFile());   // the file stays, so Redo works
    const auto redone = bus.redo();
    INFO (redone.getError());
    REQUIRE (redone.wasOk());
    CHECK (session.getAudioClips().size() == 1);
}

TEST_CASE ("A disabled metronome clicks during count-in but stays silent while recording", "[engine][record][metronome]")
{
    TempFolder temp;
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    engine::EditSession session (getHost());
    session.setRecordingFolder (temp.folder.getChildFile ("rec"));
    REQUIRE_FALSE (session.getAudioInputs().empty());
    REQUIRE (session.setMetronomeSettings ({ false, -6.0f, false, true }).wasOk());

    double phase = 0.0;
    feedSine (audio, 2, 0.2, phase);   // let the hosted device start before recording
    session.setPositionSeconds (0.0);
    REQUIRE (session.startRecording (0).wasOk());

    const auto renderPeak = [&] (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, audio.getBlockSize());
        const auto blocks = (int) std::ceil (seconds * audio.getSampleRate() / audio.getBlockSize());
        float peak = 0.0f;
        const auto step = juce::MathConstants<double>::twoPi * 440.0 / audio.getSampleRate();
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const auto value = 0.5f * (float) std::sin (phase);
                phase += step;
                for (int c = 0; c < buffer.getNumChannels(); ++c)
                    buffer.setSample (c, i, value);
            }
            audio.process (buffer);
            peak = std::max (peak, std::max (buffer.getMagnitude (0, buffer.getNumSamples()),
                                             buffer.getMagnitude (1, buffer.getNumSamples())));
        }
        return peak;
    };

    CHECK (renderPeak (2.1) > 0.005f);   // one bar of pre-roll, then the first recording blocks
    CHECK (renderPeak (0.9) < 0.001f);   // the count-in range has ended; input monitoring is off
    const auto takes = session.stopRecording();
    REQUIRE (takes.size() == 1);
    CHECK (fileSeconds (takes.front().file) == Approx (1.0).margin (0.4));
}

TEST_CASE ("Track and clip commands are refused while recording, even through the CommandBus", "[engine][record][tracks][commands]")
{
    TempFolder temp;
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);

    engine::EditSession session (getHost());
    session.setRecordingFolder (temp.folder.getChildFile ("rec"));
    commands::CommandBus bus;

    const auto wav = tests::writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0);
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto existing = session.getAudioTracks().at (0).trackId;
    const auto clip = session.getAudioClips().at (0).clipId;

    double phase = 0.0;
    feedSine (audio, 2, 0.2, phase);
    REQUIRE (session.startRecording (0).wasOk());

    using Flag = engine::SetTrackFlagCommand::Flag;
    const auto tracksBefore = session.getAudioTracks();   // includes the recording's temporary track
    const auto steps = bus.getNumUndoSteps();

    CHECK (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).failed());
    CHECK (bus.execute (std::make_unique<engine::DeleteTrackCommand> (session, existing)).failed());
    CHECK (bus.execute (std::make_unique<engine::SetTrackFlagCommand> (session, existing, Flag::mute, true)).failed());
    CHECK (bus.execute (std::make_unique<engine::SetTrackFlagCommand> (session, existing, Flag::solo, true)).failed());
    CHECK (bus.execute (std::make_unique<engine::MoveClipCommand> (session, clip, existing, 1.0)).failed());
    CHECK (bus.execute (std::make_unique<engine::TrimClipCommand> (session, clip, 0.0, 1.0)).failed());
    CHECK (bus.execute (std::make_unique<engine::SplitClipCommand> (session, clip, 0.5)).failed());
    CHECK (bus.execute (std::make_unique<engine::DeleteClipCommand> (session, clip)).failed());
    CHECK (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav, 2.0)).failed());             // new track
    CHECK (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav, 2.0, existing)).failed());   // existing track

    const auto tracksAfter = session.getAudioTracks();
    REQUIRE (tracksAfter.size() == tracksBefore.size());
    CHECK_FALSE (tracksAfter[0].muted);
    CHECK_FALSE (tracksAfter[0].solo);
    const auto clipAfter = session.findAudioClip (clip);
    REQUIRE (clipAfter.has_value());
    CHECK (clipAfter->startSeconds == Approx (0.0));
    CHECK (clipAfter->lengthSeconds == Approx (1.0).margin (0.001));
    CHECK (session.getAudioClips().size() == 1);
    CHECK (bus.getNumUndoSteps() == steps);
    CHECK (session.isRecording());

    feedSine (audio, 2, 0.3, phase);
    (void) session.stopRecording();
    CHECK (bus.execute (std::make_unique<engine::SetTrackFlagCommand> (session, existing, Flag::mute, true)).wasOk());   // allowed again
}

