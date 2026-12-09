// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/MidiFileIO.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace aurora::engine
{

using core::Result;

namespace
{
    constexpr int ticksPerQuarter = 960;

    /** Notes of one sequence, per channel (1-16). Note-ons without a note-off end at the next note-on of that pitch or the end. */
    std::map<int, std::vector<MidiNoteInfo>> notesByChannel (juce::MidiMessageSequence sequence, double ticksPerBeat)
    {
        sequence.updateMatchedPairs();
        std::map<int, std::vector<MidiNoteInfo>> result;
        const auto endTick = sequence.getEndTime();

        for (int i = 0; i < sequence.getNumEvents(); ++i)
        {
            auto* event = sequence.getEventPointer (i);
            const auto& m = event->message;
            if (! m.isNoteOn())
                continue;

            const auto offTick = event->noteOffObject != nullptr ? event->noteOffObject->message.getTimeStamp() : endTick;
            MidiNoteInfo n;
            n.pitch = m.getNoteNumber();
            n.velocity = juce::jlimit (1, 127, (int) m.getVelocity());
            n.startBeat = m.getTimeStamp() / ticksPerBeat;
            n.lengthBeats = std::max (EditSession::minNoteBeats, (offTick - m.getTimeStamp()) / ticksPerBeat);

            auto& notes = result[m.getChannel()];
            // Two note-ons of one pitch at one time: keep the first (AURORA allows one).
            const bool duplicate = std::any_of (notes.begin(), notes.end(), [&n] (const MidiNoteInfo& x)
            {
                return x.pitch == n.pitch && std::abs (x.startBeat - n.startBeat) < 1.0e-6;
            });
            if (! duplicate)
                notes.push_back (n);
        }
        return result;
    }

    std::string trackName (const juce::MidiMessageSequence& sequence)
    {
        for (int i = 0; i < sequence.getNumEvents(); ++i)
        {
            const auto& m = sequence.getEventPointer (i)->message;
            if (m.isTrackNameEvent())
                return m.getTextFromTextMetaEvent().trim().toStdString();
        }
        return {};
    }
}

Result readMidiFile (const juce::File& file, std::vector<MidiFileTrack>& tracks)
{
    tracks.clear();

    juce::FileInputStream in (file);
    if (! in.openedOk())
        return Result::fail ("Could not open " + file.getFullPathName().toStdString());

    juce::MidiFile midi;
    int fileType = 0;
    if (! midi.readFrom (in, true, &fileType))
        return Result::fail (file.getFileName().toStdString() + " is not a MIDI file");

    const auto format = midi.getTimeFormat();
    if (format <= 0)
        return Result::fail ("MIDI files with SMPTE time are not supported");

    for (int t = 0; t < midi.getNumTracks(); ++t)
    {
        const auto& sequence = *midi.getTrack (t);
        const auto name = trackName (sequence);
        const auto channels = notesByChannel (sequence, (double) format);

        for (const auto& [channel, notes] : channels)
        {
            if (notes.empty())
                continue;
            MidiFileTrack track;
            track.name = name;
            if (channels.size() > 1)
                track.name = (name.empty() ? std::string ("Channel") : name + " ch") + " " + std::to_string (channel);
            track.notes = notes;
            std::sort (track.notes.begin(), track.notes.end(), [] (const MidiNoteInfo& a, const MidiNoteInfo& b)
            {
                return std::tie (a.startBeat, a.pitch) < std::tie (b.startBeat, b.pitch);
            });
            tracks.push_back (std::move (track));
        }
    }

    if (tracks.empty())
        return Result::fail (file.getFileName().toStdString() + " has no notes");

    return Result::ok();
}

Result writeMidiFile (const EditSession& session, const juce::File& target, double tempoBpm, int numerator, int denominator)
{
    if (target == juce::File() || target.isDirectory())
        return Result::fail ("Choose a file name to export to");
    if (! (tempoBpm > 0.0) || numerator < 1 || denominator < 1)
        return Result::fail ("Invalid tempo or time signature");

    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (ticksPerQuarter);

    juce::MidiMessageSequence conductor;
    conductor.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / tempoBpm)), 0.0);
    conductor.addEvent (juce::MidiMessage::timeSignatureMetaEvent (numerator, denominator), 0.0);
    midi.addTrack (conductor);

    const auto tracks = session.getAudioTracks();
    const auto clips = session.getMidiClips();
    int written = 0;

    for (const auto& track : tracks)
    {
        juce::MidiMessageSequence sequence;
        sequence.addEvent (juce::MidiMessage::textMetaEvent (3, juce::String::fromUTF8 (track.name.c_str())), 0.0);
        bool any = false;

        for (const auto& clip : clips)
        {
            if (clip.trackId != track.trackId)
                continue;

            for (const auto& n : clip.notes)
            {
                // Only what the clip plays, cut at its edges.
                const auto start = std::max (n.startBeat, clip.contentStartBeat);
                const auto end = std::min (n.startBeat + n.lengthBeats, clip.contentEndBeat);
                if (end <= start || n.startBeat < clip.contentStartBeat - 1.0e-9)
                    continue;

                const auto projectStart = clip.startBeat + (start - clip.contentStartBeat);
                const auto projectEnd = clip.startBeat + (end - clip.contentStartBeat);
                sequence.addEvent (juce::MidiMessage::noteOn (1, n.pitch, (juce::uint8) n.velocity), projectStart * ticksPerQuarter);
                sequence.addEvent (juce::MidiMessage::noteOff (1, n.pitch), projectEnd * ticksPerQuarter);
                any = true;
            }
        }

        if (! any)
            continue;

        sequence.sort();
        sequence.updateMatchedPairs();
        midi.addTrack (sequence);
        ++written;
    }

    if (written == 0)
        return Result::fail ("The project has no MIDI notes to export");

    if (! target.getParentDirectory().createDirectory())
        return Result::fail ("Could not create the folder " + target.getParentDirectory().getFullPathName().toStdString());

    const auto temp = target.getSiblingFile (target.getFileName() + ".tmp");
    temp.deleteFile();
    {
        juce::FileOutputStream out (temp);
        if (! out.openedOk() || ! midi.writeTo (out, 1))
        {
            temp.deleteFile();
            return Result::fail ("Could not write " + target.getFullPathName().toStdString());
        }
    }

    if (! temp.moveFileTo (target))
    {
        temp.deleteFile();
        return Result::fail ("Could not write " + target.getFullPathName().toStdString());
    }
    return Result::ok();
}

} // namespace aurora::engine
