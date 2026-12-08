// SPDX-License-Identifier: AGPL-3.0-only
// M1d engine tests: recording through a virtual audio device (no sound card
// needed). A sine wave is fed into the input block by block; the recorded file
// must contain it, and adding it through ImportAudioClipCommand must be undoable.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/testing/HostedAudio.h"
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
