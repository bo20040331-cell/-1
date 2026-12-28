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
}

void Players::setBpm (double b) noexcept
{
    if (std::isfinite (b))
        bpm = std::clamp (b, 48.0, 176.0);
}

void Players::start() noexcept
{
    running = true;
    position = 0;
    speaking = false;
    answers = room = 0;
}

void Players::stop() noexcept
{
    running = speaking = false;
}

//==============================================================================
void Players::hear (int note, float loudness, double now) noexcept
{
    if (! std::isfinite (now) || note < 0 || note > 127)
        return;
    const auto gap = now - lastHeard;
    if (! singing && gap > 1.1)
        heardCount = 0;   // a new phrase

    if (heardCount == 0 || ! singing || heard[heardCount - 1].pitch != note)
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
    singing = true;
    energy += (std::clamp (loudness * 1.1f, 0.15f, 1.0f) - energy) * (float) std::clamp (gap, 0.0, 0.1) * 1.2f;
    answers = room = 0;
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
    if (chords != 0)
    {
        int count = 0;
        while (count < 8 && ((chords >> (4 * count)) & 0xfu) != 0)
            ++count;
        if (count > 0)
            best = std::clamp ((int) ((chords >> (4 * (bar % count))) & 0xfu), 1, 7);
    }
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
    const auto manner = oneOf (4);
    const auto up = chance() < 0.5f ? 1 : -1;
    for (const auto& n : phrase.view())
    {
        const auto step = key.stepOf (n.pitch);
        switch (manner)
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
            default: out.add ({ key.noteAt (step), n.at, n.length }); break;               // yours, only the end differs
        }
    }

    const auto low = who == Player::bass ? 36 : 64, high = who == Player::bass ? 55 : who == Player::piano ? 88 : 91;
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
    const auto isHome = [chord = key.chord (degree)] (int n)
    {
        return std::any_of (chord.begin(), chord.end(), [n] (int c) { return (n - c) % 12 == 0; });
    };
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
        if (isPresent (p) && (int) p != to)
            can[count++] = p;
    if (count == 0 || phrase.empty())
        return;

    const auto who = can[(std::size_t) turn++ % count];
    line = reply (phrase, who);
    const auto& last = line.notes[line.count - 1];
    speaking = everSaid = true;
    speaker = (int) who;
    spokenFrom = position;
    spokenEnd = last.at + last.length + 2;
    spokenNote = line.notes[0].pitch;
    said = line;
    ++answers;
    exchange = { to, speaker, exchange.count + 1 };
}

/** Who talks next? Asked on every beat. */
void Players::converse (double now) noexcept
{
    const auto quiet = now - lastHeard;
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
    if (everSaid && answers > 0 && answers < 3)
    {
        speak (speaker, said);
        return;
    }
    // They have answered: two bars of room for you. If you only listen, they go on among themselves.
    if (everSaid && ++room >= 8)
    {
        room = 0;
        answers = 1;
        exchange = { speaker, you, exchange.count + 1 };
        if (quiet > restAfterSeconds)
            stop();
    }
}

//==============================================================================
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
    if (s % 4 == 0)
        converse (now);
    if (! running)
        return out;
    if (! singing)
        energy += (mood - energy) * (mood == 0.5f ? 0.004f : 0.02f);

    const auto six = (float) sixteenth(), e = energy;
    const auto behind = (singing ? 0.34f : 0.44f) + 0.4f * e;   // quieter while you play
    const auto lead = speaking ? speaker : nobody;
    const auto chord = key.chord (degree);
    using K = Sound::Kind;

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
        out.add ({ K::bass, key.root (degree) + (s == 14 ? 7 : 0), six * (s % 8 != 0 ? 2.0f : 5.0f), 0.42f * behind });
    if (isPresent (Player::piano) && lead != (int) Player::piano
        && (e > 0.62f ? among (s, 0, 3, 6, 10, 12) : e > 0.34f ? among (s, 0, 6, 12) : s == 0))
        for (const auto n : chord)
            out.add ({ K::piano, n + 12, six * (s != 0 ? 4.0f : 8.0f), 0.15f * behind });
    if (isPresent (Player::strings) && lead != (int) Player::strings && s == 0)
        for (const auto n : chord)
            out.add ({ K::pad, n + 12, six * (float) stepsPerBar, 0.09f * behind });

    if (speaking)
    {
        const auto at = position - spokenFrom;
        for (const auto& n : line.view())
            if (n.at == at)
            {
                spokenNote = n.pitch;
                out.add ({ speaker == (int) Player::bass ? K::soloBass : speaker == (int) Player::piano ? K::soloPiano : K::soloStrings,
                           n.pitch, six * (float) n.length, 0.44f });
            }
        if (at >= spokenEnd)
            speaking = false;
    }
    ++position;
    return out;
}
} // namespace aurora::jam
