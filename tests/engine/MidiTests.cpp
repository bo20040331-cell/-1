// SPDX-License-Identifier: AGPL-3.0-only
// M3a engine tests: instrument tracks with the built-in synth, MIDI clips and
// note editing. Sound is checked by rendering the Edit offline.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/MidiCommands.h"
#include "aurora/engine/MidiFileIO.h"
#include "aurora/engine/TrackCommands.h"
#include "aurora/project/ProjectDocument.h"
#include "aurora/engine/testing/HostedAudio.h"
#include "EngineTestHost.h"
#include "EngineTestUtils.h"
#include "../../core/engine/src/SafeFileReplace.h"

#include <catch2/catch_approx.hpp>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace aurora;
using Catch::Approx;
using tests::TempFolder;
using tests::toPath;

namespace
{
    engine::EngineHost& getHost()   { return tests::getEngineHost(); }

    engine::TrackId addInstrumentTrack (engine::EditSession& s, commands::CommandBus& bus)
    {
        auto command = std::make_unique<engine::AddTrackCommand> (s, -1, engine::TrackKind::instrument);
        auto* raw = command.get();
        REQUIRE (bus.execute (std::move (command)).wasOk());
        return raw->getTrackId();
    }

    engine::ClipId createClip (engine::EditSession& s, commands::CommandBus& bus, engine::TrackId track,
                               double startBeat, double lengthBeats)
    {
        auto command = std::make_unique<engine::CreateMidiClipCommand> (s, track, startBeat, lengthBeats);
        auto* raw = command.get();
        REQUIRE (bus.execute (std::move (command)).wasOk());
        return raw->getClipId();
    }

    engine::MidiNoteInfo note (int pitch, double start, double length = 1.0, int velocity = 100)
    {
        return { pitch, start, length, velocity };
    }

    std::vector<engine::MidiNoteInfo> notesOf (const engine::EditSession& s, engine::ClipId id)
    {
        const auto clip = s.findMidiClip (id);
        REQUIRE (clip);
        return clip->notes;
    }

    /** Exports the project and returns the main frequency of [from, to) seconds
        of the left channel, by counting zero crossings (the synth starts as a sine). */
    double renderedFrequency (engine::EditSession& s, const juce::File& wavFile, double from, double to)
    {
        REQUIRE (s.exportWav (wavFile, { 44100.0, 24 }).wasOk());
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (wavFile.createInputStream().release(), true));
        REQUIRE (reader != nullptr);

        const auto first = (juce::int64) (from * reader->sampleRate);
        const auto count = (int) ((to - from) * reader->sampleRate);
        juce::AudioBuffer<float> buffer (2, count);
        REQUIRE (reader->read (&buffer, 0, count, first, true, true));

        int crossings = 0;
        for (int i = 1; i < count; ++i)
            if ((buffer.getSample (0, i - 1) < 0.0f) != (buffer.getSample (0, i) < 0.0f))
                ++crossings;

        return crossings / 2.0 / (to - from);
    }

    /** Exports the project and returns how bright [from, to) seconds of the
        left channel sound: RMS of the sample-to-sample difference divided by
        the RMS. A 440 Hz sine gives about 0.06; a saw, with its many
        harmonics, several times more. */
    double renderedBrightness (engine::EditSession& s, const juce::File& wavFile, double from, double to)
    {
        REQUIRE (s.exportWav (wavFile, { 44100.0, 24 }).wasOk());
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (wavFile.createInputStream().release(), true));
        REQUIRE (reader != nullptr);

        const auto first = (juce::int64) (from * reader->sampleRate);
        const auto count = (int) ((to - from) * reader->sampleRate);
        juce::AudioBuffer<float> buffer (2, count);
        REQUIRE (reader->read (&buffer, 0, count, first, true, true));

        double sum = 0.0, diffSum = 0.0;
        for (int i = 1; i < count; ++i)
        {
            const double x = buffer.getSample (0, i), d = x - buffer.getSample (0, i - 1);
            sum += x * x;
            diffSum += d * d;
        }
        REQUIRE (sum > 0.0);
        return std::sqrt (diffSum / sum);
    }

    void setSound (engine::EditSession& s, commands::CommandBus& bus, engine::TrackId track, const std::string& preset)
    {
        REQUIRE (bus.execute (std::make_unique<engine::SetInstrumentPresetCommand> (s, track, preset)).wasOk());
    }
}

TEST_CASE ("Add Instrument Track adds a track with the built-in synth; undo and redo keep its id", "[engine][midi][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;

    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    const auto instrument = addInstrumentTrack (session, bus);
    CHECK (bus.getUndoDescription() == "Add Instrument Track");

    const auto tracks = session.getAudioTracks();
    REQUIRE (tracks.size() == 2);
    CHECK_FALSE (tracks[0].instrument);
    CHECK (tracks[1].instrument);
    CHECK (tracks[1].trackId == instrument);
    CHECK (session.isInstrumentTrack (instrument));
    CHECK_FALSE (session.isInstrumentTrack (tracks[0].trackId));

    REQUIRE (bus.undo().wasOk());
    CHECK (session.getNumAudioTracks() == 1);
    REQUIRE (bus.redo().wasOk());
    CHECK (session.getTrackIndex (instrument) == 1);
    CHECK (session.isInstrumentTrack (instrument));
}

