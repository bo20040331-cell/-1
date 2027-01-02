// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/Harmony.h"
#include "aurora/jam/Song.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace aurora::jam
{
/** Who plays. The first two keep time, the last three can also speak up. */
enum class Player : int { drums, bass, piano, strings };
inline constexpr std::size_t numPlayers = 4;
inline constexpr int nobody = -2, you = -1;     ///< besides 0..3 in Exchange

/** How they talk to each other. */
enum class Manner : int
{
    turns,      ///< one phrase each, one after the other
    together,   ///< all at once
    mixed       ///< now this, now that: a new way every few bars
};

/** A phrase in sixteenth notes from its beginning. Fixed size: it lives on the audio thread. */
struct Phrase
{
    struct Note { int pitch = 60, at = 0, length = 2; };
    static constexpr std::size_t capacity = 24;

    std::array<Note, capacity> notes {};
    std::size_t count = 0;
    int guest = 0;                          ///< who outside AURORA said it, 1, 2, ...; 0: nobody

    void add (Note n) noexcept              { if (count < capacity) notes[count++] = n; }
    std::span<const Note> view() const noexcept { return { notes.data(), count }; }
    bool empty() const noexcept             { return count == 0; }
};

/** Something to sound now. */
struct Sound
{
    enum class Kind : int { kick, snare, hat, bass, piano, pad, soloBass, soloPiano, soloStrings, soloGuitar };
    Kind kind = Kind::kick;
    int pitch = 0;
    float seconds = 0.1f, level = 0.0f;
    int guest = 0;                          ///< Phrase::guest, when he plays it
};

/** Collects the sounds of one step. */
class SoundList
{
public:
    static constexpr std::size_t capacity = 24;
    void add (Sound s) noexcept                 { if (count < capacity) sounds[count++] = s; }
    std::span<const Sound> view() const noexcept { return { sounds.data(), count }; }
private:
    std::array<Sound, capacity> sounds {};
    std::size_t count = 0;
};

/** Four players who listen, by rules and not (yet) with a model.

    While you play they hear which notes you use, choose the chord that fits and
    stay behind you. When you pause, one of them takes your phrase, changes it and
    gives it back; another may answer him; then they leave room for you. Start
    again and they make way at once.

    With Manner::together nobody waits for his turn: phrases are longer, a second
    player joins in underneath with notes of the chord, the next one comes in
    before the last has ended, and while you play they go on, only softer.

    Audio thread only. No allocation, no locks, no clock: time comes in as seconds. */
class Players
{
public:
    explicit Players (std::uint32_t seed = 20261223) : random (seed == 0 ? 1u : seed) {}

    void setKey (Key k) noexcept                        { key = k; }
    void setPresent (Player p, bool present) noexcept;
    bool isPresent (Player p) const noexcept            { return present[(std::size_t) p]; }
    void setBpm (double) noexcept;
    double getBpm() const noexcept                      { return bpm; }
    double sixteenth() const noexcept                   { return 15.0 / bpm; }

    /** The length of the next step: in a swinging style two long ones, two short ones. */
    double stepSeconds() const noexcept                 { return sixteenth() * (startOf (position + 1) - startOf (position)); }
    /** When a step begins, in even sixteenths from the first bar. */
    double startOf (int step) const noexcept;

    /** The style, and the chords of the bars. Bars without a chord: they choose by what you play. */
    void setSong (const Song& s) noexcept               { song = s; }
    const Song& getSong() const noexcept                { return song; }
    /** The song has moved: go on from this step. What is being said ends. */
    void goTo (int step) noexcept;
    /** How hard they play while you leave it to them, 0..1. 0.5 is their own way. */
    void setMood (float) noexcept;

    void setManner (Manner) noexcept;
    Manner getManner() const noexcept                   { return manner; }
    /** What they do at the moment; with Manner::mixed it changes. */
    bool isTogether() const noexcept                    { return together; }

    void start() noexcept;
    void stop() noexcept;
    bool isRunning() const noexcept                     { return running; }

    /** You play a guitar: the one at the strings takes one too, and answers you first. */
    void setGuitar (bool g) noexcept                    { guitar = g; }

    /** What you play at this moment; call it regularly while a note of yours sounds.
        @param loudness 0..1; @param begins a new note, even if it is the same one again */
    void hear (int note, float loudness, double now, bool begins = false) noexcept;

    /** The next sixteenth note. @return what sounds on it */
    SoundList step (double now) noexcept;

    int getStep() const noexcept                        { return position; }

    /** Who is answering at the moment, or nobody. */
    int getSpeaker() const noexcept                     { return speaking ? speaker : nobody; }
    /** Mixed: who has it all to himself, or nobody. */
    int getSoloist() const noexcept                     { return soloist; }
    /** Together: who plays along with the one above, or nobody. */
    int getSecond() const noexcept                      { return seconding ? second : nobody; }
    int getSpokenNote() const noexcept                  { return speaking ? spokenNote : 0; }
    int getDegree() const noexcept                      { return degree; }
    /** What sounds underneath, as a name; none while they choose by degree. */
    std::optional<ChordOf> getChord() const noexcept    { return chordNow; }
    float getEnergy() const noexcept                    { return energy; }

    /** The last time somebody turned to somebody. count goes up with each. */
    struct Exchange { int from = nobody, to = nobody; std::uint32_t count = 0; };
    Exchange getLastExchange() const noexcept           { return exchange; }

    const Phrase& getLastPhrase() const noexcept        { return said; }

    /** The phrase of yours they last understood; count goes up with each. */
    struct Yours { Phrase phrase; std::uint32_t count = 0; int endStep = 0; };
    const Yours& getYours() const noexcept              { return yours; }

    /** A player from outside answers: his phrase sounds as it is, from the next
        beat on, as soon as you leave room (Manner::together: at once). The others
        make way and then answer him. Dropped when there is no room for four bars. */
    void hearGuest (const Phrase&) noexcept;
    bool isGuestSpeaking() const noexcept               { return speaking && guestSpeaking; }

    /** A phrase given back: same rhythm and outline, but turned over, moved or
        decorated, in the player's own range, ending on a note of the chord. */
    Phrase reply (const Phrase&, Player who) noexcept;

    static constexpr double pauseSeconds = 0.45;        ///< this quiet, and somebody answers
    static constexpr double restAfterSeconds = 45.0;    ///< nobody listens any more: they stop

private:
    struct Heard { int pitch = 60; double start = 0.0, length = 0.0; };

    int chooseChord (int bar) noexcept;
    ChordOf::Notes chordNotes() const noexcept;
    bool isInChord (int note) const noexcept;
    int fitted (int note) const noexcept;
    void playStyle (SoundList&, int s, int bar, int lead, float behind) noexcept;
    Phrase yourPhrase() const noexcept;
    void converse (double now) noexcept;
    void speak (int to, const Phrase&) noexcept;
    void joinIn() noexcept;
    void letGuestSpeak() noexcept;
    void nextSection() noexcept;
    Phrase longer (const Phrase&, const Phrase&, Player who) noexcept;
    Sound::Kind soloKindOf (int player) const noexcept;
    float chance() noexcept;
    int oneOf (int n) noexcept                          { return (int) (chance() * (float) n) % n; }

    Key key;
    std::array<bool, numPlayers> present { true, true, true, true };
    double bpm = 92.0;
    bool running = false, guitar = false;
    int position = 0;

    // Their ears.
    std::array<Heard, 24> heard {};
    std::size_t heardCount = 0;
    std::array<float, 12> weights {};
    bool singing = false;
    double lastHeard = -100.0;
    float energy = 0.5f;
    int degree = 1;
    Song song;
    std::optional<ChordOf> chordNow;
    float mood = 0.5f;

    // Their conversation.
    bool speaking = false, everSaid = false;
    int speaker = nobody, turn = 0, answers = 0, room = 0, spokenFrom = 0, spokenEnd = 0, spokenNote = 0;
    Phrase line, said;
    Manner manner = Manner::turns;
    bool together = false, seconding = false;
    int sectionEnd = 0, soloist = nobody;
    float arc = 0.5f;                                   ///< mixed: how lively this section is
    int second = nobody, secondFrom = 0, secondEnd = 0;
    Phrase secondLine;
    Exchange exchange;
    Yours yours;
    Phrase guestLine;
    bool guestWaiting = false, guestSpeaking = false, yoursTold = true;
    int guestSince = 0;

    std::uint32_t random;
};
} // namespace aurora::jam
