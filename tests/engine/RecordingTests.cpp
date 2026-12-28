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

#include <cmath>
#include <algorithm>
#include <sstream>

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

TEST_CASE ("Recording target prefers armed, selected, last used, then existing tracks", "[engine][record]")
{
    using engine::AudioTrackInfo;
    using engine::chooseRecordingTargetTrack;
    std::vector<AudioTrackInfo> tracks (4);
    tracks[0].trackId = 11;
    tracks[1].trackId = 22;
    tracks[2].trackId = 33;
    tracks[3].trackId = 44;
    tracks[3].bus = true;

    CHECK (chooseRecordingTargetTrack (tracks, 0, 0, 0) == 11);
    CHECK (chooseRecordingTargetTrack (tracks, 0, 22, 0) == 22);
    CHECK (chooseRecordingTargetTrack (tracks, 0, 0, 33) == 33);
    CHECK (chooseRecordingTargetTrack (tracks, 11, 22, 0) == 11);
    CHECK (chooseRecordingTargetTrack (tracks, 0, 999, 0) == 11);
    tracks[1].recordArmed = true;
    CHECK (chooseRecordingTargetTrack (tracks, 11, 22, 0) == 22);
    tracks[1].bus = true;
    CHECK (chooseRecordingTargetTrack (tracks, 0, 22, 22) == 11);
    std::vector<AudioTrackInfo> buses (1);
    buses[0].trackId = 44;
    buses[0].bus = true;
    CHECK (chooseRecordingTargetTrack (buses, 0, 44, 0) == 0);
}

TEST_CASE ("Recording selected tracks preserves takes and appends on the selected track", "[engine][record][tracks]")
{
    TempFolder temp;
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    for (int i = 0; i < 4; ++i)
        REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    const auto tracks = session.getAudioTracks();
    REQUIRE (tracks.size() == 4);
    session.setRecordingFolder (temp.folder.getChildFile ("rec"));
    const auto input = session.getAudioInputs();
    REQUIRE_FALSE (input.empty());
    double phase = 0.0;
    auto take = [&] (engine::TrackId target, double start)
    {
        session.setPositionSeconds (start);
        feedSine (audio, 2, 0.1, phase);
        REQUIRE (session.startRecording (0, target).wasOk());
        feedSine (audio, 2, 0.5, phase);
        const auto files = session.stopRecording();
        REQUIRE (files.size() == 1);
        REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, files.front().file,
                                                                                 files.front().startSeconds, target)).wasOk());
    };
    take (tracks[1].trackId, 0.0);
    auto clips = session.getAudioClips();
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].trackId == tracks[1].trackId);
    const auto old = clips[0];
    take (tracks[3].trackId, 2.0);
    clips = session.getAudioClips();
    REQUIRE (clips.size() == 2);
    CHECK (std::any_of (clips.begin(), clips.end(), [&old] (const auto& c) { return c.clipId == old.clipId && c.trackId == old.trackId && c.startSeconds == Approx (old.startSeconds); }));
    CHECK (std::any_of (clips.begin(), clips.end(), [&tracks] (const auto& c) { return c.trackId == tracks[3].trackId; }));
    const auto end = old.startSeconds + old.lengthSeconds;
    take (tracks[1].trackId, end);
    clips = session.getAudioClips();
    REQUIRE (clips.size() == 3);
    const auto appended = std::find_if (clips.begin(), clips.end(), [&old] (const auto& c) { return c.clipId != old.clipId && c.trackId == old.trackId; });
    REQUIRE (appended != clips.end());
    CHECK (appended->startSeconds == Approx (end).margin (0.03));
    CHECK (session.getNumAudioTracks() == 4);
}

