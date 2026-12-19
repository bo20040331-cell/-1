// SPDX-License-Identifier: AGPL-3.0-only
// M3g: tempo changes in the Edit.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/AutomationCommands.h"
#include "aurora/engine/EffectCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/MidiCommands.h"
#include "aurora/engine/MidiFileIO.h"
#include "aurora/engine/TrackCommands.h"
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectDocument.h"
#include "EngineTestHost.h"
#include "EngineTestUtils.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace aurora;
using Catch::Approx;
using tests::TempFolder;
using tests::toPath;

namespace
{
    engine::EngineHost& getHost()   { return tests::getEngineHost(); }

    /** An instrument track with a MIDI clip at `startBeat` holding one note on its first beat. */
    engine::ClipId addNoteClip (engine::EditSession& session, commands::CommandBus& bus, double startBeat)
    {
        auto track = std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::instrument);
        auto* rawTrack = track.get();
        REQUIRE (bus.execute (std::move (track)).wasOk());

        auto clip = std::make_unique<engine::CreateMidiClipCommand> (session, rawTrack->getTrackId(), startBeat, 4.0);
        auto* rawClip = clip.get();
        REQUIRE (bus.execute (std::move (clip)).wasOk());
        REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, rawClip->getClipId(),
                                                                         std::vector<engine::MidiNoteInfo> { { 69, 0.0, 0.5, 110 } })).wasOk());
        return rawClip->getClipId();
    }
}

TEST_CASE ("The Edit's tempo map follows the project's tempo changes", "[engine][tempo]")
{
    engine::EditSession session (getHost());
    project::ProjectSettings settings;
    settings.tempoChanges = { { 8.0, 60.0 }, { 12.0, 240.0 } };
    session.applySettings (settings);

    const project::TempoMap map (settings);
    for (double beat : { 0.0, 4.0, 8.0, 10.0, 12.0, 16.0, 31.5 })
        CHECK (session.beatsToSeconds (beat) == Approx (map.beatsToSeconds (beat)).margin (1.0e-9));
    CHECK (session.beatsToSeconds (10.0) == Approx (6.0));   // a step at beat 8, not a ramp
    CHECK (session.secondsToBeats (9.0) == Approx (16.0));
    CHECK (session.getTempoBpm() == Approx (120.0));

    // Tempo-map beat positions follow the time-signature denominator, while
    // the engine's MIDI positions remain quarter-note beats. Six eighth-note
    // beats therefore map to three engine beats in 6/8.
    settings.timeSignature = { 6, 8 };
    settings.tempoChanges = { { 6.0, 60.0 } };
    session.applySettings (settings);
    const project::TempoMap eighths (settings);
    for (double quarterNoteBeat : { 1.5, 3.0, 4.5 })
        CHECK (session.beatsToSeconds (quarterNoteBeat)
               == Approx (eighths.quarterNotesToSeconds (quarterNoteBeat)).margin (1.0e-9));
    CHECK (eighths.beatsToSeconds (6.0) == Approx (session.beatsToSeconds (3.0)).margin (1.0e-9));

    // Removing them: one tempo again.
    settings.timeSignature = { 4, 4 };
    settings.tempoChanges.clear();
    session.applySettings (settings);
    CHECK (session.beatsToSeconds (16.0) == Approx (8.0));
}

TEST_CASE ("Clips keep their beats when a tempo change is added and undone", "[engine][tempo][render]")
{
    TempFolder temp;
    const auto wav = tests::writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.5f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    project::ProjectSettings settings;   // 120 BPM: a beat is 0.5 s
    session.applySettings (settings);

    // A MIDI note at beat 16 (8 s) and an audio clip at beat 12 (6 s).
    const auto midiClip = addNoteClip (session, bus, 16.0);
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto audio = session.getAudioClips().at (0);
    REQUIRE (bus.execute (std::make_unique<engine::MoveClipCommand> (session, audio.clipId, audio.trackId, 6.0)).wasOk());
    CHECK (session.findMidiClip (midiClip)->startSeconds == Approx (8.0));
    CHECK (session.measureOutputPeak (8.0, 8.3) > 0.05f);

    // From beat 8 on, 60 BPM: beat 12 is at 8 s, beat 16 at 12 s.
    REQUIRE (bus.execute (std::make_unique<project::SetTempoChangesCommand> (settings, std::vector<project::TempoChange> { { 8.0, 60.0 } })).wasOk());
    session.applySettings (settings);
    CHECK (session.findMidiClip (midiClip)->startSeconds == Approx (12.0).margin (1.0e-6));
    CHECK (session.findMidiClip (midiClip)->startBeat == Approx (16.0).margin (1.0e-6));
    CHECK (session.getAudioClips().at (0).startSeconds == Approx (8.0).margin (1.0e-6));
    CHECK (session.getAudioClips().at (0).lengthSeconds == Approx (1.0).margin (1.0e-6));   // audio is not stretched
    CHECK (session.measureOutputPeak (10.0, 11.5) < 0.001f);   // between the audio (8-9 s) and the note
    CHECK (session.measureOutputPeak (12.0, 12.3) > 0.05f);   // the note plays at its beat
    CHECK (session.measureOutputPeak (8.1, 8.9) > 0.3f);      // the audio at its beat

    // Undo: back to one tempo and the old times.
    REQUIRE (bus.undo().wasOk());
    session.applySettings (settings);
    CHECK (settings.tempoChanges.empty());
    CHECK (session.findMidiClip (midiClip)->startSeconds == Approx (8.0).margin (1.0e-6));
    CHECK (session.getAudioClips().at (0).startSeconds == Approx (6.0).margin (1.0e-6));
    CHECK (session.measureOutputPeak (8.0, 8.3) > 0.05f);

    REQUIRE (bus.redo().wasOk());
    session.applySettings (settings);
    CHECK (session.findMidiClip (midiClip)->startSeconds == Approx (12.0).margin (1.0e-6));
}

