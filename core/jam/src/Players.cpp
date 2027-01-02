// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/Players.h"

#include <algorithm>
#include <cmath>

namespace aurora::jam
{
namespace
{
    constexpr int stepsPerBar = 16;

    int evenSteps (double seconds, double sixteenth) noexcept
    {
        return 2 * (int) std::lround (seconds / sixteenth / 2.0);
    }

    template <typename... Steps>
    bool among (int step, Steps... steps) noexcept { return ((step == steps) || ...); }
}

float Players::chance() noexcept
{
    random ^= random << 13;
    random ^= random >> 17;
    random ^= random << 5;
    return (float) (random >> 8) / 16777216.0f;
}

void Players::setPresent (Player p, bool shouldPlay) noexcept
{
    present[(std::size_t) p] = shouldPlay;
    if (! shouldPlay && speaking && speaker == (int) p)
        speaking = false;
    if (! shouldPlay && seconding && second == (int) p)
        seconding = false;
}

void Players::setManner (Manner m) noexcept
{
    if (manner == m)
        return;
    manner = m;
    together = m == Manner::together;
    seconding = false;
    soloist = nobody;
    sectionEnd = position;
}

/** Mixed: turns, all together, or one of them for himself, for two to five bars. Never the same twice. */
void Players::nextSection() noexcept
{
    const auto now = soloist != nobody ? 2 : together ? 1 : 0;
    const auto next = (now + 1 + oneOf (2)) % 3;
    together = next == 1;
    soloist = nobody;
    if (next == 2)
    {
        const auto from = oneOf (3);
        for (int i = 0; i < 3 && soloist == nobody; ++i)
            if (const auto p = std::array { Player::piano, Player::strings, Player::bass }[(std::size_t) ((from + i) % 3)]; isPresent (p))
                soloist = (int) p;
    }
    sectionEnd = position + stepsPerBar * (2 + oneOf (4));
    arc = next == 1 ? 0.6f + 0.3f * chance() : 0.25f + 0.4f * chance();
}

void Players::setBpm (double b) noexcept
{
    if (std::isfinite (b))
        bpm = std::clamp (b, 40.0, 240.0);
}

void Players::start() noexcept
{
    running = true;
    position = 0;
    speaking = seconding = guestWaiting = false;
    answers = room = 0;
    sectionEnd = 0;
}

double Players::startOf (int step) const noexcept
{
    static constexpr std::array<double, 4> long_ { 0.0, 4.0 / 3.0, 8.0 / 3.0, 10.0 / 3.0 };
    return swings (song.style) ? (double) (step - step % 4) + long_[(std::size_t) (step % 4)] : (double) step;
}

void Players::goTo (int step) noexcept
{
    position = std::max (0, step);
    speaking = seconding = guestWaiting = false;
    sectionEnd = guestSince = position;
    if (position % stepsPerBar != 0)
        chooseChord (position / stepsPerBar);
}

void Players::stop() noexcept
{
    running = speaking = seconding = guestWaiting = false;
}

//==============================================================================
void Players::hear (int note, float loudness, double now, bool begins) noexcept
{
    if (! std::isfinite (now) || note < 0 || note > 127)
        return;
    const auto gap = now - lastHeard;
    if (! singing && gap > 1.1)
        heardCount = 0;   // a new phrase

    if (heardCount == 0 || ! singing || begins || heard[heardCount - 1].pitch != note)
    {
        if (heardCount == heard.size())
        {
            std::copy (heard.begin() + 1, heard.end(), heard.begin());
            --heardCount;
        }
        heard[heardCount++] = { note, now, 0.05 };
    }
    else
        heard[heardCount - 1].length = now - heard[heardCount - 1].start;

    if (singing)
        weights[(std::size_t) (note % 12)] += (float) std::clamp (gap, 0.0, 0.1);
    lastHeard = now;
    yoursTold = false;
    singing = true;
    energy += (std::clamp (loudness * 1.1f, 0.15f, 1.0f) - energy) * (float) std::clamp (gap, 0.0, 0.1) * 1.2f;
    answers = room = 0;
    if (! together)
        speaking = false;   // you play: they make way
}

void Players::setMood (float m) noexcept
{
    mood = std::isfinite (m) ? std::clamp (m, 0.05f, 1.0f) : 0.5f;
}

int Players::chooseChord (int bar) noexcept
{
    float total = 0.0f;
    for (const auto w : weights)
        total += w;
    const auto expected = key.loopDegree (bar);
    auto best = expected;
    chordNow = song.at (bar);
    if (chordNow)
        best = key.stepOf (chordNow->root + 12) % 7 + 1;   // the nearest of the key, for those who count in degrees
    else if (total > 0.3f)
    {
        auto top = -1.0f;
        for (const auto d : { 1, 4, 5, 6, 2, 3 })
        {
            auto fit = d == expected ? 0.18f * total : d == degree ? -0.12f * total : 0.0f;
            constexpr std::array<float, 3> matters { 1.0f, 0.9f, 0.7f };
            const auto notes = key.chord (d);
            for (std::size_t i = 0; i < notes.size(); ++i)
                fit += weights[(std::size_t) (notes[i] % 12)] * matters[i];
            if (fit > top)
            {
                top = fit;
                best = d;
            }
        }
    }
    for (auto& w : weights)
        w *= 0.25f;   // what you play now counts more than what you played
    return degree = best;
}

ChordOf::Notes Players::chordNotes() const noexcept
{
    if (chordNow)
        return chordNow->notes();
    const auto c = key.chord (degree);
    return { { c[0], c[1], c[2], 0 }, 3 };
}

bool Players::isInChord (int note) const noexcept
{
    const auto c = chordNotes();
    return std::any_of (c.pitch.begin(), c.pitch.begin() + (std::ptrdiff_t) c.count, [note] (int n) { return (note - n) % 12 == 0; });
}

/** Under a chord with notes from outside the key, the key's own note beside one of
    them would rub: B over C7. Whoever speaks, also a guest, then takes the chord's. */
int Players::fitted (int note) const noexcept
{
    if (! chordNow || isInChord (note))
        return note;
    for (const auto n : { note - 1, note + 1 })
        if (isInChord (n) && ! key.contains (n))
            return n;
    return note;
}

//==============================================================================
/** Your last phrase in sixteenth notes, at most two bars. */
Phrase Players::yourPhrase() const noexcept
{
    Phrase p;
    std::size_t first = heardCount > 10 ? heardCount - 10 : 0;
    while (first < heardCount && heard[first].length <= 0.07)
        ++first;   // slipped over on the way, not meant
    for (auto i = first; i < heardCount; ++i)
    {
        const auto& h = heard[i];
        if (h.length <= 0.07)
            continue;
        const auto at = evenSteps (h.start - heard[first].start, sixteenth());
        if (at > 28)
            break;
        if (p.count > 0 && p.notes[p.count - 1].at == at)
            p.notes[p.count - 1].pitch = h.pitch;
        else
            p.add ({ h.pitch, at, std::clamp (evenSteps (h.length, sixteenth()), 2, 16) });
    }
    return p;
}

Phrase Players::reply (const Phrase& phrase, Player who) noexcept
{
    Phrase out;
    if (phrase.empty())
        return out;

    const auto first = key.stepOf (phrase.notes[0].pitch);
    const auto way = oneOf (7);
    const auto up = chance() < 0.5f ? 1 : -1;
    for (const auto& n : phrase.view())
    {
        const auto step = key.stepOf (n.pitch);
        switch (way)
        {
            case 1:  out.add ({ key.noteAt (2 * first - step), n.at, n.length }); break;   // upside down
            case 2:  out.add ({ key.noteAt (step + 2 * up), n.at, n.length }); break;      // a third away
            case 3:                                                                         // with little steps in between
                if (n.length >= 4 && out.count + 2 <= 14)
                {
                    out.add ({ key.noteAt (step), n.at, 2 });
                    out.add ({ key.noteAt (step + (chance() < 0.5f ? 1 : -1)), n.at + 2, n.length - 2 });
                    break;
                }
                [[fallthrough]];
            case 4:  out.add ({ key.noteAt (step), n.at + (n.at % 8 != 0 ? 0 : 2), std::max (2, n.length - 2) }); break;   // off the beat
            case 5:                                                                         // short notes, said twice
                if (n.length >= 4 && out.count + 2 <= 14)
                {
                    out.add ({ key.noteAt (step), n.at, 1 });
                    out.add ({ key.noteAt (step), n.at + 2, 2 });
                    break;
                }
                out.add ({ key.noteAt (step), n.at, 1 });
                break;
            case 6:  out.add ({ key.noteAt (step + (int) out.count % 3), n.at, n.length }); break;   // climbs away from yours
            default: out.add ({ key.noteAt (step), n.at, n.length }); break;               // yours, only the end differs
        }
    }

    const bool onGuitar = guitar && who == Player::strings;
    const auto low = who == Player::bass ? 36 : onGuitar ? 52 : 64, high = who == Player::bass ? 55 : onGuitar ? 79 : who == Player::piano ? 88 : 91;
    float middle = 0.0f;
    for (const auto& n : out.view())
        middle += (float) n.pitch / (float) out.count;
    const auto move = 12 * (int) std::lround (((float) (low + high) * 0.5f - middle) / 12.0f);
    for (std::size_t i = 0; i < out.count; ++i)
    {
        auto& p = out.notes[i].pitch;
        p += move;
        while (p < low)  p += 12;
        while (p > high) p -= 12;
    }

    auto& last = out.notes[out.count - 1];
    const auto isHome = [this] (int n) { return isInChord (n); };
    for (int k = 0; k < 6; ++k)
    {
        if (isHome (last.pitch + k)) { last.pitch += k; break; }
        if (isHome (last.pitch - k)) { last.pitch -= k; break; }
    }
    last.length = std::max (last.length, 4);
    return out;
}

void Players::speak (int to, const Phrase& phrase) noexcept
{
    std::array<Player, 3> can {};
    std::size_t count = 0;
    for (const auto p : { Player::piano, Player::strings, Player::bass })
        if (isPresent (p) && (soloist != nobody ? (int) p == soloist : (int) p != to))
            can[count++] = p;
    if (count == 0 || phrase.empty())
        return;

    const auto who = guitar && to == you && isPresent (Player::strings) ? Player::strings : can[(std::size_t) turn++ % count];
    line = reply (phrase, who);
    if (together || soloist != nobody)
        line = longer (line, phrase, who);
    else if (manner == Manner::mixed && line.count > 3 && chance() < 0.3f)
        line.count = 2 + (std::size_t) oneOf (2);   // only a few notes this time
    const auto& last = line.notes[line.count - 1];
    speaking = everSaid = true;
    guestSpeaking = false;
    speaker = (int) who;
    spokenFrom = position;
    spokenEnd = last.at + last.length + 2;
    spokenNote = line.notes[0].pitch;
    said = line;
    ++answers;
    exchange = { to, speaker, exchange.count + 1 };
    if (seconding && second == speaker)
        seconding = false;   // he has the word now
}

/** The answer and one more like it, one or two bars later, if it fits. */
Phrase Players::longer (const Phrase& first, const Phrase& heardPhrase, Player who) noexcept
{
    auto out = first;
    if (first.empty() || first.count * 2 > Phrase::capacity)
        return out;
    const auto& last = first.notes[first.count - 1];
    const auto shift = std::max (1, (last.at + last.length + stepsPerBar / 2 - 1) / (stepsPerBar / 2)) * (stepsPerBar / 2);
    const auto more = reply (heardPhrase, who);
    for (const auto& n : more.view())
        out.add ({ n.pitch, n.at + shift, n.length });
    return out;
}

Sound::Kind Players::soloKindOf (int player) const noexcept
{
    using K = Sound::Kind;
    return player == (int) Player::bass ? K::soloBass : player == (int) Player::piano ? K::soloPiano : guitar ? K::soloGuitar : K::soloStrings;
}

/** Another player goes along with the one who speaks: his rhythm, half a bar
    later, on notes of the chord, so that the two fit. */
void Players::joinIn() noexcept
{
    std::array<Player, 3> can {};
    std::size_t count = 0;
    for (const auto p : { Player::strings, Player::piano, Player::bass })
        if (isPresent (p) && (int) p != speaker)   // never both at once
            can[count++] = p;
    if (count == 0 || said.empty())
        return;
    const auto who = can[(std::size_t) turn % count];
    secondLine = reply (said, who);
    for (std::size_t i = 0; i < secondLine.count; ++i)
        for (int k = 0; k < 6; ++k)
        {
            auto& p = secondLine.notes[i].pitch;
            if (isInChord (p + k)) { p += k; break; }
            if (isInChord (p - k)) { p -= k; break; }
        }
    const auto& last = secondLine.notes[secondLine.count - 1];
    second = (int) who;
    secondFrom = position;
    secondEnd = last.at + last.length + 2;
    seconding = true;
}

void Players::hearGuest (const Phrase& p) noexcept
{
    guestLine = {};
    guestLine.guest = std::max (0, p.guest);
    for (const auto& n : p.view())
        guestLine.add ({ std::clamp (n.pitch, 36, 96), std::clamp (n.at, 0, 63), std::clamp (n.length, 1, 64) });
    guestWaiting = running && ! guestLine.empty();
    guestSince = position;
}

/** Asked on every beat, after converse(). */
void Players::letGuestSpeak() noexcept
{
    if (! guestWaiting)
        return;
    if (position - guestSince > 4 * stepsPerBar)
    {
        guestWaiting = false;   // too late, it would answer something long gone
        return;
    }
    if (singing && ! together)
        return;
    if (speaking && ! guestSpeaking && position > spokenFrom && spokenEnd - (position - spokenFrom) <= 8)
        return;   // the one before him is about to end

    guestWaiting = seconding = false;
    line = said = guestLine;
    speaking = guestSpeaking = everSaid = true;
    speaker = (int) Player::strings;
    spokenFrom = position;
    spokenEnd = 0;
    for (const auto& n : line.view())
        spokenEnd = std::max (spokenEnd, n.at + n.length);
    spokenEnd += 2;
    spokenNote = line.notes[0].pitch;
    ++answers;
    exchange = { you, speaker, exchange.count + 1 };
}

/** Who talks next? Asked on every beat. */
void Players::converse (double now) noexcept
{
    const auto quiet = now - lastHeard;
    // Told as soon as you pause, also while they are still talking.
    if (! yoursTold && ! singing && quiet >= pauseSeconds && heardCount > 0)
        if (const auto phrase = yourPhrase(); ! phrase.empty())
        {
            yours = { phrase, yours.count + 1, std::max (0, position - (int) std::lround (quiet / sixteenth())) };
            yoursTold = true;
        }
    if (together)
    {
        const auto at = position - spokenFrom;
        if (speaking && ! seconding && ! singing && at >= stepsPerBar / 2 && spokenEnd - at > 6)
            joinIn();
        // You go on playing: somebody goes along with what you just played.
        if (singing && ! speaking && position % stepsPerBar == 0 && heardCount >= 3)
            if (const auto phrase = yourPhrase(); phrase.count >= 2)
                speak (you, phrase);
        // The next one comes in on the last beat of the one before.
        if (speaking && ! singing && answers > 0 && answers < 6 && spokenEnd - at <= 4)
            speaking = false;
    }
    if (speaking || singing || quiet < pauseSeconds)
        return;
    if (heardCount > 0 && answers == 0)
    {
        const auto phrase = yourPhrase();
        heardCount = 0;
        if (! phrase.empty())
        {
            speak (you, phrase);
            return;
        }
    }
    if (everSaid && answers > 0 && answers < (together ? 6 : 3))
    {
        speak (speaker, said);
        return;
    }
    // They have answered: two bars of room for you. If you only listen, they go on among themselves.
    if (everSaid && ++room >= (together ? 4 : 8))
    {
        room = 0;
        answers = 1;
        exchange = { speaker, you, exchange.count + 1 };
        if (quiet > restAfterSeconds)
            stop();
    }
}

//==============================================================================
/** The accompaniment of a named style: one bar of drums, bass and chords, a
    little busier when you are. */
void Players::playStyle (SoundList& out, int s, int bar, int lead, float behind) noexcept
{
    using K = Sound::Kind;
    const auto six = (float) sixteenth();
    const bool lively = energy > 0.42f;
    const auto hit = [&] (K kind, float level, bool shortOne = false)
    {
        out.add ({ kind, 0, kind == K::kick ? 0.28f : kind == K::hat || shortOne ? 0.05f : 0.16f, level * behind });
    };
    const auto notes = chordNotes();
    const auto root = chordNow ? chordNow->bass() : key.root (degree);
    const auto third = isInChord (root + 3) ? 3 : 4, fifth = isInChord (root + 6) && ! isInChord (root + 7) ? 6 : 7;

    if (isPresent (Player::drums))
    {
        switch (song.style)
        {
            case Style::blues:
                if (among (s, 0, 8) || (lively && s == 10))  hit (K::kick, 0.8f);
                if (among (s, 4, 12))                        hit (K::snare, 0.45f);
                if (s % 2 == 0)                              hit (K::hat, s % 4 == 0 ? 0.26f : 0.18f);
                break;
            case Style::jazz:
                if (s == 0)                                  hit (K::kick, 0.35f);
                if (among (s, 0, 4, 6, 8, 12, 14))           hit (K::hat, among (s, 4, 12) ? 0.28f : 0.18f);
                if (lively && bar % 2 == 1 && s == 10)       hit (K::snare, 0.16f, true);
                break;
            case Style::rock:
                if (among (s, 0, 8, 10))                     hit (K::kick, 0.95f);
                if (among (s, 4, 12))                        hit (K::snare, 0.6f);
                if (s % 2 == 0)                              hit (K::hat, s % 4 == 0 ? 0.28f : 0.2f);
                break;
            case Style::funk:
                if (among (s, 0, 3, 10))                     hit (K::kick, 0.9f);
                if (among (s, 4, 12))                        hit (K::snare, 0.55f);
                else if (lively && among (s, 7, 9))          hit (K::snare, 0.1f, true);
                hit (K::hat, s % 4 == 0 ? 0.24f : s % 2 == 0 ? 0.18f : 0.1f);
                break;
            case Style::bossa:
                if (among (s, 0, 6, 8, 14))                  hit (K::kick, s % 8 == 0 ? 0.6f : 0.4f);
                if (bar % 2 == 0 ? among (s, 0, 6, 12) : among (s, 4, 10)) hit (K::snare, 0.2f, true);
                if (s % 2 == 0)                              hit (K::hat, 0.15f);
                break;
            case Style::lofi:
                if (among (s, 0, 7, 10))                     hit (K::kick, 0.8f);
                if (among (s, 4, 12))                        hit (K::snare, 0.35f);
                if (s % 2 == 0)                              hit (K::hat, 0.14f);
                break;
            case Style::house:
                if (s % 4 == 0)                              hit (K::kick, 1.0f);
                if (among (s, 4, 12))                        hit (K::snare, 0.4f);
                if (s % 4 == 2)                              hit (K::hat, 0.3f);
                else if (lively && s % 2 == 1)               hit (K::hat, 0.09f);
                break;
            case Style::ballad:
                if (among (s, 0, 10))                        hit (K::kick, 0.6f);
                if (among (s, 4, 12))                        hit (K::snare, 0.28f);
                if (s % 2 == 0)                              hit (K::hat, 0.12f);
                break;
            case Style::own: break;
        }
        if (bar % 4 == 3 && s > 11 && ! singing && song.style != Style::bossa && song.style != Style::house)
            hit (K::snare, 0.18f + 0.07f * (float) (s - 12));     // leads over
    }

    if (isPresent (Player::bass) && lead != (int) Player::bass)
    {
        const auto play = [&] (int pitch, float steps) { out.add ({ K::bass, pitch, six * steps, 0.42f * behind }); };
        const auto next = song.at (bar + 1);
        switch (song.style)
        {
            case Style::blues:
                if (s % 4 == 0) play (root + std::array { 0, third, fifth, 9 }[(std::size_t) (s / 4)], 3.4f);
                break;
            case Style::jazz:   // walks, and comes to the next root from a step beside it
                if (s % 4 == 0) play (s == 12 ? (next ? next->bass() : root) + (bar % 2 == 0 ? -1 : 1) : root + std::array { 0, third, fifth }[(std::size_t) (s / 4)], 3.4f);
                break;
            case Style::rock:   if (lively ? s % 2 == 0 : s % 4 == 0) play (root, 1.8f); break;
            case Style::funk:   if (among (s, 0, 3, 6, 10, 14)) play (root + (s == 6 || s == 14 ? 12 : 0), 1.2f); break;
            case Style::bossa:  if (among (s, 0, 6, 8, 14)) play (root + (among (s, 6, 8) ? fifth : 0), s % 8 == 0 ? 5.0f : 2.0f); break;
            case Style::lofi:   if (among (s, 0, 10)) play (root + (s == 10 ? fifth : 0), 5.0f); break;
            case Style::house:  if (s % 4 == 2) play (root, 1.6f); break;
            case Style::ballad: if (among (s, 0, 8)) play (root + (s == 8 ? fifth : 0), 7.0f); break;
            case Style::own:    break;
        }
    }

    if (isPresent (Player::piano) && lead != (int) Player::piano)
    {
        const auto chordFor = [&] (float steps, float level)
        {
            for (std::size_t i = 0; i < notes.count; ++i)
                out.add ({ K::piano, notes.pitch[i] + 12, six * steps, level * behind });
        };
        switch (song.style)
        {
            case Style::blues:  if (lively ? among (s, 0, 6, 12) : among (s, 0, 6)) chordFor (s == 0 ? 4.0f : 2.0f, 0.14f); break;
            case Style::jazz:   if (bar % 2 == 0 ? among (s, 0, 6) : among (s, 6, 14)) chordFor (s == 0 ? 3.0f : 1.6f, 0.13f); break;
            case Style::rock:   if (among (s, 0, 8) || (lively && s == 14)) chordFor (s == 14 ? 1.6f : 6.0f, 0.15f); break;
            case Style::funk:   if (among (s, 3, 6, 11) || (lively && s == 14)) chordFor (0.9f, 0.15f); break;
            case Style::bossa:  if (bar % 2 == 0 ? among (s, 0, 6, 12) : among (s, 4, 10)) chordFor (2.6f, 0.13f); break;
            case Style::lofi:   if (among (s, 0, 7)) chordFor (s == 0 ? 6.0f : 8.0f, 0.13f); break;
            case Style::house:  if (among (s, 0, 3, 6, 10, 13)) chordFor (1.4f, 0.14f); break;
            case Style::ballad:
                if (s == 0) chordFor (8.0f, 0.12f);
                else if (s % 4 == 0 || (lively && s % 2 == 0))
                    out.add ({ K::piano, notes.pitch[(std::size_t) (s / 2) % notes.count] + 24, six * 3.0f, 0.12f * behind });
                break;
            case Style::own:    break;
        }
    }

    // Held chords only where they belong.
    const bool holds = song.style == Style::ballad || song.style == Style::rock || song.style == Style::lofi || song.style == Style::house;
    if (isPresent (Player::strings) && lead != (int) Player::strings && s == 0)
        for (std::size_t i = 0; i < notes.count; ++i)
            out.add ({ K::pad, notes.pitch[i] + 12, six * (float) stepsPerBar, (holds ? 0.09f : 0.05f) * behind });
}

SoundList Players::step (double now) noexcept
{
    SoundList out;
    if (! running)
        return out;

    const auto s = position % stepsPerBar, bar = position / stepsPerBar;
    if (singing && now - lastHeard > 0.12)
        singing = false;
    if (s == 0)
        chooseChord (bar);
    if (manner == Manner::mixed && s == 0 && position >= sectionEnd)
        nextSection();
    if (s % 4 == 0)
    {
        converse (now);
        letGuestSpeak();
    }
    if (! running)
        return out;
    if (! singing)
    {
        const bool theirOwn = mood == 0.5f;
        energy += ((theirOwn && manner == Manner::mixed ? arc : mood) - energy) * (theirOwn && manner != Manner::mixed ? 0.004f : 0.02f);
    }

    const auto six = (float) sixteenth(), e = energy;
    const auto behind = (singing ? 0.34f : 0.44f) + 0.4f * e;   // quieter while you play
    const auto lead = speaking ? speaker : nobody;
    const auto notes = chordNotes();
    const std::span<const int> chord (notes.pitch.data(), notes.count);
    using K = Sound::Kind;

    if (song.style != Style::own)
        playStyle (out, s, bar, lead, behind);
    else
    {
        if (isPresent (Player::drums))
        {
            if (e > 0.42f)
            {
                if (among (s, 0, 8, 10))  out.add ({ K::kick, 0, 0.28f, 0.9f * behind });
                if (among (s, 4, 12))     out.add ({ K::snare, 0, 0.16f, 0.5f * behind });
                if (s % 2 == 0)           out.add ({ K::hat, 0, 0.05f, (s % 4 != 0 ? 0.16f : 0.26f) * behind });
            }
            else
            {
                if (among (s, 0, 8))      out.add ({ K::kick, 0, 0.28f, 0.8f * behind });
                if (s % 4 == 2)           out.add ({ K::hat, 0, 0.05f, 0.18f * behind });
                if (s == 12)              out.add ({ K::snare, 0, 0.05f, 0.2f * behind });
            }
            if (bar % 4 == 3 && s > 11 && ! singing)   // leads over into the next four bars
                out.add ({ K::snare, 0, 0.10f, (0.2f + 0.08f * (float) (s - 12)) * behind });
        }
        if (isPresent (Player::bass) && lead != (int) Player::bass && (e > 0.4f ? among (s, 0, 6, 8, 14) : among (s, 0, 8)))
            out.add ({ K::bass, (chordNow ? chordNow->bass() : key.root (degree)) + (s == 14 ? 7 : 0), six * (s % 8 != 0 ? 2.0f : 5.0f), 0.42f * behind });
        if (isPresent (Player::piano) && lead != (int) Player::piano
            && (e > 0.62f ? among (s, 0, 3, 6, 10, 12) : e > 0.34f ? among (s, 0, 6, 12) : s == 0))
            for (const auto n : chord)
                out.add ({ K::piano, n + 12, six * (s != 0 ? 4.0f : 8.0f), 0.15f * behind });
        if (isPresent (Player::strings) && lead != (int) Player::strings && s == 0)
            for (const auto n : chord)
                out.add ({ K::pad, n + 12, six * (float) stepsPerBar, 0.09f * behind });
    }

    if (speaking)
    {
        const auto at = position - spokenFrom;
        for (const auto& n : line.view())
            if (n.at == at)
            {
                spokenNote = fitted (n.pitch);
                out.add ({ guestSpeaking && speaker == (int) Player::strings ? K::soloStrings : soloKindOf (speaker),
                           spokenNote, six * (float) n.length, singing ? 0.2f : 0.44f, guestSpeaking ? line.guest : 0 });
            }
        if (at >= spokenEnd)
            speaking = false;
    }
    if (seconding)
    {
        const auto at = position - secondFrom;
        for (const auto& n : secondLine.view())
            if (n.at == at)
                out.add ({ soloKindOf (second),
                           fitted (n.pitch), six * (float) n.length, singing ? 0.12f : 0.26f });
        if (at >= secondEnd)
            seconding = false;
    }
    ++position;
    return out;
}
} // namespace aurora::jam