TEST_CASE ("MIDI clips only go on instrument tracks, at valid beats", "[engine][midi][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;

    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    const auto audioTrack = session.getAudioTracks()[0].trackId;
    const auto instrument = addInstrumentTrack (session, bus);

    CHECK (bus.execute (std::make_unique<engine::CreateMidiClipCommand> (session, audioTrack, 0.0, 4.0)).failed());
    CHECK (bus.execute (std::make_unique<engine::CreateMidiClipCommand> (session, instrument, -1.0, 4.0)).failed());
    CHECK (bus.execute (std::make_unique<engine::CreateMidiClipCommand> (session, instrument, 0.0, 0.0)).failed());
    CHECK (bus.execute (std::make_unique<engine::CreateMidiClipCommand> (session, 12345, 0.0, 4.0)).failed());
    CHECK (bus.getNumUndoSteps() == 2);

    // At 120 BPM a beat is half a second.
    const auto clip = createClip (session, bus, instrument, 4.0, 8.0);
    const auto info = session.findMidiClip (clip);
    REQUIRE (info);
    CHECK (info->trackId == instrument);
    CHECK (info->trackIndex == 1);
    CHECK (info->startSeconds == Approx (2.0));
    CHECK (info->lengthSeconds == Approx (4.0));
    CHECK (info->startBeat == Approx (4.0));
    CHECK (info->lengthBeats == Approx (8.0));
    CHECK (info->contentStartBeat == Approx (0.0));
    CHECK (info->contentEndBeat == Approx (8.0));
    CHECK (info->notes.empty());
    CHECK (session.getContentEndSeconds() == Approx (6.0));
    CHECK (session.getAudioClips().empty());   // MIDI clips are not audio clips

    REQUIRE (bus.undo().wasOk());
    CHECK (session.getMidiClips().empty());
    REQUIRE (bus.redo().wasOk());
    CHECK (session.findMidiClip (clip));   // the same id

    // A MIDI clip cannot be moved onto an audio track.
    CHECK (bus.execute (std::make_unique<engine::MoveClipCommand> (session, clip, audioTrack, 0.0)).failed());
    CHECK (session.findMidiClip (clip)->trackId == instrument);
}

TEST_CASE ("Note commands add, change and delete notes; undo and redo restore them exactly", "[engine][midi][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 8.0);

    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip,
                          std::vector { note (60, 0.0), note (64, 1.0, 0.5, 80), note (67, 2.0, 2.0, 127) })).wasOk());
    CHECK (bus.getUndoDescription() == "Add Notes");
    const auto added = notesOf (session, clip);
    REQUIRE (added.size() == 3);
    CHECK (added[1] == note (64, 1.0, 0.5, 80));

    // Invalid notes and duplicates are refused without changing anything.
    CHECK (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (128, 0.0) })).failed());
    CHECK (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (61, 0.0, 1.0, 0) })).failed());
    CHECK (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (62, -0.5) })).failed());
    CHECK (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (62, 0.0, 0.0) })).failed());
    CHECK (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (60, 0.0, 3.0) })).failed());
    CHECK (bus.execute (std::make_unique<engine::DeleteNotesCommand> (session, clip, std::vector { note (59, 0.0) })).failed());
    CHECK (notesOf (session, clip) == added);
    CHECK (bus.getNumUndoSteps() == 3);

    // Move one note up and later, change another's velocity, in one step.
    REQUIRE (bus.execute (std::make_unique<engine::ChangeNotesCommand> (session, clip, std::vector {
        engine::NoteChange { note (60, 0.0), note (62, 3.0) },
        engine::NoteChange { note (64, 1.0, 0.5, 80), note (64, 1.0, 0.5, 30) } }, "Move Notes")).wasOk());
    CHECK (bus.getUndoDescription() == "Move Notes");
    const auto changed = notesOf (session, clip);
    REQUIRE (changed.size() == 3);
    CHECK (changed[0] == note (64, 1.0, 0.5, 30));
    CHECK (changed[1] == note (67, 2.0, 2.0, 127));
    CHECK (changed[2] == note (62, 3.0));

    // Two notes can swap places in one change.
    REQUIRE (bus.execute (std::make_unique<engine::ChangeNotesCommand> (session, clip, std::vector {
        engine::NoteChange { note (67, 2.0, 2.0, 127), note (62, 3.0, 2.0, 127) },
        engine::NoteChange { note (62, 3.0), note (67, 2.0) } })).wasOk());
    CHECK (notesOf (session, clip).size() == 3);

    REQUIRE (bus.execute (std::make_unique<engine::DeleteNotesCommand> (session, clip, std::vector { note (64, 1.0, 0.5, 30) })).wasOk());
    CHECK (bus.getUndoDescription() == "Delete Note");
    CHECK (notesOf (session, clip).size() == 2);

    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    CHECK (notesOf (session, clip) == added);
    REQUIRE (bus.undo().wasOk());
    CHECK (notesOf (session, clip).empty());

    for (int i = 0; i < 4; ++i)
        REQUIRE (bus.redo().wasOk());
    const auto redone = notesOf (session, clip);
    REQUIRE (redone.size() == 2);
    CHECK (redone[0] == note (67, 2.0));            // sorted by start
    CHECK (redone[1] == note (62, 3.0, 2.0, 127));
}

TEST_CASE ("Notes on an instrument track make sound at their pitch, only while they play", "[engine][midi][render]")
{
    TempFolder temp;
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 8.0);

    // An empty MIDI clip is silent.
    CHECK (session.measureOutputPeak (0.0, 4.0) < 0.001f);

    // A4 (440 Hz) for beats 2-4, i.e. 1 s to 2 s at 120 BPM.
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (69, 2.0, 2.0) })).wasOk());
    CHECK (session.measureOutputPeak (1.2, 1.8) > 0.05f);
    CHECK (session.measureOutputPeak (0.0, 0.9) < 0.001f);   // before the note
    CHECK (session.measureOutputPeak (2.6, 3.8) < 0.001f);   // after it has faded out

    CHECK (renderedFrequency (session, temp.folder.getChildFile ("a4.wav"), 1.2, 1.8) == Approx (440.0).epsilon (0.03));

    // Moving it an octave up doubles the frequency.
    REQUIRE (bus.execute (std::make_unique<engine::ChangeNotesCommand> (session, clip, std::vector {
        engine::NoteChange { note (69, 2.0, 2.0), note (81, 2.0, 2.0) } })).wasOk());
    CHECK (renderedFrequency (session, temp.folder.getChildFile ("a5.wav"), 1.2, 1.8) == Approx (880.0).epsilon (0.03));

    // Mute silences it; undo of the note silences it too.
    REQUIRE (bus.execute (std::make_unique<engine::SetTrackFlagCommand> (session, track, engine::SetTrackFlagCommand::Flag::mute, true)).wasOk());
    CHECK (session.measureOutputPeak (1.2, 1.8) < 0.001f);
    REQUIRE (bus.undo().wasOk());
    CHECK (session.measureOutputPeak (1.2, 1.8) > 0.05f);
    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    CHECK (notesOf (session, clip).empty());
    CHECK (session.measureOutputPeak (1.2, 1.8) < 0.001f);
}

