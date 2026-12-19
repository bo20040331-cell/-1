// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"
#include "aurora/engine/EditSession.h"

#include <juce_core/juce_core.h>

#include <string>
#include <vector>

namespace aurora::engine
{

/** One track of a Standard MIDI File, as notes in project beats. */
struct MidiFileTrack
{
    std::string name;                     ///< UTF-8; empty if the file names none
    int channel = 1;                       ///< MIDI channel 1-16; channel 10 selects Drum Kit on import
    std::vector<MidiNoteInfo> notes;      ///< startBeat in beats from the start of the file
};

/** Tempo and meter at the start of an imported MIDI file. */
struct MidiFileInfo
{
    double firstTempoBpm = 120.0;
    int tempoChangeCount = 0;
    int timeSignatureNumerator = 4;
    int timeSignatureDenominator = 4;
};

/** Reads a Standard MIDI File (.mid, type 0 or 1). Every track (and, in a
    type 0 file, every channel) with notes becomes one MidiFileTrack. Tempo
    events from every track are applied before note positions are converted to
    beats at the file's first tempo. The source MIDI channel is retained for import.
    Fails on files that are not MIDI, use SMPTE time or have no notes. Plain
    JUCE: no project change. */
core::Result readMidiFile (const juce::File&, std::vector<MidiFileTrack>& tracks, MidiFileInfo* info = nullptr);

/** Writes the project's MIDI clips as a type 1 Standard MIDI File: a tempo
    and time signature track, then one track per instrument track that has
    notes (only the notes each clip plays, at their project positions).
    The conductor track has the start tempo and a tempo event for each
    tempo change (M3g). Written through a temporary file. Changes nothing
    in the project. */
core::Result writeMidiFile (const EditSession&, const juce::File& target, double tempoBpm, int numerator, int denominator,
                            const std::vector<project::TempoChange>& tempoChanges = {});

} // namespace aurora::engine
