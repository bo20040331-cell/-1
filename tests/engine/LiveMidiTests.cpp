// SPDX-License-Identifier: AGPL-3.0-only
// M3f: playing an instrument track from a MIDI keyboard.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/EffectCommands.h"
#include "aurora/engine/TrackCommands.h"
#include "aurora/engine/testing/HostedAudio.h"
#include "EngineTestHost.h"
#include "EngineTestUtils.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace aurora;
using tests::TempFolder;
using tests::toPath;

namespace
{
    engine::EngineHost& getHost()   { return tests::getEngineHost(); }

    engine::TrackId addTrack (engine::EditSession& s, commands::CommandBus& bus, engine::TrackKind kind)
    {
        auto command = std::make_unique<engine::AddTrackCommand> (s, -1, kind);
        auto* raw = command.get();
        REQUIRE (bus.execute (std::move (command)).wasOk());
        return raw->getTrackId();
    }

    /** Runs the virtual audio device. `messages` go in at the start of the
        first block, as if played on a keyboard. Returns the output's peak. */
    struct Player
    {
        engine::testing::HostedAudio& audio;

        float run (double seconds, std::vector<juce::MidiMessage> messages = {})
        {
            juce::AudioBuffer<float> buffer (2, audio.getBlockSize());
            float peak = 0.0f;
            const int blocks = (int) std::ceil (seconds * audio.getSampleRate() / audio.getBlockSize());
            for (int b = 0; b < blocks; ++b)
            {
                juce::MidiBuffer midi;
                if (b == 0)
                    for (const auto& m : messages)
                        midi.addEvent (m, 0);

                buffer.clear();
                audio.process (buffer, midi);
                peak = std::max (peak, buffer.getMagnitude (0, buffer.getNumSamples()));
            }
            return peak;
        }

        float noteOn (int pitch)    { return run (0.3, { juce::MidiMessage::noteOn (1, pitch, (juce::uint8) 110) }); }
        float noteOff (int pitch)   { return run (0.05, { juce::MidiMessage::noteOff (1, pitch) }); }
        float silence()             { run (0.6); return run (0.2); }   // release, then measure
    };

    std::string hostedMidiInput (const engine::EditSession& session)
    {
        for (const auto& input : session.getMidiInputs())
            if (input.name == "MIDI Input")   // Tracktion's virtual device input
                return input.id;
        return {};
    }
}

TEST_CASE ("A MIDI keyboard plays the chosen instrument track, live", "[engine][midi][live]")
{
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    Player player { audio };
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto audioTrack = addTrack (session, bus, engine::TrackKind::audio);
    const auto synthTrack = addTrack (session, bus, engine::TrackKind::instrument);

    const auto input = hostedMidiInput (session);
    REQUIRE_FALSE (input.empty());

    // Nothing is routed yet: playing is silent.
    player.run (0.2);
    CHECK (player.noteOn (69) < 0.001f);
    player.noteOff (69);

    CHECK (session.setLiveMidiInput ("no such input").failed());
    CHECK (session.getLiveMidiInput().empty());
    CHECK (session.setLiveMidiTrack (audioTrack).failed());   // no synth
    CHECK (session.setLiveMidiTrack (12345).failed());
    CHECK (session.getLiveMidiTrack() == 0);

    REQUIRE (session.setLiveMidiInput (input).wasOk());
    CHECK (session.getLiveMidiInput() == input);
    CHECK (player.noteOn (69) < 0.001f);   // an input, but no track yet
    player.noteOff (69);

    REQUIRE (session.setLiveMidiTrack (synthTrack).wasOk());
    CHECK (session.getLiveMidiTrack() == synthTrack);
    player.run (0.1);   // the playback graph picks up the new routing
    CHECK (player.noteOn (69) > 0.05f);
    CHECK (player.run (0.2) > 0.05f);   // held
    player.noteOff (69);
    CHECK (player.silence() < 0.001f);   // released

    // Not a project change, and the transport stays stopped.
    CHECK (bus.getNumUndoSteps() == 2);
    CHECK_FALSE (session.isPlaying());

    // Switching the track releases what is held on the old one.
    const auto secondSynth = addTrack (session, bus, engine::TrackKind::instrument);
    REQUIRE (session.setLiveMidiTrack (synthTrack).wasOk());
    CHECK (player.noteOn (64) > 0.05f);
    REQUIRE (session.setLiveMidiTrack (secondSynth).wasOk());
    CHECK (player.silence() < 0.001f);   // the old note stopped although no note-off came
    CHECK (player.noteOn (64) > 0.05f);   // the new track plays
    player.noteOff (64);
    CHECK (player.silence() < 0.001f);

    // Turning the input off silences the keyboard.
    REQUIRE (session.setLiveMidiInput ("").wasOk());
    player.run (0.1);
    CHECK (player.noteOn (64) < 0.001f);
    player.noteOff (64);

    // Choosing no track does too.
    REQUIRE (session.setLiveMidiInput (input).wasOk());
    REQUIRE (session.setLiveMidiTrack (0).wasOk());
    player.run (0.1);
    CHECK (player.noteOn (64) < 0.001f);
    player.noteOff (64);
}