TEST_CASE ("MIDI clips move, trim, split and delete with the clip commands", "[engine][midi][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto other = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 8.0);
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip,
                          std::vector { note (69, 0.0, 1.0), note (69, 6.0, 1.0) })).wasOk());

    // Move to the other track, 2 s later: the sound moves with it.
    REQUIRE (bus.execute (std::make_unique<engine::MoveClipCommand> (session, clip, other, 2.0)).wasOk());
    CHECK (session.findMidiClip (clip)->trackId == other);
    CHECK (session.measureOutputPeak (0.0, 1.9) < 0.001f);
    CHECK (session.measureOutputPeak (2.1, 2.4) > 0.05f);
    REQUIRE (bus.undo().wasOk());
    CHECK (session.findMidiClip (clip)->trackId == track);
    CHECK (session.findMidiClip (clip)->notes.size() == 2);

    // Trim the end before the second note: it is kept but no longer heard.
    REQUIRE (bus.execute (std::make_unique<engine::TrimClipCommand> (session, clip, 0.0, 2.0)).wasOk());
    CHECK (session.findMidiClip (clip)->notes.size() == 2);
    CHECK (session.findMidiClip (clip)->lengthBeats == Approx (4.0));
    CHECK (session.measureOutputPeak (2.9, 3.4) < 0.001f);
    REQUIRE (bus.undo().wasOk());
    CHECK (session.measureOutputPeak (3.1, 3.4) > 0.05f);

    // Split at 2 s (beat 4): the right part plays the second note.
    auto split = std::make_unique<engine::SplitClipCommand> (session, clip, 2.0);
    auto* splitRaw = split.get();
    REQUIRE (bus.execute (std::move (split)).wasOk());
    const auto right = session.findMidiClip (splitRaw->getRightClipId());
    REQUIRE (right);
    CHECK (right->startBeat == Approx (4.0));
    CHECK (right->contentStartBeat == Approx (4.0));
    CHECK (session.measureOutputPeak (3.1, 3.4) > 0.05f);
    CHECK (session.measureOutputPeak (0.1, 0.4) > 0.05f);

    REQUIRE (bus.execute (std::make_unique<engine::DeleteClipCommand> (session, right->clipId)).wasOk());
    CHECK (session.measureOutputPeak (3.1, 3.4) < 0.001f);
    REQUIRE (bus.undo().wasOk());
    CHECK (session.measureOutputPeak (3.1, 3.4) > 0.05f);
    REQUIRE (bus.undo().wasOk());   // split
    CHECK (session.getMidiClips().size() == 1);
    REQUIRE (bus.redo().wasOk());
    CHECK (session.findMidiClip (splitRaw->getRightClipId()));
}

TEST_CASE ("Deleting an instrument track and undoing it brings back its synth and notes", "[engine][midi][tracks]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 4.0);
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (60, 0.0, 2.0) })).wasOk());

    REQUIRE (bus.execute (std::make_unique<engine::DeleteTrackCommand> (session, track)).wasOk());
    CHECK (session.getMidiClips().empty());
    CHECK (session.measureOutputPeak (0.1, 0.8) < 0.001f);

    REQUIRE (bus.undo().wasOk());
    CHECK (session.isInstrumentTrack (track));
    CHECK (notesOf (session, clip).size() == 1);
    CHECK (session.measureOutputPeak (0.1, 0.8) > 0.05f);
}

TEST_CASE ("Instrument tracks, MIDI clips and notes are saved and reopened", "[engine][midi][project]")
{
    TempFolder temp;
    const auto projectFolder = temp.folder.getChildFile ("Song.aurora");

    engine::EditSession session (getHost());
    project::ProjectDocument document;
    document.setContent (&session);

    auto add = std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::instrument);
    auto* addRaw = add.get();
    REQUIRE (document.execute (std::move (add)).wasOk());
    auto create = std::make_unique<engine::CreateMidiClipCommand> (session, addRaw->getTrackId(), 2.0, 4.0);
    auto* createRaw = create.get();
    REQUIRE (document.execute (std::move (create)).wasOk());
    const std::vector expected { note (60, 0.0, 0.5, 90), note (72, 1.5, 2.0, 40) };
    REQUIRE (document.execute (std::make_unique<engine::AddNotesCommand> (session, createRaw->getClipId(), expected)).wasOk());
    REQUIRE (document.saveAs (toPath (projectFolder)).wasOk());

    document.createNew();
    CHECK (session.getMidiClips().empty());

    REQUIRE (document.open (toPath (projectFolder)).wasOk());
    const auto clips = session.getMidiClips();
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].startBeat == Approx (2.0));
    CHECK (clips[0].lengthBeats == Approx (4.0));
    CHECK (clips[0].notes == expected);
    CHECK (session.isInstrumentTrack (clips[0].trackId));
    CHECK (session.measureOutputPeak (1.05, 1.2) > 0.05f);

    document.setContent (nullptr);
}

TEST_CASE ("A project with only MIDI exports to WAV with sound", "[engine][midi][export]")
{
    TempFolder temp;
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 4.0);
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (57, 0.0, 2.0) })).wasOk());

    const auto target = temp.folder.getChildFile ("midi.wav");
    REQUIRE (session.exportWav (target).wasOk());

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (target.createInputStream().release(), true));
    REQUIRE (reader != nullptr);
    CHECK ((double) reader->lengthInSamples / reader->sampleRate == Approx (2.0).margin (0.02));   // to the end of the clip
    juce::Range<float> levels[2];
    reader->readMaxLevels (0, reader->lengthInSamples, levels, 2);
    CHECK (levels[0].getEnd() > 0.05f);
}

//==============================================================================
// M3b

