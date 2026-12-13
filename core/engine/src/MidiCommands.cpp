// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/MidiCommands.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace aurora::engine
{

using core::Result;

namespace
{
    Result notWhileRecording (const EditSession& session)
    {
        return session.isRecording() ? Result::fail ("Stop recording first") : Result::ok();
    }

    bool samePlace (const MidiNoteInfo& a, const MidiNoteInfo& b)
    {
        return a.pitch == b.pitch && std::abs (a.startBeat - b.startBeat) < 1.0e-6;
    }

    /** The note in `notes` with the same pitch and start as `n`, or end(). */
    std::vector<MidiNoteInfo>::iterator findNote (std::vector<MidiNoteInfo>& notes, const MidiNoteInfo& n)
    {
        return std::find_if (notes.begin(), notes.end(), [&n] (const MidiNoteInfo& x) { return samePlace (x, n); });
    }

    Result checkAll (const std::vector<MidiNoteInfo>& notes)
    {
        for (size_t i = 0; i < notes.size(); ++i)
        {
            if (auto r = EditSession::checkMidiNote (notes[i]); r.failed())
                return r;
            for (size_t j = i + 1; j < notes.size(); ++j)
                if (samePlace (notes[i], notes[j]))
                    return Result::fail ("Two notes cannot have the same pitch and start");
        }
        return Result::ok();
    }
}

//==============================================================================
CreateMidiClipCommand::CreateMidiClipCommand (EditSession& s, TrackId t, double start, double length, std::string n)
    : session (s), trackId (t), startBeat (start), lengthBeats (length), name (std::move (n))
{
}

Result CreateMidiClipCommand::validate() const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;
    if (session.getTrackIndex (trackId) < 0)
        return Result::fail ("The track no longer exists");
    if (! session.isInstrumentTrack (trackId))
        return Result::fail ("MIDI clips go on instrument tracks (Edit > Add Instrument Track)");
    if (! std::isfinite (startBeat) || startBeat < 0.0 || ! std::isfinite (lengthBeats)
         || lengthBeats < EditSession::minMidiClipBeats)
        return Result::fail ("A MIDI clip must start at beat 0 or later and be at least 1/16 of a beat long");
    return Result::ok();
}

Result CreateMidiClipCommand::apply()
{
    if (! created.isEmpty())
        return session.restoreClip (created);   // redo: the same clip

    if (auto r = session.insertMidiClip (trackId, startBeat, lengthBeats, clipId, name); r.failed())
        return r;

    created = session.snapshotClip (clipId);
    return Result::ok();
}

void CreateMidiClipCommand::revert()
{
    session.removeClip (clipId);
}

//==============================================================================
NoteEditCommand::NoteEditCommand (EditSession& s, ClipId c) : session (s), clipId (c) {}

Result NoteEditCommand::computeAfter (std::vector<MidiNoteInfo>& after) const
{
    if (auto r = notWhileRecording (session); r.failed())
        return r;

    const auto clip = session.findMidiClip (clipId);
    if (! clip)
        return Result::fail ("The MIDI clip no longer exists");

    after.clear();
    if (auto r = makeNotes (clip->notes, after); r.failed())
        return r;

    return checkAll (after);
}

Result NoteEditCommand::validate() const
{
    std::vector<MidiNoteInfo> after;
    return computeAfter (after);
}

Result NoteEditCommand::apply()
{
    std::vector<MidiNoteInfo> after;
    if (auto r = computeAfter (after); r.failed())
        return r;

    before = session.findMidiClip (clipId)->notes;
    return session.setMidiNotes (clipId, after);
}

void NoteEditCommand::revert()
{
    (void) session.setMidiNotes (clipId, before);
}

//==============================================================================
AddNotesCommand::AddNotesCommand (EditSession& s, ClipId c, std::vector<MidiNoteInfo> n)
    : NoteEditCommand (s, c), notes (std::move (n))
{
}

Result AddNotesCommand::makeNotes (std::vector<MidiNoteInfo> current, std::vector<MidiNoteInfo>& after) const
{
    if (notes.empty())
        return Result::fail ("No notes to add");

    for (const auto& n : notes)
        if (findNote (current, n) != current.end())
            return Result::fail ("There is already a note at that pitch and time");

    after = std::move (current);
    after.insert (after.end(), notes.begin(), notes.end());
    return Result::ok();
}

//==============================================================================
DeleteNotesCommand::DeleteNotesCommand (EditSession& s, ClipId c, std::vector<MidiNoteInfo> n)
    : NoteEditCommand (s, c), notes (std::move (n))
{
}

Result DeleteNotesCommand::makeNotes (std::vector<MidiNoteInfo> current, std::vector<MidiNoteInfo>& after) const
{
    if (notes.empty())
        return Result::fail ("No notes to delete");

    for (const auto& n : notes)
    {
        const auto it = findNote (current, n);
        if (it == current.end())
            return Result::fail ("The note no longer exists");
        current.erase (it);
    }

    after = std::move (current);
    return Result::ok();
}

//==============================================================================
ChangeNotesCommand::ChangeNotesCommand (EditSession& s, ClipId c, std::vector<NoteChange> ch, std::string d)
    : NoteEditCommand (s, c), changes (std::move (ch)), description (std::move (d))
{
}

