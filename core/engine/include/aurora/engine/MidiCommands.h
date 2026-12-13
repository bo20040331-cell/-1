// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"
#include "aurora/engine/EditSession.h"

#include <vector>

namespace aurora::engine
{

// MIDI commands (M3). Like every content change they are refused while
// recording. Instrument tracks are added with AddTrackCommand (TrackKind::instrument);
// MIDI clips are moved, trimmed, split and deleted with the clip commands in
// AudioClipCommands.h, which work on audio and MIDI clips alike.

/** Adds an empty MIDI clip on an instrument track. Command name: "create_midi_clip".
    Beats are project beats (0 = start of the project). Redo puts back the
    same clip (same id). */
class CreateMidiClipCommand final : public commands::Command
{
public:
    CreateMidiClipCommand (EditSession&, TrackId, double startBeat, double lengthBeats, std::string name = "MIDI");

    std::string getName() const override         { return "create_midi_clip"; }
    std::string getDescription() const override  { return "Create MIDI Clip"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

    /** The clip created by the last successful apply(). */
    ClipId getClipId() const noexcept { return clipId; }

private:
    EditSession& session;
    TrackId trackId;
    double startBeat, lengthBeats;
    std::string name;
    ClipId clipId = 0;
    EditItemSnapshot created;   ///< for redo
};

/** Base of the note commands. A note is identified by its value: no two
    notes in a clip may have the same pitch and start, so (pitch, start) names
    one note. Undo puts back the clip's notes exactly as they were; redo
    applies the same change again. */
class NoteEditCommand : public commands::Command
{
public:
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

    ClipId getClipId() const noexcept  { return clipId; }

protected:
    NoteEditCommand (EditSession&, ClipId);

    /** Works out the clip's notes after the change from the current ones.
        Fails (and nothing is changed) if a note to change is not there, a
        result note is invalid, or two notes would share pitch and start. */
    virtual core::Result makeNotes (std::vector<MidiNoteInfo> current, std::vector<MidiNoteInfo>& after) const = 0;

    EditSession& session;
    ClipId clipId;

private:
    core::Result computeAfter (std::vector<MidiNoteInfo>& after) const;
    std::vector<MidiNoteInfo> before;
};

/** Adds notes to a MIDI clip. Command name: "add_notes". */
class AddNotesCommand final : public NoteEditCommand
{
public:
    AddNotesCommand (EditSession&, ClipId, std::vector<MidiNoteInfo> notes);

    std::string getName() const override         { return "add_notes"; }
    std::string getDescription() const override  { return notes.size() == 1 ? "Add Note" : "Add Notes"; }

private:
    core::Result makeNotes (std::vector<MidiNoteInfo> current, std::vector<MidiNoteInfo>& after) const override;
    std::vector<MidiNoteInfo> notes;
};

/** Deletes notes from a MIDI clip. Command name: "delete_notes". */
class DeleteNotesCommand final : public NoteEditCommand
{
public:
    DeleteNotesCommand (EditSession&, ClipId, std::vector<MidiNoteInfo> notes);

    std::string getName() const override         { return "delete_notes"; }
    std::string getDescription() const override  { return notes.size() == 1 ? "Delete Note" : "Delete Notes"; }

private:
    core::Result makeNotes (std::vector<MidiNoteInfo> current, std::vector<MidiNoteInfo>& after) const override;
    std::vector<MidiNoteInfo> notes;
};

/** One note changed: its pitch, start, length and/or velocity. */
struct NoteChange
{
    MidiNoteInfo from, to;
};

/** Changes notes of a MIDI clip (moving, resizing, velocity). All changes
    happen together, so notes may swap places. Command name: "change_notes". */
class ChangeNotesCommand final : public NoteEditCommand
{
public:
    ChangeNotesCommand (EditSession&, ClipId, std::vector<NoteChange> changes, std::string description = "Edit Notes");

    std::string getName() const override         { return "change_notes"; }
    std::string getDescription() const override  { return description; }

private:
    core::Result makeNotes (std::vector<MidiNoteInfo> current, std::vector<MidiNoteInfo>& after) const override;
    std::vector<NoteChange> changes;
    std::string description;
};

/** Copied notes, for copy, cut and paste in the piano roll (M3e). Not a
    command: copying changes nothing; cut is a DeleteNotesCommand and paste an
    AddNotesCommand with placedAt()'s notes, so each is one undo step. */
struct NoteClipboard
{
    std::vector<MidiNoteInfo> notes;   ///< starts relative to the earliest copied note (which starts at 0), sorted
    ClipId sourceClip = 0;
    double sourceStartBeat = 0.0;      ///< where the earliest copied note started in its clip (content beats)
    double sourceEndBeat = 0.0;        ///< where the last copied note ended

    bool empty() const noexcept   { return notes.empty(); }

    /** The given notes of a clip; an empty list gives an empty clipboard. */
    static NoteClipboard copy (ClipId, const std::vector<MidiNoteInfo>&);

    /** The copied notes moved so that the earliest starts at atBeat (content beats, >= 0). */
    std::vector<MidiNoteInfo> placedAt (double atBeat) const;
};

/** How QuantizeNotesCommand moves notes (M3e). */
struct QuantizeOptions
{
    /** 0-1: how far a start moves towards its grid line (1 = onto it,
        0.5 = halfway). */
    double strength = 1.0;
    /** Also move each note's end to its nearest grid line (by the same
        strength); a note stays at least one grid step long. */
    bool lengths = false;
};

/** Moves note starts towards the nearest grid line (in project beats, so the
    grid lines up with the bars even if the clip starts off the grid). By
    default lengths stay and starts land on the grid (QuantizeOptions).
    Command name: "quantize_notes". With no notes given, every note of the
    clip is quantized. Fails, changing nothing, if two notes of the same pitch
    would land on the same start, or the options are out of range. */
class QuantizeNotesCommand final : public NoteEditCommand
{
public:
    QuantizeNotesCommand (EditSession&, ClipId, double gridBeats, std::vector<MidiNoteInfo> notes = {},
                          QuantizeOptions options = {});

    std::string getName() const override         { return "quantize_notes"; }
    std::string getDescription() const override  { return "Quantize Notes"; }

private:
    core::Result makeNotes (std::vector<MidiNoteInfo> current, std::vector<MidiNoteInfo>& after) const override;
    double gridBeats;
    std::vector<MidiNoteInfo> notes;
    QuantizeOptions options;
};

/** Gives an instrument track's synth one of EditSession::getInstrumentPresets()
    (M3d). Command name: "set_instrument_preset". Undo puts back every synth
    setting exactly as it was. */
class SetInstrumentPresetCommand final : public commands::Command
{
public:
    SetInstrumentPresetCommand (EditSession&, TrackId, std::string presetId);

    std::string getName() const override         { return "set_instrument_preset"; }
    std::string getDescription() const override  { return "Change Sound"; }
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

private:
    EditSession& session;
    TrackId trackId;
    std::string presetId;
    std::string before;   ///< the synth's settings before the first apply()
};

} // namespace aurora::engine