TEST_CASE ("Quantize moves note starts to the project grid; undo puts them back", "[engine][midi][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    // The clip starts at beat 0.5, off the grid: quantizing follows the project's beats.
    const auto clip = createClip (session, bus, track, 0.5, 8.0);
    const std::vector played { note (60, 0.1, 0.4), note (62, 1.3, 1.0, 70), note (64, 2.55, 0.5) };
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, played)).wasOk());

    // Only the selected note.
    REQUIRE (bus.execute (std::make_unique<engine::QuantizeNotesCommand> (session, clip, 1.0, std::vector { note (62, 1.3, 1.0, 70) })).wasOk());
    auto notes = notesOf (session, clip);
    CHECK (notes[1] == note (62, 1.5, 1.0, 70));   // project beat 1.8 -> 2.0 = content beat 1.5
    CHECK (notes[0] == played[0]);
    CHECK (notes[2] == played[2]);

    // All notes, to 1/4 beat: lengths and velocities stay.
    REQUIRE (bus.execute (std::make_unique<engine::QuantizeNotesCommand> (session, clip, 0.25)).wasOk());
    CHECK (bus.getUndoDescription() == "Quantize Notes");
    notes = notesOf (session, clip);
    CHECK (notes[0] == note (60, 0.0, 0.4));          // 0.6 -> 0.5
    CHECK (notes[1] == note (62, 1.5, 1.0, 70));
    CHECK (notes[2] == note (64, 2.5, 0.5));          // 3.05 -> 3.0

    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    CHECK (notesOf (session, clip) == played);

    // Two notes of the same pitch landing on one start: refused, nothing changed.
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (60, 0.2, 0.1) })).wasOk());
    const auto before = notesOf (session, clip);
    CHECK (bus.execute (std::make_unique<engine::QuantizeNotesCommand> (session, clip, 1.0)).failed());
    CHECK (notesOf (session, clip) == before);
    CHECK (bus.execute (std::make_unique<engine::QuantizeNotesCommand> (session, clip, 0.0)).failed());
}

TEST_CASE ("Quantize never moves a note before the clip's content; redo repeats it", "[engine][midi][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    // Clip at project beat 3.1: the nearest whole beat to a note at 0.1 (project
    // 3.2) is 3.0, before the clip. The note goes to the next grid line, 4.0.
    const auto clip = createClip (session, bus, track, 3.1, 4.0);
    const std::vector played { note (60, 0.1, 0.5), note (64, 1.5, 0.5) };
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, played)).wasOk());

    REQUIRE (bus.execute (std::make_unique<engine::QuantizeNotesCommand> (session, clip, 1.0)).wasOk());
    const auto quantized = notesOf (session, clip);
    CHECK (quantized[0] == note (60, 0.9, 0.5));   // project 4.0
    CHECK (quantized[1] == note (64, 1.9, 0.5));   // project 4.6 -> 5.0

    REQUIRE (bus.undo().wasOk());
    CHECK (notesOf (session, clip) == played);
    REQUIRE (bus.redo().wasOk());
    CHECK (notesOf (session, clip) == quantized);
}

TEST_CASE ("Previewing a note plays it on the track's synth without changing the project", "[engine][midi][preview]")
{
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    const auto audioTrack = session.getAudioTracks()[0].trackId;
    const auto track = addInstrumentTrack (session, bus);

    auto runPeak = [&audio] (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, audio.getBlockSize());
        float peak = 0.0f;
        for (int b = 0; b < (int) std::ceil (seconds * audio.getSampleRate() / audio.getBlockSize()); ++b)
        {
            buffer.clear();
            audio.process (buffer);
            peak = std::max (peak, buffer.getMagnitude (0, buffer.getNumSamples()));
        }
        return peak;
    };

    CHECK (session.startNotePreview (audioTrack, 60, 100).failed());
    CHECK (session.startNotePreview (track, 128, 100).failed());
    CHECK (session.startNotePreview (track, 60, 0).failed());

    runPeak (0.2);   // the playback graph is running
    CHECK (runPeak (0.2) < 0.001f);

    REQUIRE (session.startNotePreview (track, 69, 110).wasOk());
    CHECK (runPeak (0.3) > 0.05f);
    session.stopNotePreview();
    runPeak (0.5);   // release
    CHECK (runPeak (0.2) < 0.001f);

    CHECK (bus.getNumUndoSteps() == 2);   // nothing was added to the history
    CHECK_FALSE (session.isPlaying());

    // Deleting the track while a note is held stops the note: after undo the
    // track is back, silent.
    REQUIRE (session.startNotePreview (track, 69, 110).wasOk());
    CHECK (runPeak (0.2) > 0.05f);
    REQUIRE (bus.execute (std::make_unique<engine::DeleteTrackCommand> (session, track)).wasOk());
    REQUIRE (bus.undo().wasOk());
    runPeak (0.5);   // release
    CHECK (runPeak (0.2) < 0.001f);
}

//==============================================================================
// M3d: sounds of the built-in synth

TEST_CASE ("The built-in synth has a list of sounds; a new instrument track starts with Sine", "[engine][midi][sound]")
{
    const auto& presets = engine::EditSession::getInstrumentPresets();
    REQUIRE (presets.size() >= 4);
    CHECK (presets.front().id == engine::EditSession::defaultInstrumentPreset);
    for (size_t i = 0; i < presets.size(); ++i)
    {
        CHECK_FALSE (presets[i].name.empty());
        for (size_t j = i + 1; j < presets.size(); ++j)
            CHECK (presets[i].id != presets[j].id);
    }

    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto synthTrack = addInstrumentTrack (session, bus);
    auto addAudio = std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::audio);
    auto* addAudioRaw = addAudio.get();
    REQUIRE (bus.execute (std::move (addAudio)).wasOk());
    const auto audioTrack = addAudioRaw->getTrackId();

    CHECK (session.getInstrumentPreset (synthTrack) == "sine");
    CHECK (session.getInstrumentPreset (audioTrack).empty());
    const auto tracks = session.getAudioTracks();
    REQUIRE (tracks.size() == 2);
    CHECK (tracks[0].instrumentPreset == "sine");
    CHECK (tracks[1].instrumentPreset.empty());
}