TEST_CASE ("Deleting the live track stops the keyboard; routing is never saved", "[engine][midi][live]")
{
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    Player player { audio };
    TempFolder temp;
    const auto folder = temp.folder.getChildFile ("Song");

    {
        engine::EditSession session (getHost());
        commands::CommandBus bus;
        const auto synthTrack = addTrack (session, bus, engine::TrackKind::instrument);
        REQUIRE (session.setLiveMidiInput (hostedMidiInput (session)).wasOk());
        REQUIRE (session.setLiveMidiTrack (synthTrack).wasOk());
        player.run (0.1);
        CHECK (player.noteOn (60) > 0.05f);
        player.noteOff (60);
        player.silence();

        REQUIRE (session.saveContent (toPath (folder)).wasOk());
        REQUIRE (session.writeSnapshot (toPath (temp.folder.getChildFile ("Snapshot"))).wasOk());
        for (const auto& file : { folder.getChildFile (engine::EditSession::editFileName),
                                  temp.folder.getChildFile ("Snapshot").getChildFile (engine::EditSession::editFileName) })
        {
            const auto text = file.loadFileAsString();
            CHECK (text.contains ("4osc"));   // the instrument track is there
            CHECK_FALSE (text.contains ("INPUTDEVICEDESTINATION"));
        }

        REQUIRE (bus.execute (std::make_unique<engine::DeleteTrackCommand> (session, synthTrack)).wasOk());
        CHECK (session.getLiveMidiTrack() == 0);
        player.run (0.1);
        CHECK (player.noteOn (60) < 0.001f);
        player.noteOff (60);

        // Undo brings the track back; the keyboard stays off until it is chosen again.
        REQUIRE (bus.undo().wasOk());
        CHECK (session.getLiveMidiTrack() == 0);
        player.run (0.1);
        CHECK (player.noteOn (60) < 0.001f);
        player.noteOff (60);
        REQUIRE (session.setLiveMidiTrack (synthTrack).wasOk());
        player.run (0.1);
        CHECK (player.noteOn (60) > 0.05f);
        player.noteOff (60);
        player.silence();
    }

    // Opening the project routes nothing until a track is chosen.
    engine::EditSession reopened (getHost());
    REQUIRE (reopened.loadContent (toPath (folder), 2).wasOk());
    REQUIRE (reopened.getAudioTracks().size() == 1);
    CHECK (reopened.getLiveMidiTrack() == 0);
    player.run (0.2);
    CHECK (player.noteOn (60) < 0.001f);
    player.noteOff (60);
}

TEST_CASE ("The keyboard still plays after a delay length change rebuilds the playback (stopped)", "[engine][midi][live][effects]")
{
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    Player player { audio };
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto synthTrack = addTrack (session, bus, engine::TrackKind::instrument);
    auto add = std::make_unique<engine::AddEffectCommand> (session, synthTrack, engine::EffectKind::delay);
    auto* addRaw = add.get();
    REQUIRE (bus.execute (std::move (add)).wasOk());

    REQUIRE (session.setLiveMidiInput (hostedMidiInput (session)).wasOk());
    REQUIRE (session.setLiveMidiTrack (synthTrack).wasOk());
    player.run (0.1);
    CHECK (player.noteOn (60) > 0.05f);
    player.noteOff (60);
    player.run (2.0);   // let the echoes die away

    // A longer delay releases the playback graph (it sizes its buffer when the graph is built).
    REQUIRE (bus.execute (std::make_unique<engine::SetEffectParameterCommand> (session, synthTrack, addRaw->getEffectId(),
                                                                               "length", 1200.0f)).wasOk());
    CHECK_FALSE (session.isPlaying());
    player.run (0.1);
    CHECK (player.noteOn (60) > 0.05f);   // the keyboard was not cut off
    player.noteOff (60);
}