TEST_CASE ("Live recording thumbnail contains the HostedAudio sine and releases on stop", "[engine][record][waveform]")
{
    TempFolder temp;
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    engine::EditSession session (getHost());
    session.setRecordingFolder (temp.folder);
    REQUIRE_FALSE (session.getAudioInputs().empty());

    REQUIRE (session.startRecording (0).wasOk());
    double phase = 0.0;
    feedSine (audio, 2, 0.5, phase);

    auto waveform = session.getRecordingWaveform();
    auto hasSignal = [&]
    {
        return std::any_of (waveform.peaks.begin(), waveform.peaks.end(), [] (const auto& p)
        {
            return p.first < -0.01f || p.second > 0.01f;
        });
    };
    for (int attempt = 0; attempt < 100 && (waveform.lengthSeconds <= 0.0 || ! hasSignal()); ++attempt)
    {
        // The thumbnail is populated by the engine while it processes audio.
        // Feed one more bounded block per attempt; no message loop is needed.
        feedSine (audio, 2, (double) audio.getBlockSize() / audio.getSampleRate(), phase);
        waveform = session.getRecordingWaveform();
    }
    REQUIRE_FALSE (waveform.peaks.empty());
    CHECK (waveform.lengthSeconds > 0.0);
    CHECK (hasSignal());

    (void) session.stopRecording();
    CHECK (session.getRecordingWaveform().peaks.empty());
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

TEST_CASE ("Recording into an existing target preserves the track and records only new clips", "[engine][record][tracks]")
{
    TempFolder temp;
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    const auto tracks = session.getAudioTracks();
    const auto target = tracks[1].trackId;
    const auto existingWav = tests::writeSineWav (temp.folder.getChildFile ("existing.wav"), 0.25);
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, existingWav, 0.0, target)).wasOk());
    const auto existingClip = session.getAudioClips().front().clipId;
    const auto input = session.getAudioInputs();
    REQUIRE_FALSE (input.empty());
    session.setRecordingFolder (temp.folder.getChildFile ("rec"));
    double phase = 0.0;
    feedSine (audio, 2, 0.1, phase);
    REQUIRE (session.startRecording (0, target).wasOk());
    feedSine (audio, 2, 0.7, phase);
    const auto takes = session.stopRecording();
    REQUIRE (takes.size() == 1);
    CHECK (session.getNumAudioTracks() == 2);
    const auto clips = session.getAudioClips();
    REQUIRE (clips.size() == 1);
    CHECK (std::any_of (clips.begin(), clips.end(), [existingClip] (const auto& clip) { return clip.clipId == existingClip; }));
    CHECK (std::all_of (clips.begin(), clips.end(), [target] (const auto& clip) { return clip.trackId == target; }));
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, takes.front().file,
        takes.front().startSeconds, target)).wasOk());
    const auto importedClips = session.getAudioClips();
    REQUIRE (importedClips.size() == 2);
    CHECK (std::any_of (importedClips.begin(), importedClips.end(), [existingClip] (const auto& clip)
        { return clip.clipId == existingClip; }));
    CHECK (std::all_of (importedClips.begin(), importedClips.end(), [target] (const auto& clip)
        { return clip.trackId == target; }));
}

TEST_CASE ("Consecutive recording clips can share a track and undo only the later take", "[engine][record][commands]")
{
    TempFolder temp;
    engine::EditSession session (getHost());
    const auto first = tests::writeSineWav (temp.folder.getChildFile ("first.wav"), 0.5);
    const auto second = tests::writeSineWav (temp.folder.getChildFile ("second.wav"), 0.4);
    commands::CommandBus bus;

    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, first, 0.0)).wasOk());
    const auto track = session.getAudioClips().front().trackId;
    REQUIRE (session.getNumAudioTracks() == 1);
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, second, 0.5, track)).wasOk());

    const auto clips = session.getAudioClips();
    REQUIRE (clips.size() == 2);
    CHECK (clips[0].trackId == track);
    CHECK (clips[1].trackId == track);
    CHECK (clips[1].startSeconds == Approx (clips[0].startSeconds + clips[0].lengthSeconds).margin (0.001));

    REQUIRE (bus.undo().wasOk());
    CHECK (session.getNumAudioTracks() == 1);
    REQUIRE (session.getAudioClips().size() == 1);
    CHECK (session.getAudioClips().front().trackId == track);
}