TEST_CASE ("Changing the sound changes how the notes sound; undo puts the old sound back exactly", "[engine][midi][sound][render]")
{
    TempFolder temp;
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 8.0);
    // A4 from 1 s to 3 s (beats 2-6 at 120 BPM).
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (69, 2.0, 4.0) })).wasOk());

    const auto sineState = session.getInstrumentState (track);
    const auto sine = renderedBrightness (session, temp.folder.getChildFile ("sine.wav"), 1.5, 2.5);
    CHECK (sine < 0.1);
    const auto steps = bus.getNumUndoSteps();

    // Saw Lead: much brighter, same pitch range (still a note, still sounding).
    setSound (session, bus, track, "saw-lead");
    CHECK (session.getInstrumentPreset (track) == "saw-lead");
    CHECK (bus.getNumUndoSteps() == steps + 1);
    CHECK (bus.getUndoDescription() == "Change Sound");
    const auto saw = renderedBrightness (session, temp.folder.getChildFile ("saw.wav"), 1.5, 2.5);
    CHECK (saw > sine * 3.0);
    CHECK (session.measureOutputPeak (1.5, 2.5) > 0.05f);

    // Soft Pad: a slow attack, so the start of the note is much quieter than its middle.
    setSound (session, bus, track, "soft-pad");
    const auto padStart = session.measureOutputPeak (1.02, 1.1);
    const auto padMiddle = session.measureOutputPeak (2.0, 2.5);
    CHECK (padStart < padMiddle * 0.6f);
    CHECK (padMiddle > 0.05f);

    // Undo twice: back to the sine, exactly.
    REQUIRE (bus.undo().wasOk());
    CHECK (session.getInstrumentPreset (track) == "saw-lead");
    REQUIRE (bus.undo().wasOk());
    CHECK (session.getInstrumentPreset (track) == "sine");
    CHECK (session.getInstrumentState (track) == sineState);
    CHECK (renderedBrightness (session, temp.folder.getChildFile ("undo.wav"), 1.5, 2.5) == Approx (sine).epsilon (0.02));

    // Redo: Saw Lead again.
    REQUIRE (bus.redo().wasOk());
    CHECK (session.getInstrumentPreset (track) == "saw-lead");
    CHECK (renderedBrightness (session, temp.folder.getChildFile ("redo.wav"), 1.5, 2.5) == Approx (saw).epsilon (0.02));

    // Choosing Sine again gives exactly the sound of a new track.
    setSound (session, bus, track, "sine");
    CHECK (renderedBrightness (session, temp.folder.getChildFile ("sine2.wav"), 1.5, 2.5) == Approx (sine).epsilon (0.02));
}

TEST_CASE ("A sound can only be chosen for an instrument track, from the list", "[engine][midi][sound]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    auto addAudio = std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::audio);
    auto* addAudioRaw = addAudio.get();
    REQUIRE (bus.execute (std::move (addAudio)).wasOk());
    const auto steps = bus.getNumUndoSteps();
    const auto state = session.getInstrumentState (track);

    CHECK (bus.execute (std::make_unique<engine::SetInstrumentPresetCommand> (session, addAudioRaw->getTrackId(), "pluck")).failed());
    CHECK (bus.execute (std::make_unique<engine::SetInstrumentPresetCommand> (session, track, "no-such-sound")).failed());
    CHECK (bus.execute (std::make_unique<engine::SetInstrumentPresetCommand> (session, 987654, "pluck")).failed());
    CHECK (session.setInstrumentPreset (track, "").failed());
    CHECK (session.restoreInstrumentState (track, "not xml").failed());

    CHECK (bus.getNumUndoSteps() == steps);
    CHECK (session.getInstrumentPreset (track) == "sine");
    CHECK (session.getInstrumentState (track) == state);
}

TEST_CASE ("The chosen sound is saved, reopened, and kept when a deleted track comes back", "[engine][midi][sound][project]")
{
    TempFolder temp;
    const auto projectFolder = temp.folder.getChildFile ("Sound.aurora");

    engine::EditSession session (getHost());
    project::ProjectDocument document;
    document.setContent (&session);

    auto add = std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::instrument);
    auto* addRaw = add.get();
    REQUIRE (document.execute (std::move (add)).wasOk());
    const auto track = addRaw->getTrackId();
    auto create = std::make_unique<engine::CreateMidiClipCommand> (session, track, 0.0, 8.0);
    auto* createRaw = create.get();
    REQUIRE (document.execute (std::move (create)).wasOk());
    REQUIRE (document.execute (std::make_unique<engine::AddNotesCommand> (session, createRaw->getClipId(),
                                                                           std::vector { note (57, 2.0, 4.0) })).wasOk());
    REQUIRE (document.execute (std::make_unique<engine::SetInstrumentPresetCommand> (session, track, "square-bass")).wasOk());
    const auto bass = renderedBrightness (session, temp.folder.getChildFile ("bass.wav"), 1.5, 2.5);
    REQUIRE (document.saveAs (toPath (projectFolder)).wasOk());

    document.createNew();
    REQUIRE (document.open (toPath (projectFolder)).wasOk());
    const auto tracks = session.getAudioTracks();
    REQUIRE (tracks.size() == 1);
    CHECK (tracks[0].instrumentPreset == "square-bass");
    CHECK (renderedBrightness (session, temp.folder.getChildFile ("reopened.wav"), 1.5, 2.5) == Approx (bass).epsilon (0.02));

    // Delete the track and undo: same sound.
    REQUIRE (document.execute (std::make_unique<engine::DeleteTrackCommand> (session, tracks[0].trackId)).wasOk());
    REQUIRE (document.getCommandBus().undo().wasOk());
    CHECK (session.getInstrumentPreset (tracks[0].trackId) == "square-bass");
    CHECK (renderedBrightness (session, temp.folder.getChildFile ("restored.wav"), 1.5, 2.5) == Approx (bass).epsilon (0.02));

    document.setContent (nullptr);
}

TEST_CASE ("Export keeps the sound that rings on after the last clip, then stops", "[engine][midi][sound][export]")
{
    TempFolder temp;
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 4.0);   // 0 .. 2 s at 120 BPM
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (57, 0.0, 4.0) })).wasOk());
    REQUIRE (bus.execute (std::make_unique<engine::SetInstrumentPresetCommand> (session, track, "soft-pad")).wasOk());

    const auto target = temp.folder.getChildFile ("pad.wav");
    REQUIRE (session.exportWav (target, { 44100.0, 24 }).wasOk());

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (target.createInputStream().release(), true));
    REQUIRE (reader != nullptr);
    const auto seconds = (double) reader->lengthInSamples / reader->sampleRate;
    // Soft Pad releases over 1.2 s and has reverb: the file goes on after the clip ...
    CHECK (seconds > 2.5);
    // ... but stops once it is silent, long before the 20 s limit.
    CHECK (seconds < 2.0 + engine::EditSession::maxExportTailSeconds - 5.0);

    juce::Range<float> levels[2];
    reader->readMaxLevels ((juce::int64) (2.1 * reader->sampleRate), (juce::int64) (0.2 * reader->sampleRate), levels, 2);
    CHECK (levels[0].getEnd() > 0.01f);   // still sounding just after the clip ends
    const auto lastTenth = (juce::int64) (0.1 * reader->sampleRate);
    reader->readMaxLevels (reader->lengthInSamples - lastTenth, lastTenth, levels, 2);
    CHECK (std::max (std::abs (levels[0].getStart()), levels[0].getEnd()) < 0.01f);   // and faded out at the end of the file
    reader.reset();
    CHECK_FALSE (target.getSiblingFile ("pad.aurora-export.tmp.wav").exists());
    CHECK_FALSE (target.getSiblingFile ("pad.aurora-export.tmp.trim.wav").exists());
}