TEST_CASE ("Automation points keep their beats when the tempo changes", "[engine][tempo][automation]")
{
    TempFolder temp;
    const auto wav = tests::writeSineWav (temp.folder.getChildFile ("tone.wav"), 12.0, 0.5f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    project::ProjectSettings settings;   // 120 BPM: a beat is 0.5 s
    session.applySettings (settings);

    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks().at (0).trackId;
    // Full volume up to beat 12 (6 s), silent from beat 14 (7 s) on.
    REQUIRE (bus.execute (std::make_unique<engine::SetAutomationCommand> (session, track, 0, "volume",
                 std::vector<engine::AutomationPoint> { { 6.0, 0.0f }, { 7.0, -60.0f } })).wasOk());
    // An effect setting too (Tracktion itself moves only volume and pan): the delay's mix at beats 12 and 14.
    auto addDelay = std::make_unique<engine::AddEffectCommand> (session, track, engine::EffectKind::delay);
    auto* addDelayRaw = addDelay.get();
    REQUIRE (bus.execute (std::move (addDelay)).wasOk());
    const auto delay = addDelayRaw->getEffectId();
    REQUIRE (bus.execute (std::make_unique<engine::SetAutomationCommand> (session, track, delay, "mix proportion",
                 std::vector<engine::AutomationPoint> { { 6.0, 0.0f }, { 7.0, 0.5f } })).wasOk());
    REQUIRE (session.getAutomation (track, delay, "mix proportion").size() == 2);
    CHECK (session.measureOutputPeak (5.0, 5.9) > 0.3f);
    CHECK (session.measureOutputPeak (7.5, 9.0) < 0.005f);

    // From beat 8 (4 s) on, 60 BPM: beat 12 is at 8 s, beat 14 at 10 s.
    REQUIRE (bus.execute (std::make_unique<project::SetTempoChangesCommand> (settings, std::vector<project::TempoChange> { { 8.0, 60.0 } })).wasOk());
    session.applySettings (settings);
    auto points = session.getAutomation (track, 0, "volume");
    REQUIRE (points.size() == 2);
    CHECK (points[0].seconds == Approx (8.0).margin (1.0e-6));
    CHECK (points[1].seconds == Approx (10.0).margin (1.0e-6));
    CHECK (session.measureOutputPeak (7.0, 7.9) > 0.3f);     // still loud: the fade starts at beat 12, now 8 s
    auto effectPoints = session.getAutomation (track, delay, "mix proportion");
    REQUIRE (effectPoints.size() == 2);
    CHECK (effectPoints[0].seconds == Approx (8.0).margin (1.0e-6));
    CHECK (effectPoints[1].seconds == Approx (10.0).margin (1.0e-6));
    CHECK (session.measureOutputPeak (10.5, 11.5) < 0.005f);

    // Undo: back at 6 s and 7 s.
    REQUIRE (bus.undo().wasOk());
    session.applySettings (settings);
    points = session.getAutomation (track, 0, "volume");
    REQUIRE (points.size() == 2);
    CHECK (points[0].seconds == Approx (6.0).margin (1.0e-6));
    CHECK (points[1].seconds == Approx (7.0).margin (1.0e-6));
    effectPoints = session.getAutomation (track, delay, "mix proportion");
    REQUIRE (effectPoints.size() == 2);
    CHECK (effectPoints[0].seconds == Approx (6.0).margin (1.0e-6));
    CHECK (effectPoints[1].seconds == Approx (7.0).margin (1.0e-6));
    CHECK (session.measureOutputPeak (7.5, 9.0) < 0.005f);
}

TEST_CASE ("Tempo changes survive save and reopen; version 2 projects open with none", "[engine][tempo][project]")
{
    TempFolder temp;
    const auto folder = temp.folder.getChildFile ("Song.aurora");

    {
        engine::EditSession session (getHost());
        project::ProjectDocument document;
        document.setContent (&session);
        document.addListener ([&] { session.applySettings (document.getSettings()); });
        session.applySettings (document.getSettings());
        const auto midiClip = addNoteClip (session, document.getCommandBus(), 16.0);
        REQUIRE (document.execute (std::make_unique<project::SetTempoChangesCommand> (
                     document.getSettingsForCommands(), std::vector<project::TempoChange> { { 8.0, 60.0 } })).wasOk());
        CHECK (session.findMidiClip (midiClip)->startSeconds == Approx (12.0).margin (1.0e-6));
        REQUIRE (document.saveAs (toPath (folder)).wasOk());
        document.setContent (nullptr);
    }

    {
        engine::EditSession session (getHost());
        project::ProjectDocument document;
        document.setContent (&session);
        REQUIRE (document.open (toPath (folder)).wasOk());
        session.applySettings (document.getSettings());
        REQUIRE (document.getSettings().tempoChanges == std::vector<project::TempoChange> { { 8.0, 60.0 } });
        REQUIRE (session.getMidiClips().size() == 1);
        CHECK (session.getMidiClips()[0].startSeconds == Approx (12.0).margin (1.0e-6));
        CHECK (session.measureOutputPeak (12.0, 12.3) > 0.05f);
        document.setContent (nullptr);
    }

    // The same project as format version 2 (before M3g): no tempo changes. Its
    // Edit was written with one tempo, so the note is at 8 s again.
    {
        const auto json = folder.getChildFile ("project.json");
        auto text = json.loadFileAsString();
        REQUIRE (text.contains ("\"version\": 3"));
        text = text.replace ("\"version\": 3", "\"version\": 2");
        REQUIRE (json.replaceWithText (text));
    }
    {
        engine::EditSession session (getHost());
        project::ProjectDocument document;
        document.setContent (&session);
        REQUIRE (document.open (toPath (folder)).wasOk());
        session.applySettings (document.getSettings());
        CHECK (document.getSettings().tempoChanges.empty());
        REQUIRE (session.getMidiClips().size() == 1);
        CHECK (session.getMidiClips()[0].startBeat == Approx (16.0).margin (1.0e-6));   // on its beat
        CHECK (session.getMidiClips()[0].startSeconds == Approx (8.0).margin (1.0e-6));
        document.setContent (nullptr);
    }
}

TEST_CASE ("Exported MIDI files carry the tempo changes", "[engine][tempo][midi][file]")
{
    TempFolder temp;
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    addNoteClip (session, bus, 16.0);

    const auto target = temp.folder.getChildFile ("tempo.mid");
    const std::vector<project::TempoChange> changes { { 8.0, 60.0 }, { 12.5, 150.0 } };
    CHECK (engine::writeMidiFile (session, target, 120.0, 4, 4, { { 0.0, 90.0 } }).failed());   // invalid list
    REQUIRE (engine::writeMidiFile (session, target, 120.0, 4, 4, changes).wasOk());

    juce::FileInputStream in (target);
    juce::MidiFile midi;
    REQUIRE (midi.readFrom (in));
    const auto ticks = (double) midi.getTimeFormat();
    std::vector<std::pair<double, double>> tempos;   // (beat, bpm)
    for (int t = 0; t < midi.getNumTracks(); ++t)
        for (const auto* e : *midi.getTrack (t))
            if (e->message.isTempoMetaEvent())
                tempos.push_back ({ e->message.getTimeStamp() / ticks, 60.0 / e->message.getTempoSecondsPerQuarterNote() });

    REQUIRE (tempos.size() == 3);
    CHECK (tempos[0].first == 0.0);
    CHECK (tempos[0].second == Approx (120.0).margin (0.01));
    CHECK (tempos[1].first == 8.0);
    CHECK (tempos[1].second == Approx (60.0).margin (0.01));
    CHECK (tempos[2].first == 12.5);
    CHECK (tempos[2].second == Approx (150.0).margin (0.01));

    // The notes are still where they were (beats do not change with tempo).
    std::vector<engine::MidiFileTrack> tracks;
    REQUIRE (engine::readMidiFile (target, tracks).wasOk());
    REQUIRE (tracks.size() == 1);
    REQUIRE (tracks[0].notes.size() == 1);
    CHECK (tracks[0].notes[0].startBeat == Approx (16.0));

    // A 6/8 tempo change at six denominator-note beats is written at three
    // MIDI quarter-note beats, the same time as the engine applies it.
    const auto eighthsTarget = temp.folder.getChildFile ("tempo-6-8.mid");
    REQUIRE (engine::writeMidiFile (session, eighthsTarget, 120.0, 6, 8, { { 6.0, 60.0 } }).wasOk());
    juce::FileInputStream eighthsInput (eighthsTarget);
    juce::MidiFile eighthsMidi;
    REQUIRE (eighthsMidi.readFrom (eighthsInput));
    std::vector<double> eighthsTempoTicks;
    for (int t = 0; t < eighthsMidi.getNumTracks(); ++t)
        for (const auto* e : *eighthsMidi.getTrack (t))
            if (e->message.isTempoMetaEvent() && e->message.getTempoSecondsPerQuarterNote() > 0.75)
                eighthsTempoTicks.push_back (e->message.getTimeStamp() / ticks);
    REQUIRE (eighthsTempoTicks.size() == 1);
    CHECK (eighthsTempoTicks[0] == Approx (3.0));
}
