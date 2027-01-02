// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/Players.h"
#include "aurora/jam/Synth.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace aurora::jam
{
/** What the light instrument tells the tape, in the order it happened. */
struct TapeEvent
{
    enum class Kind : int
    {
        sound,      ///< a player plays
        handOn,     ///< a hand begins a note
        handOff,    ///< and ends it; sound.level is how loud it got
        silence     ///< the players were told to stop: what they hold ends here
    };
    Kind kind = Kind::sound;
    Sound sound;                            ///< of a hand: pitch and level only
    int hand = 0;
    static constexpr int guitarHand = 2;    ///< after the real hands: the guitar that is plugged in
    VoiceKind voice = VoiceKind::human;
    double time = 0.0;                      ///< seconds on the instrument's own clock
    int step = -1;                          ///< sixteenth notes since the players began; -1: no beat
    double bpm = 0.0;
    double intoBar = 0.0;                   ///< seconds since the bar began
};

/** From the audio thread to the tape. One writer, one reader; fixed size, no
    locks, no allocation. When it is full the newest events are dropped and counted. */
class TapeFeed
{
public:
    static constexpr std::size_t capacity = 4096;   ///< about two minutes, if nobody reads

    void push (const TapeEvent& e) noexcept
    {
        const auto w = write.load (std::memory_order_relaxed), next = (w + 1) % capacity;
        if (next == read.load (std::memory_order_acquire))
        {
            dropped.fetch_add (1, std::memory_order_relaxed);
            return;
        }
        events[w] = e;
        write.store (next, std::memory_order_release);
    }
    std::optional<TapeEvent> pop() noexcept
    {
        const auto r = read.load (std::memory_order_relaxed);
        if (r == write.load (std::memory_order_acquire))
            return std::nullopt;
        const auto e = events[r];
        read.store ((r + 1) % capacity, std::memory_order_release);
        return e;
    }
    std::uint32_t getDropped() const noexcept   { return dropped.load (std::memory_order_relaxed); }

private:
    std::array<TapeEvent, capacity> events {};
    std::atomic<std::size_t> write { 0 }, read { 0 };
    std::atomic<std::uint32_t> dropped { 0 };
};

/** One player's notes, ready for a track of his own. */
struct TakePart
{
    static constexpr int yourGuitar = numVoiceKinds, guitarist = (int) numPlayers;
    enum class Who : int { yourHand, player, guest };
    struct Note { int pitch = 60; double start = 0.0, length = 0.1; int velocity = 100; };   ///< seconds from the take's beginning

    Who who = Who::yourHand;
    int index = 0;                          ///< the VoiceKind, the Player, yourGuitar, guitarist, or the guest's number (Phrase::guest)
    std::vector<Note> notes;                ///< by start, then pitch; no two with the same pitch overlap
};

struct Take
{
    std::vector<TakePart> parts;            ///< you first, then the players, then the guests; none is empty
    double seconds = 0.0;
    double bpm = 0.0;                       ///< of the players; 0: they did not play, there is no beat
    bool empty() const noexcept             { return parts.empty(); }
};

/** Remembers what is played in the improvisation studio, note by note, so that it
    can go into tracks: what is recorded, and also what was played just before
    anybody thought of recording. Notes only, no sound; in memory only.
    Message thread. */
class JamTape
{
public:
    static constexpr double rememberedSeconds = 300.0;   ///< of what nobody recorded
    static constexpr double newStretchSeconds = 20.0;    ///< silent this long: what comes next is something new
    static constexpr double longestSeconds = 3600.0;     ///< a recording takes no more after that

    /** Takes in what happened since the last call. Call it often. */
    void collect (TapeFeed&);
    /** The studio was closed or opened: what is played next is something new. */
    void beginNewStretch() noexcept         { newStretch = true; }

    void start (double now);
    bool isRecording() const noexcept       { return recording; }
    double getRecordedSeconds (double now) const noexcept { return recording ? now - startedAt : 0.0; }
    /** Ends the recording and gives what was played since start(). Kept until taken(). */
    Take stop (double now);
    /** The recording ends without going anywhere: it stays as what was just played. */
    void leave() noexcept                   { recording = false; }

    /** Whether there is something that was played and not taken yet. */
    bool hasJustPlayed() const noexcept     { return ! recording && somethingPlayed; }
    /** What was just played, without having pressed record. */
    Take getJustPlayed (double now) const;
    /** It is in the project now: forget it. */
    void taken()                            { forget(); }

private:
    Take make (double from, double to) const;
    void forget();

    std::deque<TapeEvent> events;
    bool recording = false, somethingPlayed = false, newStretch = false;
    double startedAt = 0.0, lastPlayed = -1.0;
};
} // namespace aurora::jam