TEST_CASE ("A sound this version does not know is reported as it is and can be replaced", "[engine][midi][sound]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);

    // As if the project was saved by a newer AURORA with a sound this one does not have.
    auto state = juce::parseXML (juce::String (session.getInstrumentState (track)));
    REQUIRE (state != nullptr);
    state->setAttribute ("auroraPreset", "future-sound");
    REQUIRE (session.restoreInstrumentState (track, state->toString().toStdString()).wasOk());
    CHECK (session.getInstrumentPreset (track) == "future-sound");
    CHECK (session.getAudioTracks()[0].instrumentPreset == "future-sound");

    REQUIRE (bus.execute (std::make_unique<engine::SetInstrumentPresetCommand> (session, track, "pluck")).wasOk());
    CHECK (session.getInstrumentPreset (track) == "pluck");
    REQUIRE (bus.undo().wasOk());
    CHECK (session.getInstrumentPreset (track) == "future-sound");
}

TEST_CASE ("Changing the sound while playing keeps playing from the same place", "[engine][midi][sound][playback]")
{
    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 16.0);   // 0 .. 8 s
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (57, 0.0, 16.0) })).wasOk());

    auto run = [&audio] (int blocks)
    {
        juce::AudioBuffer<float> buffer (2, audio.getBlockSize());
        float peak = 0.0f;
        for (int b = 0; b < blocks; ++b)
        {
            buffer.clear();
            audio.process (buffer);
            peak = std::max (peak, buffer.getMagnitude (0, buffer.getNumSamples()));
        }
        return peak;
    };
    auto runUntilSound = [&run] (int maxBlocks)
    {
        const auto deadline = juce::Time::getMillisecondCounter() + 10000;
        for (int b = 0; b < maxBlocks && juce::Time::getMillisecondCounter() < deadline; ++b)
        {
            if (run (1) > 0.05f)
                return true;
            if (b % 8 == 7)
                juce::Thread::sleep (5);   // give a graph being built on another thread time
        }
        return false;
    };

    session.play();
    REQUIRE (runUntilSound (2000));
    run (40);   // about 0.5 s in
    REQUIRE (bus.execute (std::make_unique<engine::SetInstrumentPresetCommand> (session, track, "saw-lead")).wasOk());
    CHECK (session.isPlaying());
    CHECK (session.getPositionSeconds() > 0.3);   // did not jump back to the start
    CHECK (runUntilSound (2000));                  // the held note sounds again with the new sound
    REQUIRE (bus.undo().wasOk());
    CHECK (session.isPlaying());
    CHECK (session.getInstrumentPreset (track) == "sine");
    CHECK (runUntilSound (2000));
    session.stop();
}

//==============================================================================
// M3e: quantize strength and lengths, copy and paste

TEST_CASE ("Quantize strength moves starts part of the way; 0% changes nothing", "[engine][midi][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 8.0);
    const std::vector played { note (60, 0.6, 0.4), note (64, 2.9, 0.5) };
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, played)).wasOk());

    // 50%: halfway to the 1/2-beat grid line. Lengths stay.
    REQUIRE (bus.execute (std::make_unique<engine::QuantizeNotesCommand> (session, clip, 0.5, std::vector<engine::MidiNoteInfo> {},
                                                                         engine::QuantizeOptions { 0.5, false })).wasOk());
    auto notes = notesOf (session, clip);
    CHECK (notes[0].startBeat == Approx (0.55));   // 0.6 -> line 0.5
    CHECK (notes[1].startBeat == Approx (2.95));   // 2.9 -> line 3.0
    CHECK (notes[0].lengthBeats == Approx (0.4));
    CHECK (notes[1].lengthBeats == Approx (0.5));

    // Again at 50%: another half of the remaining distance.
    REQUIRE (bus.execute (std::make_unique<engine::QuantizeNotesCommand> (session, clip, 0.5, std::vector<engine::MidiNoteInfo> {},
                                                                         engine::QuantizeOptions { 0.5, false })).wasOk());
    CHECK (notesOf (session, clip)[0].startBeat == Approx (0.525));

    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    CHECK (notesOf (session, clip) == played);

    // 0%: nothing moves; out of range: refused without an undo step.
    REQUIRE (bus.execute (std::make_unique<engine::QuantizeNotesCommand> (session, clip, 0.5, std::vector<engine::MidiNoteInfo> {},
                                                                         engine::QuantizeOptions { 0.0, true })).wasOk());
    CHECK (notesOf (session, clip) == played);
    const auto steps = bus.getNumUndoSteps();
    for (double bad : { -0.1, 1.5, std::nan ("") })
        CHECK (bus.execute (std::make_unique<engine::QuantizeNotesCommand> (session, clip, 0.5, std::vector<engine::MidiNoteInfo> {},
                                                                           engine::QuantizeOptions { bad, false })).failed());
    CHECK (bus.getNumUndoSteps() == steps);
    CHECK (notesOf (session, clip) == played);
}

