// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/MidiFileIO.h"

#include "SafeFileReplace.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <deque>
#include <cmath>
#include <map>
#include <tuple>

namespace aurora::engine
{

using core::Result;

namespace
{
    constexpr int ticksPerQuarter = 960;

    /** Notes of one sequence, per channel (1-16). Note-offs (or note-ons with
        velocity 0) end the oldest open note of that channel and pitch (first in,
        first out), so overlapping notes of one pitch keep their own lengths.
        A note-on without a note-off ends at the end of the track. */
    std::map<int, std::vector<MidiNoteInfo>> notesByChannel (const juce::MidiMessageSequence& sequence, double ticksPerBeat)
    {
        struct Open { double tick; int velocity; };
        std::map<std::pair<int, int>, std::deque<Open>> open;   // (channel, pitch)
        std::map<int, std::vector<MidiNoteInfo>> result;

        auto add = [&] (int channel, int pitch, const Open& on, double offTick)
        {
            MidiNoteInfo n;
            n.pitch = pitch;
            n.velocity = juce::jlimit (1, 127, on.velocity);
            n.startBeat = on.tick / ticksPerBeat;
            n.lengthBeats = std::max (EditSession::minNoteBeats, (offTick - on.tick) / ticksPerBeat);

            auto& notes = result[channel];
            // Two note-ons of one pitch at one time: keep the first (AURORA allows one).
            const bool duplicate = std::any_of (notes.begin(), notes.end(), [&n] (const MidiNoteInfo& x)
            {
                return x.pitch == n.pitch && std::abs (x.startBeat - n.startBeat) < 1.0e-6;
            });
            if (! duplicate)
                notes.push_back (n);
        };

        for (int i = 0; i < sequence.getNumEvents(); ++i)
        {
            const auto& m = sequence.getEventPointer (i)->message;
            const auto key = std::make_pair (m.getChannel(), m.getNoteNumber());
            if (m.isNoteOn())
            {
                open[key].push_back ({ m.getTimeStamp(), (int) m.getVelocity() });
            }
            else if (m.isNoteOff (true))
            {
                auto& queue = open[key];
                if (queue.empty())
                    continue;   // a note-off without a note-on
                add (key.first, key.second, queue.front(), m.getTimeStamp());
                queue.pop_front();
            }
        }

        const auto endTick = sequence.getEndTime();
        for (auto& [key, queue] : open)
            for (const auto& on : queue)
                add (key.first, key.second, on, std::max (endTick, on.tick));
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
    if (! midi.readFrom (in, false, &fileType))   // AURORA pairs note-ons and note-offs itself
        return Result::fail (file.getFileName().toStdString() + " is not a MIDI file");
    if (fileType != 0 && fileType != 1)
        return Result::fail ("MIDI files of type 2 (independent patterns) are not supported");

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

Result writeMidiFile (const EditSession& session, const juce::File& target, double tempoBpm, int numerator, int denominator,
                      const std::vector<project::TempoChange>& tempoChanges)
{
    if (target == juce::File() || target.isDirectory())
        return Result::fail ("Choose a file name to export to");
    if (! (tempoBpm > 0.0) || numerator < 1 || denominator < 1)
        return Result::fail ("Invalid tempo or time signature");
    if (auto r = project::validateTempoChanges (tempoChanges); r.failed())
        return r;

    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (ticksPerQuarter);

    juce::MidiMessageSequence conductor;
    conductor.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / tempoBpm)), 0.0);
    conductor.addEvent (juce::MidiMessage::timeSignatureMetaEvent (numerator, denominator), 0.0);
    for (const auto& change : tempoChanges)   // at the same ticks as the notes (beats x resolution)
        conductor.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / change.bpm)),
                            (double) std::llround (change.beat * ticksPerQuarter));
    midi.addTrack (conductor);

    const auto tracks = session.getAudioTracks();
    const auto clips = session.getMidiClips();
    int written = 0;

    for (const auto& track : tracks)
    {
        juce::MidiMessageSequence sequence;
        sequence.addEvent (juce::MidiMessage::textMetaEvent (3, juce::String::fromUTF8 (track.name.c_str())), 0.0);
        struct Event { long long tick; bool on; int pitch, velocity; };
        std::vector<Event> events;
        bool any = false;

        for (const auto& clip : clips)
        {
            if (clip.trackId != track.trackId)
                continue;

            for (const auto& n : clip.notes)
            {
                // Only what the clip plays, cut at its edges.
                // (a note that starts before the clip's content but reaches into
                // it is played from the content start, so it is exported from there).
                const auto start = std::max (n.startBeat, clip.contentStartBeat);
                const auto end = std::min (n.startBeat + n.lengthBeats, clip.contentEndBeat);
                if (end <= start)
                    continue;

                const auto projectStart = clip.startBeat + (start - clip.contentStartBeat);
                const auto projectEnd = clip.startBeat + (end - clip.contentStartBeat);
                events.push_back ({ std::llround (projectStart * ticksPerQuarter), true, n.pitch, n.velocity });
                events.push_back ({ std::llround (projectEnd * ticksPerQuarter), false, n.pitch, 0 });
                any = true;
            }
        }

        if (! any)
            continue;

        // At one tick, note-offs before note-ons: a note that ends where the
        // next one of the same pitch starts must not cut the new one.
        std::stable_sort (events.begin(), events.end(), [] (const Event& a, const Event& b)
        {
            return std::tie (a.tick, a.on) < std::tie (b.tick, b.on);
        });
        for (const auto& e : events)
            sequence.addEvent (e.on ? juce::MidiMessage::noteOn (1, e.pitch, (juce::uint8) e.velocity)
                                    : juce::MidiMessage::noteOff (1, e.pitch), (double) e.tick);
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

    if (! replaceFileSafely (temp, target))
        return Result::fail ("Could not write " + target.getFullPathName().toStdString());
    return Result::ok();
}

} // namespace aurora::engine