TEST_CASE ("Importing on an existing track survives undo and redo", "[engine][record][commands]")
{
    TempFolder temp;
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto first = tests::writeSineWav (temp.folder.getChildFile ("first.wav"), 0.5);
    const auto second = tests::writeSineWav (temp.folder.getChildFile ("second.wav"), 0.4);
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, first, 0.0)).wasOk());
    const auto track = session.getAudioClips().front().trackId;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, second, 0.5, track)).wasOk());
    REQUIRE (session.getAudioClips().size() == 2);
    REQUIRE (bus.undo().wasOk());
    auto diagnostic = [&]
    {
        std::ostringstream out;
        const auto current = session.getAudioClips();
        out << "tracks=" << session.getNumAudioTracks() << " clips=" << current.size()
            << " isRecording=" << session.isRecording() << " canRedo=" << bus.canRedo();
        for (const auto& clip : current)
            out << " [trackId=" << clip.trackId << " start=" << clip.startSeconds << " length=" << clip.lengthSeconds << ']';
        return out.str();
    };
    INFO (diagnostic());
    CHECK (session.getAudioClips().size() == 1);
    REQUIRE (bus.canRedo());
    const auto redone = bus.redo();
    INFO (redone.getError());
    REQUIRE (redone.wasOk());
    const auto clips = session.getAudioClips();
    REQUIRE (clips.size() == 2);
    INFO (diagnostic());
    CHECK (clips[1].trackId == track);
    INFO (diagnostic());
    CHECK (clips[1].startSeconds == Approx (0.5).margin (0.001));
}

TEST_CASE ("Undo and redo a take imported while recording on an existing track", "[engine][record][commands]")
{
    TempFolder temp;
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    session.setRecordingFolder (temp.folder.getChildFile ("rec"));
    const auto input = session.getAudioInputs();
    REQUIRE_FALSE (input.empty());
    double phase = 0.0;
    feedSine (audio, 2, 0.2, phase);
    REQUIRE (session.startRecording (0).wasOk());
    feedSine (audio, 2, 0.5, phase);
    const auto firstTake = session.stopRecording();
    REQUIRE (firstTake.size() == 1);
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, firstTake[0].file,
        firstTake[0].startSeconds)).wasOk());
    const auto track = session.getAudioClips().front().trackId;

    auto diagnostic = [&]
    {
        std::ostringstream out;
        out << "tracks=" << session.getNumAudioTracks() << " clips=" << session.getAudioClips().size()
            << " isRecording=" << session.isRecording() << " canRedo=" << bus.canRedo();
        for (const auto& clip : session.getAudioClips())
            out << " [trackId=" << clip.trackId << " start=" << clip.startSeconds << " length=" << clip.lengthSeconds << ']';
        return out.str();
    };

    session.setPositionSeconds (1.0);
    REQUIRE (session.startRecording (0, track).wasOk());
    feedSine (audio, 2, 0.4, phase);
    const auto take = session.stopRecording();
    REQUIRE (take.size() == 1);
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, take[0].file,
        take[0].startSeconds, track)).wasOk());
    INFO (diagnostic());
    CHECK (session.getNumAudioTracks() == 1);
    INFO (diagnostic());
    CHECK (session.getAudioClips().size() == 2);

    session.setPositionSeconds (2.0);
    REQUIRE (session.startRecording (0, track).wasOk());
    feedSine (audio, 2, 0.4, phase);
    const auto duringRecording = session.stopRecording(); // AppController stops before importing.
    REQUIRE (duringRecording.size() == 1);
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, duringRecording[0].file,
        duringRecording[0].startSeconds, track)).wasOk());
    REQUIRE (session.getAudioClips().size() == 3);
    REQUIRE (bus.undo().wasOk());
    INFO (diagnostic());
    CHECK (session.getNumAudioTracks() == 1);
    INFO (diagnostic());
    CHECK (session.getAudioClips().size() == 2);
    INFO (diagnostic());
    CHECK (bus.canRedo());

    const auto redone = bus.redo();
    INFO (redone.getError());
    INFO (diagnostic());
    REQUIRE (redone.wasOk());
    const auto clips = session.getAudioClips();
    INFO (diagnostic());
    CHECK (clips.size() == 3);
    INFO (diagnostic());
    CHECK (std::all_of (clips.begin(), clips.end(), [track] (const auto& clip) { return clip.trackId == track; }));
    INFO (diagnostic());
    CHECK (duringRecording[0].file.existsAsFile());
    if (clips.size() == 3)
    {
        INFO (diagnostic());
        CHECK (clips[2].startSeconds >= clips[1].startSeconds + clips[1].lengthSeconds - 0.02);
    }
}