TEST_CASE ("Quantize lengths moves note ends to the grid; a note stays at least one grid step long", "[engine][midi][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 8.0);
    const std::vector played { note (60, 0.1, 0.8), note (62, 1.1, 0.1), note (64, 2.4, 1.2) };
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, played)).wasOk());

    REQUIRE (bus.execute (std::make_unique<engine::QuantizeNotesCommand> (session, clip, 0.5, std::vector<engine::MidiNoteInfo> {},
                                                                         engine::QuantizeOptions { 1.0, true })).wasOk());
    auto notes = notesOf (session, clip);
    REQUIRE (notes.size() == 3);
    CHECK (notes[0].startBeat == Approx (0.0));   // 0.1 -> 0.0, end 0.9 -> 1.0
    CHECK (notes[0].lengthBeats == Approx (1.0));
    CHECK (notes[1].startBeat == Approx (1.0));   // 1.1 -> 1.0, end 1.2 would round to 1.0: one step, 1.5
    CHECK (notes[1].lengthBeats == Approx (0.5));
    CHECK (notes[2].startBeat == Approx (2.5));   // 2.4 -> 2.5, end 3.6 -> 3.5
    CHECK (notes[2].lengthBeats == Approx (1.0));
    CHECK (notes[2].velocity == 100);

    REQUIRE (bus.undo().wasOk());
    CHECK (notesOf (session, clip) == played);
    REQUIRE (bus.redo().wasOk());
    CHECK (notesOf (session, clip) == notes);
}

TEST_CASE ("Copied notes keep their spacing and paste as one undo step", "[engine][midi][commands]")
{
    // The clipboard itself.
    CHECK (engine::NoteClipboard::copy (1, {}).empty());
    const auto board = engine::NoteClipboard::copy (7, { note (64, 3.0, 0.5, 80), note (60, 2.0, 1.0), note (67, 2.0, 2.5, 30) });
    REQUIRE (board.notes.size() == 3);
    CHECK (board.sourceClip == 7);
    CHECK (board.sourceStartBeat == Approx (2.0));
    CHECK (board.sourceEndBeat == Approx (4.5));
    CHECK (board.notes[0] == note (60, 0.0, 1.0));      // sorted by start, then pitch
    CHECK (board.notes[1] == note (67, 0.0, 2.5, 30));
    CHECK (board.notes[2] == note (64, 1.0, 0.5, 80));
    CHECK (board.placedAt (4.5)[2] == note (64, 5.5, 0.5, 80));
    CHECK (board.placedAt (-3.0)[0].startBeat == Approx (0.0));   // never before the content start

    // Paste into a clip: one AddNotesCommand; undo removes exactly the pasted notes.
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 16.0);
    const std::vector original { note (60, 0.0, 1.0), note (64, 1.0, 1.0, 90) };
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, original)).wasOk());
    const auto copied = engine::NoteClipboard::copy (clip, notesOf (session, clip));
    const auto steps = bus.getNumUndoSteps();

    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, copied.placedAt (copied.sourceEndBeat))).wasOk());
    CHECK (bus.getNumUndoSteps() == steps + 1);
    auto notes = notesOf (session, clip);
    REQUIRE (notes.size() == 4);
    CHECK (std::find (notes.begin(), notes.end(), note (60, 2.0, 1.0)) != notes.end());
    CHECK (std::find (notes.begin(), notes.end(), note (64, 3.0, 1.0, 90)) != notes.end());
    CHECK (session.measureOutputPeak (1.05, 1.4) > 0.05f);   // the pasted C plays at beat 2 = 1 s

    // Pasting on top of the same notes again is refused and changes nothing.
    CHECK (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, copied.placedAt (0.0))).failed());
    CHECK (notesOf (session, clip).size() == 4);

    REQUIRE (bus.undo().wasOk());
    CHECK (notesOf (session, clip) == original);
}

//==============================================================================
// M3c: MIDI files

TEST_CASE ("A MIDI file is read as tracks of notes in beats", "[engine][midi][file]")
{
    TempFolder temp;
    const auto file = temp.folder.getChildFile ("song.mid");

    // Two tracks at 480 ticks per quarter: a melody and a bass line.
    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (480);
    juce::MidiMessageSequence melody, bass, empty;
    melody.addEvent (juce::MidiMessage::textMetaEvent (3, "Melody"), 0);
    melody.addEvent (juce::MidiMessage::noteOn (1, 72, (juce::uint8) 90), 0);
    melody.addEvent (juce::MidiMessage::noteOff (1, 72), 240);
    melody.addEvent (juce::MidiMessage::noteOn (1, 74, (juce::uint8) 64), 480);
    melody.addEvent (juce::MidiMessage::noteOff (1, 74), 1440);
    bass.addEvent (juce::MidiMessage::noteOn (2, 36, (juce::uint8) 127), 960);
    bass.addEvent (juce::MidiMessage::noteOff (2, 36), 2880);
    midi.addTrack (empty);   // a conductor track without notes is skipped
    midi.addTrack (melody);
    midi.addTrack (bass);
    {
        juce::FileOutputStream out (file);
        REQUIRE (out.openedOk());
        REQUIRE (midi.writeTo (out, 1));
    }

    std::vector<engine::MidiFileTrack> tracks;
    REQUIRE (engine::readMidiFile (file, tracks).wasOk());
    REQUIRE (tracks.size() == 2);
    CHECK (tracks[0].name == "Melody");
    REQUIRE (tracks[0].notes.size() == 2);
    CHECK (tracks[0].notes[0] == note (72, 0.0, 0.5, 90));
    CHECK (tracks[0].notes[1] == note (74, 1.0, 2.0, 64));
    REQUIRE (tracks[1].notes.size() == 1);
    CHECK (tracks[1].notes[0] == note (36, 2.0, 4.0, 127));

    // Not a MIDI file, or no notes: refused.
    const auto text = temp.folder.getChildFile ("notes.mid");
    REQUIRE (text.replaceWithText ("hello"));
    CHECK (engine::readMidiFile (text, tracks).failed());
    CHECK (engine::readMidiFile (temp.folder.getChildFile ("missing.mid"), tracks).failed());
}