Result ChangeNotesCommand::makeNotes (std::vector<MidiNoteInfo> current, std::vector<MidiNoteInfo>& after) const
{
    if (changes.empty())
        return Result::fail ("No notes to change");

    // Take every changed note out first, then put the new versions in, so
    // that notes can move onto places other changed notes are leaving.
    for (const auto& c : changes)
    {
        const auto it = findNote (current, c.from);
        if (it == current.end())
            return Result::fail ("The note no longer exists");
        current.erase (it);
    }

    for (const auto& c : changes)
        current.push_back (c.to);

    after = std::move (current);
    return Result::ok();
}

//==============================================================================
QuantizeNotesCommand::QuantizeNotesCommand (EditSession& s, ClipId c, double grid, std::vector<MidiNoteInfo> n, QuantizeOptions o)
    : NoteEditCommand (s, c), gridBeats (grid), notes (std::move (n)), options (o)
{
}

Result QuantizeNotesCommand::makeNotes (std::vector<MidiNoteInfo> current, std::vector<MidiNoteInfo>& after) const
{
    if (! std::isfinite (gridBeats) || gridBeats < EditSession::minNoteBeats - 1.0e-9 || gridBeats > 16.0)
        return Result::fail ("The quantize grid must be between 1/64 and 16 beats");
    if (! std::isfinite (options.strength) || options.strength < 0.0 || options.strength > 1.0)
        return Result::fail ("The quantize strength must be between 0% and 100%");

    const auto clip = session.findMidiClip (clipId);
    if (! clip)
        return Result::fail ("The MIDI clip no longer exists");

    // Project beat of content beat 0: notes snap to the project's grid.
    const auto origin = clip->startBeat - clip->contentStartBeat;

    for (const auto& n : notes)
        if (findNote (current, n) == current.end())
            return Result::fail ("The note no longer exists");

    for (auto& n : current)
    {
        if (! notes.empty() && std::none_of (notes.begin(), notes.end(), [&n] (const MidiNoteInfo& x) { return samePlace (x, n); }))
            continue;

        // Nearest grid line; if that is before the content start (the clip
        // starts off the grid), the first grid line inside the content.
        const auto projectBeat = origin + n.startBeat;
        auto line = std::round (projectBeat / gridBeats);
        if (line * gridBeats - origin < -1.0e-9)
            line = std::ceil ((origin - 1.0e-9) / gridBeats);
        const auto target = std::max (0.0, line * gridBeats - origin);
        const auto oldEnd = n.startBeat + n.lengthBeats;
        n.startBeat = std::max (0.0, n.startBeat + (target - n.startBeat) * options.strength);

        if (options.lengths)
        {
            // The end goes to its nearest grid line, at least one grid step after the start's grid line.
            auto endLine = std::round ((origin + oldEnd) / gridBeats);
            endLine = std::max (endLine, std::round ((origin + target) / gridBeats) + 1.0);
            const auto targetEnd = endLine * gridBeats - origin;
            const auto end = oldEnd + (targetEnd - oldEnd) * options.strength;
            n.lengthBeats = std::max (EditSession::minNoteBeats, end - n.startBeat);
        }
    }

    after = std::move (current);
    return Result::ok();
}

//==============================================================================
SetInstrumentPresetCommand::SetInstrumentPresetCommand (EditSession& s, TrackId t, std::string preset)
    : session (s), trackId (t), presetId (std::move (preset))
{
}

Result SetInstrumentPresetCommand::validate() const
{
    if (session.isRecording())
        return Result::fail ("Stop recording first");
    if (! session.isInstrumentTrack (trackId))
        return Result::fail ("Only instrument tracks have a sound to choose");
    for (const auto& p : EditSession::getInstrumentPresets())
        if (p.id == presetId)
            return Result::ok();
    return Result::fail ("Unknown sound: " + presetId);
}

Result SetInstrumentPresetCommand::apply()
{
    if (before.empty())
        before = session.getInstrumentState (trackId);   // redo keeps the first snapshot

    return session.setInstrumentPreset (trackId, presetId);
}

void SetInstrumentPresetCommand::revert()
{
    (void) session.restoreInstrumentState (trackId, before);
}

NoteClipboard NoteClipboard::copy (ClipId clip, const std::vector<MidiNoteInfo>& notes)
{
    NoteClipboard result;
    if (notes.empty())
        return result;

    result.sourceClip = clip;
    result.sourceStartBeat = notes.front().startBeat;
    result.sourceEndBeat = notes.front().startBeat + notes.front().lengthBeats;
    for (const auto& n : notes)
    {
        result.sourceStartBeat = std::min (result.sourceStartBeat, n.startBeat);
        result.sourceEndBeat = std::max (result.sourceEndBeat, n.startBeat + n.lengthBeats);
    }

    for (auto n : notes)
    {
        n.startBeat -= result.sourceStartBeat;
        result.notes.push_back (n);
    }
    std::sort (result.notes.begin(), result.notes.end(), [] (const MidiNoteInfo& a, const MidiNoteInfo& b)
    {
        return std::tie (a.startBeat, a.pitch) < std::tie (b.startBeat, b.pitch);
    });
    return result;
}

std::vector<MidiNoteInfo> NoteClipboard::placedAt (double atBeat) const
{
    auto result = notes;
    for (auto& n : result)
        n.startBeat += std::max (0.0, atBeat);
    return result;
}

} // namespace aurora::engine