TEST_CASE ("Repeated recordings remove their temporary tracks and input targets", "[engine][record]")
{
    TempFolder temp;
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);

    engine::EditSession session (getHost());
    session.setRecordingFolder (temp.folder.getChildFile ("rec"));

    const auto inputs = session.getAudioInputs();
    REQUIRE_FALSE (inputs.empty());

    double phase = 0.0;
    feedSine (audio, 2, 0.2, phase);   // start the virtual device before recording

    constexpr int recordingCount = 4;
    for (int i = 0; i < recordingCount; ++i)
    {
        INFO ("recording cycle " << i);
        REQUIRE (session.startRecording (0).wasOk());
        CHECK (session.getNumAudioTracks() == 1);   // one temporary recording track

        feedSine (audio, 2, 0.2, phase);

        const auto takes = session.stopRecording();
        CHECK_FALSE (session.isRecording());
        CHECK (session.getNumAudioTracks() == 0);   // no temporary track survives stop
        REQUIRE (takes.size() == 1);
        CHECK (takes.front().file.existsAsFile());
    }
}

TEST_CASE ("Recording pause keeps the playhead and the next take starts there", "[engine][record][commands]")
{
    TempFolder temp;
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    engine::EditSession session (getHost());
    session.setRecordingFolder (temp.folder.getChildFile ("rec"));
    const auto inputs = session.getAudioInputs();
    REQUIRE_FALSE (inputs.empty());
    double phase = 0.0;
    feedSine (audio, 2, 0.2, phase);

    session.setPositionSeconds (1.0);
    REQUIRE (session.startRecording (0).wasOk());
    feedSine (audio, 2, 0.4, phase);
    const auto first = session.stopRecording(); // Record button pause
    REQUIRE (first.size() == 1);
    const auto pausedAt = session.getPositionSeconds();
    CHECK (pausedAt == Approx (1.4).margin (0.12));

    REQUIRE (session.startRecording (0).wasOk());
    CHECK (session.getRecordingStartSeconds() == Approx (pausedAt).margin (0.02));
    feedSine (audio, 2, 0.3, phase);
    const auto second = session.stopRecording();
    REQUIRE (second.size() == 1);
    CHECK (session.getPositionSeconds() == Approx (pausedAt + 0.3).margin (0.12));

    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, first[0].file, first[0].startSeconds)).wasOk());
    const auto firstClip = session.getAudioClips().front();
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, second[0].file,
        second[0].startSeconds, firstClip.trackId)).wasOk());
    const auto clips = session.getAudioClips();
    REQUIRE (clips.size() == 2);
    CHECK (clips[0].trackId == clips[1].trackId);
    CHECK (clips[0].startSeconds == Approx (1.0).margin (0.03));
    CHECK (clips[1].startSeconds == Approx (pausedAt).margin (0.03));
    CHECK (clips[0].lengthSeconds == Approx (fileSeconds (first[0].file)).margin (0.001));
    CHECK (session.measureOutputPeak (1.05, 1.35) > 0.3f); // first take still contains audio

    // A normal Stop can reset to the transport start; after the user moves the
    // playhead, another recording follows that new position.
    session.setPositionSeconds (2.75);
    REQUIRE (session.startRecording (0).wasOk());
    CHECK (session.getRecordingStartSeconds() == Approx (2.75).margin (0.02));
    feedSine (audio, 2, 0.2, phase);
    const auto third = session.stopRecording();
    REQUIRE (third.size() == 1);
    CHECK (third[0].startSeconds == Approx (2.75).margin (0.04));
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
    CHECK (bus.execute (std::make_unique<engine::SetTrackFlagCommand> (session, existing, Flag::recordArm, true)).failed());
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

