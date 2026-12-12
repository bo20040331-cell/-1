// SPDX-License-Identifier: AGPL-3.0-only
// M4a engine tests: track volume and pan (undoable, saved) and level meters.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/MixerCommands.h"
#include "aurora/engine/TrackCommands.h"
#include "aurora/engine/testing/HostedAudio.h"
#include "aurora/project/ProjectDocument.h"
#include "EngineTestHost.h"
#include "EngineTestUtils.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>

using namespace aurora;
using Catch::Approx;
using tests::TempFolder;
using tests::writeSineWav;

namespace
{
    engine::EngineHost& getHost()   { return tests::getEngineHost(); }

    engine::AudioTrackInfo trackInfo (const engine::EditSession& s, engine::TrackId id)
    {
        for (const auto& t : s.getAudioTracks())
            if (t.trackId == id)
                return t;
        FAIL ("no such track");
        return {};
    }

    /** Peak of each channel of an exported WAV. */
    std::pair<float, float> channelPeaks (engine::EditSession& s, const juce::File& target)
    {
        REQUIRE (s.exportWav (target, { 44100.0, 24 }).wasOk());
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (target.createInputStream().release(), true));
        REQUIRE (reader != nullptr);
        juce::Range<float> levels[2];
        reader->readMaxLevels (0, reader->lengthInSamples, levels, 2);
        return { std::max (std::abs (levels[0].getStart()), levels[0].getEnd()),
                 std::max (std::abs (levels[1].getStart()), levels[1].getEnd()) };
    }
}

TEST_CASE ("Track volume and pan change the rendered sound; undo puts them back", "[engine][mixer][commands]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.5f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;
    const auto out = temp.folder.getChildFile ("out.wav");

    CHECK (trackInfo (session, track).volumeDb == Approx (0.0f).margin (0.01f));
    CHECK (trackInfo (session, track).pan == Approx (0.0f));
    const auto [left0, right0] = channelPeaks (session, out);
    CHECK (left0 > 0.2f);
    CHECK (right0 == Approx (left0).margin (0.01f));

    // -6 dB halves the level.
    REQUIRE (bus.execute (std::make_unique<engine::SetTrackVolumeCommand> (session, track, -6.0f)).wasOk());
    CHECK (trackInfo (session, track).volumeDb == Approx (-6.0f).margin (0.01f));
    CHECK (channelPeaks (session, out).first == Approx (left0 * 0.501f).margin (0.02f));

    // Hard left: nothing on the right.
    REQUIRE (bus.execute (std::make_unique<engine::SetTrackPanCommand> (session, track, -1.0f)).wasOk());
    const auto [left, right] = channelPeaks (session, out);
    CHECK (left > 0.1f);
    CHECK (right < 0.001f);

    // Out of range or unknown track: refused.
    CHECK (bus.execute (std::make_unique<engine::SetTrackVolumeCommand> (session, track, 7.0f)).failed());
    CHECK (bus.execute (std::make_unique<engine::SetTrackPanCommand> (session, track, 1.5f)).failed());
    CHECK (bus.execute (std::make_unique<engine::SetTrackVolumeCommand> (session, 999, 0.0f)).failed());

    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    CHECK (trackInfo (session, track).volumeDb == Approx (0.0f).margin (0.01f));
    CHECK (trackInfo (session, track).pan == Approx (0.0f));
    CHECK (channelPeaks (session, out).second == Approx (right0).margin (0.01f));

    // Redo applies both again: the same values and the same sound.
    REQUIRE (bus.redo().wasOk());
    REQUIRE (bus.redo().wasOk());
    CHECK (trackInfo (session, track).volumeDb == Approx (-6.0f).margin (0.01f));
    CHECK (trackInfo (session, track).pan == Approx (-1.0f));
    const auto [leftRedo, rightRedo] = channelPeaks (session, out);
    CHECK (leftRedo == Approx (left).margin (0.01f));
    CHECK (rightRedo < 0.001f);
}

