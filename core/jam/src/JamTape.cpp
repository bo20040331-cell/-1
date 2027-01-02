// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/JamTape.h"
#include "aurora/jam/MidiTap.h"
#include "aurora/jam/StudioSound.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace aurora::jam
{
namespace
{
    constexpr double shortestNote = 0.03;   // a hand that slides brushes past notes nobody means

    /** See velocityOf(): what is not a solo note, but for the short strokes of the snare. */
    bool isSolo (const Sound& s) noexcept
    {
        return s.kind == Sound::Kind::soloBass || s.kind == Sound::Kind::soloPiano || s.kind == Sound::Kind::soloStrings
            || s.kind == Sound::Kind::soloGuitar
            || (s.kind == Sound::Kind::snare && s.seconds <= 0.12f);
    }
}

namespace
{
    /** Players who follow somebody get faster and slower; a take has one tempo. This tells when
        something would have happened at that one, so that it stays on its beat. */
    class EvenTime
    {
    public:
        explicit EvenTime (double bpmOfTake) : bpm (bpmOfTake) {}

        void add (const TapeEvent& e)
        {
            if (e.step < 0 || ! (e.bpm > 0.0) || ! (bpm > 0.0))
                return;
            const auto beat = e.step / 16 * 4.0 + e.intoBar * e.bpm / 60.0;
            if (points.empty())
            {
                points.push_back ({ e.time, e.time, beat, e.bpm });
                return;
            }
            const auto& last = points.back();
            const auto passed = e.time - last.time, byClock = passed * last.bpm / 60.0, beats = beat - last.beat;
            if (passed <= 0.0)
                return;
            changes = changes || std::abs (e.bpm - bpm) > 1.0e-6;
            // They were moved to another place in the song, or had stopped: only the clock counts.
            const bool goesOn = beats > 0.0 && std::abs (beats - byClock) < 0.3 + 0.3 * byClock;
            points.push_back ({ e.time, last.even + (goesOn ? beats : byClock) * 60.0 / bpm, beat, e.bpm });
        }

        double operator() (double time) const
        {
            if (! changes)
                return time;
            auto after = std::upper_bound (points.begin(), points.end(), time, [] (double t, const Point& p) { return t < p.time; });
            if (after == points.begin())
                return points.front().even - (points.front().time - time) * points.front().bpm / bpm;
            const auto& p = *(after - 1);
            if (after == points.end())
                return p.even + (time - p.time) * p.bpm / bpm;
            return p.even + (time - p.time) * (after->even - p.even) / (after->time - p.time);
        }

    private:
        struct Point { double time, even, beat, bpm; };
        std::vector<Point> points;
        double bpm = 0.0;
        bool changes = false;
    };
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
    struct Held { bool on = false; int pitch = 0; int voice = 0; double since = 0.0; float level = 0.0f; };
    std::array<Held, 8> hands;

    Take take;
    double beatAt = 0.0;                    // the time of some beginning of a bar
    const auto keep = [&] (TakePart::Who who, int index, int pitch, double start, double end, float level, bool solo = true)
    {
        const auto s = std::max (start, from), e = std::min (end, to);
        if (e - s > 1.0e-4)
            played[{ (int) who, index }].push_back ({ { std::clamp (pitch, 0, 127), s, e - s, velocityOf (level, solo) }, level });
    };
    const auto letGo = [&] (Held& h, double at, float level)
    {
        if (h.on && at - h.since >= shortestNote)
            keep (TakePart::Who::yourHand, h.voice, h.pitch, h.since, at, std::max (h.level, level));
        h.on = false;
    };

    for (const auto& e : events)
    {
        if (e.time > to)
            break;
        if (e.step >= 0 && e.bpm > 0.0 && e.time >= from && take.bpm <= 0.0)
        {
            take.bpm = e.bpm;
            beatAt = e.time - e.intoBar;
        }
        switch (e.kind)
        {
            case TapeEvent::Kind::handOn:
            {
                auto& h = hands[(std::size_t) e.hand % hands.size()];
                letGo (h, e.time, 0.0f);
                h = { true, e.sound.pitch, e.hand == TapeEvent::guitarHand ? TakePart::yourGuitar : (int) e.voice, e.time, e.sound.level };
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
                keep (guest ? TakePart::Who::guest : TakePart::Who::player, guest ? e.sound.guest : e.sound.kind == Sound::Kind::soloGuitar ? TakePart::guitarist : (int) player,
                      midi.note, e.time, e.time + midi.seconds, e.sound.level, isSolo (e.sound));
                break;
            }
        }
    }
    for (auto& h : hands)
        letGo (h, to, 0.0f);

    EvenTime even (take.bpm);
    for (const auto& e : events)
        if (e.time >= from && e.time <= to)
            even.add (e);
    for (auto& [who, notes] : played)
        for (auto& [n, level] : notes)
        {
            const auto end = even (n.start + n.length);
            n.start = even (n.start);
            n.length = std::max (1.0e-3, end - n.start);
        }

    double first = even (to), last = even (from);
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