TEST_CASE ("Exported MIDI has each instrument track's played notes at their project positions", "[engine][midi][file]")
{
    TempFolder temp;
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto lead = addInstrumentTrack (session, bus);
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());   // audio track: not exported
    const auto pad = addInstrumentTrack (session, bus);

    const auto leadClip = createClip (session, bus, lead, 4.0, 4.0);
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, leadClip,
                          std::vector { note (60, 0.0, 1.0, 80), note (64, 3.5, 2.0, 70), note (67, 5.0, 1.0) })).wasOk());
    const auto padClip = createClip (session, bus, pad, 0.0, 2.0);
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, padClip, std::vector { note (48, 0.5, 1.0, 50) })).wasOk());

    const auto target = temp.folder.getChildFile ("out.mid");
    CHECK (engine::writeMidiFile (session, target, 0.0, 4, 4).failed());
    REQUIRE (engine::writeMidiFile (session, target, 120.0, 4, 4).wasOk());
    CHECK_FALSE (target.getSiblingFile ("out.mid.tmp").exists());

    std::vector<engine::MidiFileTrack> tracks;
    REQUIRE (engine::readMidiFile (target, tracks).wasOk());
    REQUIRE (tracks.size() == 2);
    CHECK (tracks[0].name == "Track 1");
    REQUIRE (tracks[0].notes.size() == 2);                    // the note after the clip's end is not played
    CHECK (tracks[0].notes[0] == note (60, 4.0, 1.0, 80));    // clip at beat 4
    CHECK (tracks[0].notes[1] == note (64, 7.5, 0.5, 70));    // cut at the clip's end (beat 8)
    CHECK (tracks[1].name == "Track 3");
    CHECK (tracks[1].notes == std::vector { note (48, 0.5, 1.0, 50) });

    // Read back into a new project through the normal commands: it sounds the same.
    engine::EditSession other (getHost());
    commands::CommandBus otherBus;
    for (const auto& t : tracks)
    {
        const auto track = addInstrumentTrack (other, otherBus);
        const auto clip = createClip (other, otherBus, track, 0.0, 8.0);
        REQUIRE (otherBus.execute (std::make_unique<engine::AddNotesCommand> (other, clip, t.notes)).wasOk());
    }
    CHECK (other.measureOutputPeak (2.05, 2.4) > 0.05f);   // beat 4.1-4.8: the C
    CHECK (other.measureOutputPeak (0.3, 0.7) > 0.05f);    // the pad note

    // Nothing to export.
    engine::EditSession empty (getHost());
    CHECK (engine::writeMidiFile (empty, target, 120.0, 4, 4).failed());
}

TEST_CASE ("A note that starts before a trimmed clip is played and exported from the clip start", "[engine][midi][file]")
{
    TempFolder temp;
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 4.0);
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { note (69, 0.0, 3.0) })).wasOk());
    // Trim the clip's start to beat 2 (120 BPM: 1 s); the note still sounds there.
    REQUIRE (bus.execute (std::make_unique<engine::TrimClipCommand> (session, clip, 1.0, 1.0)).wasOk());
    CHECK (session.measureOutputPeak (1.05, 1.4) > 0.05f);

    const auto target = temp.folder.getChildFile ("trimmed.mid");
    REQUIRE (engine::writeMidiFile (session, target, 120.0, 4, 4).wasOk());
    std::vector<engine::MidiFileTrack> tracks;
    REQUIRE (engine::readMidiFile (target, tracks).wasOk());
    REQUIRE (tracks.size() == 1);
    CHECK (tracks[0].notes == std::vector { note (69, 2.0, 1.0) });
}

TEST_CASE ("MIDI files: overlapping notes of one pitch, velocity-0 note-offs, missing note-offs, type 2", "[engine][midi][file]")
{
    TempFolder temp;
    const auto file = temp.folder.getChildFile ("edge.mid");
    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (96);
    juce::MidiMessageSequence seq;
    // Two overlapping C4 notes: 0-2 beats and 1-4 beats (first in, first out).
    seq.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
    seq.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 50), 96);
    seq.addEvent (juce::MidiMessage::noteOff (1, 60), 192);
    seq.addEvent (juce::MidiMessage::noteOff (1, 60), 384);
    // A note-on with velocity 0 ends a note.
    seq.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 80), 0);
    seq.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 0), 48);
    // No note-off at all: ends at the end of the track (beat 8).
    seq.addEvent (juce::MidiMessage::noteOn (1, 67, (juce::uint8) 70), 576);
    seq.addEvent (juce::MidiMessage::endOfTrack(), 768);
    midi.addTrack (seq);
    {
        juce::FileOutputStream out (file);
        REQUIRE (out.openedOk());
        REQUIRE (midi.writeTo (out, 1));
    }

    std::vector<engine::MidiFileTrack> tracks;
    REQUIRE (engine::readMidiFile (file, tracks).wasOk());
    REQUIRE (tracks.size() == 1);
    CHECK (tracks[0].notes == std::vector { note (60, 0.0, 2.0, 100), note (64, 0.0, 0.5, 80),
                                            note (60, 1.0, 3.0, 50), note (67, 6.0, 2.0, 70) });

    // Type 2 (independent patterns) is refused, not played as one song.
    const auto type2 = temp.folder.getChildFile ("type2.mid");
    {
        juce::FileOutputStream out (type2);
        REQUIRE (out.openedOk());
        REQUIRE (midi.writeTo (out, 2));
    }
    CHECK (engine::readMidiFile (type2, tracks).failed());

    // Back-to-back notes of one pitch survive an export: the note-off comes first.
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    const auto track = addInstrumentTrack (session, bus);
    const auto clip = createClip (session, bus, track, 0.0, 4.0);
    const std::vector joined { note (60, 0.0, 1.0), note (60, 1.0, 1.0) };
    REQUIRE (bus.execute (std::make_unique<engine::AddNotesCommand> (session, clip, joined)).wasOk());
    const auto out = temp.folder.getChildFile ("joined.mid");
    REQUIRE (engine::writeMidiFile (session, out, 120.0, 4, 4).wasOk());
    REQUIRE (engine::readMidiFile (out, tracks).wasOk());
    CHECK (tracks.at (0).notes == joined);
}

TEST_CASE ("A failed file replace keeps the old file", "[engine][file]")
{
    TempFolder temp;
    const auto target = temp.folder.getChildFile ("song.mid");
    REQUIRE (target.replaceWithText ("old"));

    // The new file cannot be moved into place (here: it does not exist).
    CHECK_FALSE (engine::replaceFileSafely (temp.folder.getChildFile ("missing.tmp"), target));
    CHECK (target.loadFileAsString() == "old");
    CHECK_FALSE (target.getSiblingFile ("song.mid.old").exists());

    const auto fresh = temp.folder.getChildFile ("song.mid.tmp");
    REQUIRE (fresh.replaceWithText ("new"));
    CHECK (engine::replaceFileSafely (fresh, target));
    CHECK (target.loadFileAsString() == "new");
    CHECK_FALSE (fresh.exists());
    CHECK_FALSE (target.getSiblingFile ("song.mid.old").exists());
}