TEST_CASE ("Track volume and pan are saved with the project", "[engine][mixer][project]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 0.5);
    const auto folder = temp.folder.getChildFile ("Mix.aurora");

    engine::EditSession session (getHost());
    project::ProjectDocument document;
    document.setContent (&session);
    REQUIRE (document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;
    REQUIRE (document.execute (std::make_unique<engine::SetTrackVolumeCommand> (session, track, -12.5f)).wasOk());
    REQUIRE (document.execute (std::make_unique<engine::SetTrackPanCommand> (session, track, 0.25f)).wasOk());
    REQUIRE (document.saveAs (tests::toPath (folder)).wasOk());

    document.createNew();
    REQUIRE (document.open (tests::toPath (folder)).wasOk());
    const auto reopened = session.getAudioTracks().at (0);
    CHECK (reopened.volumeDb == Approx (-12.5f).margin (0.01f));
    CHECK (reopened.pan == Approx (0.25f).margin (0.001f));
    document.setContent (nullptr);
}

TEST_CASE ("Meters show the level of each playing track and of the master", "[engine][mixer][meters]")
{
    TempFolder temp;
    // Long enough that the tone is still playing at the last check, even when the graph starts late.
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 20.0, 0.5f);
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());   // a silent track
    const auto tracks = session.getAudioTracks();

    auto run = [&audio] (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, audio.getBlockSize());
        for (int b = 0; b < (int) std::ceil (seconds * audio.getSampleRate() / audio.getBlockSize()); ++b)
        {
            buffer.clear();
            audio.process (buffer);
        }
    };

    // Tracktion may build the playback graph on another thread, so on a slow
    // machine the first blocks can be silent: keep playing (up to 10 s of real
    // time) until the master meter shows sound.
    auto runUntilMasterSounds = [&run, &session]
    {
        const auto deadline = juce::Time::getMillisecondCounter() + 10000;
        for (;;)
        {
            run (0.3);
            const auto l = session.getMeterLevels();
            if ((! l.empty() && l.back().leftDb > -10.0f) || juce::Time::getMillisecondCounter() > deadline)
                return;
            juce::Thread::sleep (20);
        }
    };

    session.play();
    (void) session.getMeterLevels();   // registers the meters (the master's exists once playback has started)
    runUntilMasterSounds();
    run (0.3);   // reading the meters takes their peaks: play a bit more before reading again
    auto levels = session.getMeterLevels();
    REQUIRE (levels.size() == 3);
    CHECK (levels[0].trackId == tracks[0].trackId);
    CHECK (levels[0].leftDb > -10.0f);     // a 0.5 sine is about -6 dB
    CHECK (levels[0].leftDb < 0.0f);
    CHECK (levels[1].leftDb < -60.0f);     // the empty track
    CHECK (levels[2].trackId == 0);
    CHECK (levels[2].leftDb > -10.0f);     // master

    REQUIRE (bus.execute (std::make_unique<engine::SetTrackFlagCommand> (session, tracks[0].trackId,
                                                                        engine::SetTrackFlagCommand::Flag::mute, true)).wasOk());
    run (0.3);
    (void) session.getMeterLevels();       // peaks from before the mute
    run (0.3);
    levels = session.getMeterLevels();
    CHECK (levels[2].leftDb < -60.0f);
    REQUIRE (bus.undo().wasOk());   // unmute

    // While playing: delete the sounding track (Tracktion rebuilds the playback
    // graph and deletes its meter) and read the meters; undo brings it back.
    REQUIRE (bus.execute (std::make_unique<engine::DeleteTrackCommand> (session, tracks[0].trackId)).wasOk());
    run (0.3);
    levels = session.getMeterLevels();
    REQUIRE (levels.size() == 2);
    CHECK (levels[0].trackId == tracks[1].trackId);
    REQUIRE (bus.undo().wasOk());
    run (0.2);
    (void) session.getMeterLevels();   // registers the restored track's meter
    runUntilMasterSounds();
    run (0.3);                          // fresh peaks (and the restored track's meter catches up)
    levels = session.getMeterLevels();
    REQUIRE (levels.size() == 3);
    CHECK (levels[0].trackId == tracks[0].trackId);
    CHECK (levels[0].leftDb > -10.0f);
    CHECK (levels[2].leftDb > -10.0f);
    session.stop();

    // Deleting a track while its meter is registered is safe.
    REQUIRE (bus.execute (std::make_unique<engine::DeleteTrackCommand> (session, tracks[1].trackId)).wasOk());
    CHECK (session.getMeterLevels().size() == 2);
}
