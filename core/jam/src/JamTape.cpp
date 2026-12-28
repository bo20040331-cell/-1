// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/JamTape.h"
#include "aurora/jam/MidiTap.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace aurora::jam
{
namespace
{
    constexpr double shortestNote = 0.03;   // a hand that slides brushes past notes nobody means
    constexpr int loudestVelocity = 104;

    /** Loud and soft stay as they were; the loudest note of a part gets the same velocity in every part. */
    void setVelocities (std::vector<std::pair<TakePart::Note, float>>& notes)
    {
        float loudest = 0.0f;
        for (const auto& [note, level] : notes)
            loudest = std::max (loudest, level);
        for (auto& [note, level] : notes)
            note.velocity = std::clamp ((int) std::lround (loudest > 0.0f ? level / loudest * (float) loudestVelocity : 0.0f), 24, 127);
    }
}

void JamTape::forget()
{
    events.clear();
    somethingPlayed = false;
}

void JamTape::collect (TapeFeed& feed)
{
    while (const auto e = feed.pop())
    {
        const bool begins = e->kind == TapeEvent::Kind::sound || e->kind == TapeEvent::Kind::handOn;
        if (! recording && begins && (newStretch || (lastPlayed >= 0.0 && e->time - lastPlayed > newStretchSeconds)))
            forget();
        if (begins)
        {
            newStretch = false;
            somethingPlayed = true;
        }
        lastPlayed = e->time;
        if (! recording || e->time - startedAt <= longestSeconds)
            events.push_back (*e);
    }
    if (! recording)
        while (! events.empty() && lastPlayed - events.front().time > rememberedSeconds)
            events.pop_front();
}

void JamTape::start (double now)
{
    recording = true;
    startedAt = now;
}

Take JamTape::stop (double now)
{
    if (! recording)
        return {};
    recording = false;
    return make (startedAt, std::min (now, startedAt + longestSeconds));
}

Take JamTape::getJustPlayed (double now) const
{
    return events.empty() ? Take() : make (events.front().time, now);
}

Take JamTape::make (double from, double to) const
{
    using Notes = std::vector<std::pair<TakePart::Note, float>>;   // with how loud it was
    std::map<std::pair<int, int>, Notes> played;
    struct Held { bool on = false; int pitch = 0; VoiceKind voice = VoiceKind::human; double since = 0.0; float level = 0.0f; };
    std::array<Held, 8> hands;

    Take take;
    double beatAt = 0.0;                    // the time of some beginning of a bar
    const auto keep = [&] (TakePart::Who who, int index, int pitch, double start, double end, float level)
    {
        const auto s = std::max (start, from), e = std::min (end, to);
        if (e - s > 1.0e-4)
            played[{ (int) who, index }].push_back ({ { std::clamp (pitch, 0, 127), s, e - s, 100 }, level });
    };
    const auto letGo = [&] (Held& h, double at, float level)
    {
        if (h.on && at - h.since >= shortestNote)
            keep (TakePart::Who::yourHand, (int) h.voice, h.pitch, h.since, at, std::max (h.level, level));
        h.on = false;
    };

    for (const auto& e : events)
    {
        if (e.time > to)
            break;
        if (e.step >= 0 && e.bpm > 0.0 && e.time >= from && take.bpm <= 0.0)
        {
            take.bpm = e.bpm;
            beatAt = e.time - (e.step % 16) * 15.0 / e.bpm;
        }
        switch (e.kind)
        {
            case TapeEvent::Kind::handOn:
            {
                auto& h = hands[(std::size_t) e.hand % hands.size()];
                letGo (h, e.time, 0.0f);
                h = { true, e.sound.pitch, e.voice, e.time, e.sound.level };
                break;
            }
            case TapeEvent::Kind::handOff:
                letGo (hands[(std::size_t) e.hand % hands.size()], e.time, e.sound.level);
                break;
            case TapeEvent::Kind::silence:
                for (auto& [who, notes] : played)
                    if (who.first != (int) TakePart::Who::yourHand)
                        for (auto& [n, level] : notes)
                            n.length = std::min (n.length, std::max (0.02, e.time - n.start));
                break;
            case TapeEvent::Kind::sound:
            {
                const auto midi = toMidi (e.sound);
                const auto player = playerOf (e.sound.kind);
                if (player == Player::drums && e.time < from)
                    break;                  // the hit is over; only its beginning counts
                const bool guest = e.sound.guest > 0;
                keep (guest ? TakePart::Who::guest : TakePart::Who::player, guest ? e.sound.guest : (int) player,
                      midi.note, e.time, e.time + midi.seconds, e.sound.level);
                break;
            }
        }
    }
    for (auto& h : hands)
        letGo (h, to, 0.0f);

    double first = to, last = from;
    for (auto& [who, notes] : played)
        for (const auto& [n, level] : notes)
        {
            first = std::min (first, n.start);
            last = std::max (last, n.start + n.length);
        }
    // Begins with a bar, so that the notes sit on the project's bars and beats.
    auto origin = first;
    if (take.bpm > 0.0)
    {
        const auto bar = 240.0 / take.bpm;
        origin = beatAt + std::floor ((first - beatAt) / bar + 1.0e-6) * bar;
    }

    for (auto& [who, notes] : played)
    {
        setVelocities (notes);
        TakePart part;
        part.who = (TakePart::Who) who.first;
        part.index = who.second;
        for (auto& [n, level] : notes)
        {
            n.start = std::max (0.0, n.start - origin);
            part.notes.push_back (n);
        }
        std::stable_sort (part.notes.begin(), part.notes.end(), [] (const auto& a, const auto& b)
        {
            return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
        });
        // On one track a pitch can only sound once at a time: the next one ends the one before.
        std::array<int, 128> sounding;
        sounding.fill (-1);
        std::vector<TakePart::Note> clean;
        for (const auto& n : part.notes)
        {
            if (auto& before = sounding[(std::size_t) n.pitch]; before >= 0)
            {
                auto& b = clean[(std::size_t) before];
                if (n.start - b.start < 0.02)
                {
                    b.length = std::max (b.length, n.length);
                    b.velocity = std::max (b.velocity, n.velocity);
                    continue;
                }
                b.length = std::min (b.length, n.start - b.start);
            }
            sounding[(std::size_t) n.pitch] = (int) clean.size();
            clean.push_back (n);
        }
        part.notes = std::move (clean);
        take.parts.push_back (std::move (part));
    }
    take.seconds = take.parts.empty() ? 0.0 : last - origin;
    return take;
}
} // namespace aurora::jam
