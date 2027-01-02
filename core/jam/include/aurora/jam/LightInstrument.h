// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/analysis/Listen.h"
#include "aurora/jam/GuestLink.h"
#include "aurora/jam/GuitarEar.h"
#include "aurora/jam/JamTape.h"
#include "aurora/jam/MidiTap.h"
#include "aurora/jam/Players.h"
#include "aurora/jam/Synth.h"
#include "aurora/jam/TempoEar.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace aurora::jam
{
/** Turns the height of a hand into a note. A slow hand is drawn to the notes of
    the key, a quick one slides freely. One per hand; not thread-safe. */
class PitchGuide
{
public:
    struct Result { float pitch = 60.0f; int note = 60; };

    void reset() noexcept { *this = {}; }
    /** @param height 0 lowest .. 1 highest; @param time seconds, rising */
    Result update (float height, double time, Key, VoiceKind) noexcept;

private:
    bool started = false;
    float wanted = 0.0f, speed = 0.0f;
    int note = 60;
    double last = 0.0;
};

/** The light instrument: two hands sing, four players listen and answer.

    The message thread says what the hands do and reads what to show; render()
    runs on the audio thread, without locks or allocation. */
class LightInstrument
{
public:
    static constexpr std::size_t numHands = 2;

    // Message thread (any single thread).
    void setOpen (bool) noexcept;                       ///< closed: silent, and nothing listens
    bool isOpen() const noexcept                        { return open.load (std::memory_order_relaxed); }
    void setKey (Key) noexcept;
    Key getKey() const noexcept;
    void setVoice (VoiceKind k) noexcept                { voice.store ((int) k, std::memory_order_relaxed); }
    VoiceKind getVoice() const noexcept                 { return (VoiceKind) voice.load (std::memory_order_relaxed); }
    /** Loudness 0 is silence. */
    void sing (std::size_t hand, PitchGuide::Result, float bright, float loud) noexcept;
    void setPlayer (Player p, bool plays) noexcept      { players[(std::size_t) p].store (plays, std::memory_order_relaxed); }
    bool getPlayer (Player p) const noexcept            { return players[(std::size_t) p].load (std::memory_order_relaxed); }
    /** The accompaniment's style. Without chords of the user's it brings its own. */
    void setStyle (Style);
    Style getStyle() const noexcept                     { return song.style; }
    /** One chord a bar, by name or degree; empty: the style's own, or by what you play.
        @return why not, or empty */
    std::string setChords (const std::string& text);
    /** The chords that are asked for; not those of a project that plays along. */
    const Song& getSong() const noexcept                { return song; }
    void setBpm (double b) noexcept                     { bpm.store (b, std::memory_order_relaxed); }
    double getBpm() const noexcept                      { return bpm.load (std::memory_order_relaxed); }

    /** A project that plays along: the players keep to its bars, and to its chords where it has some.
        @param beat where it is now; @param chords of its bars, counted from its beginning */
    void follow (double beat, const Song& chords);
    void stopFollowing();
    bool isFollowing() const noexcept                   { return following; }

    /** How hard they play while you leave it to them, 0..1. 0.5 is their own way. */
    void setMood (float m) noexcept                     { mood.store (m, std::memory_order_relaxed); }
    void setManner (Manner m) noexcept                  { manner.store ((int) m, std::memory_order_relaxed); }
    Manner getManner() const noexcept                   { return (Manner) manner.load (std::memory_order_relaxed); }
    /** The players begin by themselves when you do. After stopBand() they wait until startBand(). */
    void startBand() noexcept                           { bandWish.store (1, std::memory_order_release); }
    void stopBand() noexcept                            { bandWish.store (-1, std::memory_order_release); }
    /** Takes stopBand() back without starting them: they come in when you play. */
    void letBandJoin() noexcept                         { bandWish.store (2, std::memory_order_release); }

    /** The players listen to what comes in at hearInput(), too: a guitar, one note at a time.
        Off until somebody asks for it. It is never sent to the speakers. */
    void setGuitarEar (bool on) noexcept                
    {
        if (on && ! hasGuitarEar())
        {
            guitarPeak.store (0.0f, std::memory_order_relaxed);
            guitarNotes.store (0, std::memory_order_relaxed);
        }
        guitarOn.store (on, std::memory_order_relaxed);
    }
    /** Since it was turned on: the loudest sample that came in, and how many notes were told. */
    float getGuitarPeak() const noexcept                { return guitarPeak.load (std::memory_order_relaxed); }
    std::uint32_t getGuitarNotes() const noexcept       { return guitarNotes.load (std::memory_order_relaxed); }
    bool hasGuitarEar() const noexcept                  { return guitarOn.load (std::memory_order_relaxed); }
    /** The players take their tempo from your guitar: they listen for a few strokes, come in on
        your beat, and follow when you get faster or slower. Not while a project plays along. */
    void setTempoFromYou (bool on) noexcept             { tempoFromYou.store (on, std::memory_order_relaxed); }
    bool hasTempoFromYou() const noexcept               { return tempoFromYou.load (std::memory_order_relaxed); }
    /** How long a sound takes out of the speakers and back in through the input, in seconds
        (the device's output and input latency with its buffers): without it they drag a little. */
    void setRoundTrip (double s) noexcept               { roundTrip.store (s >= 0.0 && s < 0.5 ? s : 0.0, std::memory_order_relaxed); }
    /** The key your guitar is in, when it turns out to be another one than before: give it to setKey(). */
    std::optional<Key> takeHeardKey() noexcept;

    /** What is going on, for the screen. */
    struct Shown
    {
        bool playing = false;
        int step = 0;                                   ///< sixteenth notes since they began
        int speaker = nobody, spokenNote = 0;
        int heardNote = -1;                             ///< what your guitar plays now, MIDI, or -1
        double bpm = 0.0;                               ///< what the players play at; yours, when they follow you
        float inputLevel = 0.0f;                        ///< of what comes in there, 0..1
        std::optional<ChordOf> chord;                   ///< under this bar, when it is known
        bool guest = false;                             ///< the speaker is the player from outside
        Players::Exchange exchange;
        float loudness = 0.0f;                          ///< of what is heard, 0..1
    };
    Shown getShown() const noexcept;

    /** The player from outside AURORA, once the user invites one. */
    GuestLink& getGuest() noexcept                      { return guest; }
    const GuestLink& getGuest() const noexcept         { return guest; }

    /** Everything that is played, note by note, for a JamTape. */
    TapeFeed& getTapeFeed() noexcept                    { return tapeFeed; }
    /** The clock of the tape's events, in seconds. It stands still while the instrument is closed. */
    double getClock() const noexcept                    { return shownClock.load (std::memory_order_acquire); }

    /** What the hands alone sounded like lately, without the players and the echo. In memory
        only: for a brain on this computer that can hear. Silent stretches of up to
        `pauseSeconds` belong to what is being played. */
    const analysis::OutputHistory& getYourSound() const noexcept { return yourSound; }
    static constexpr double pauseSeconds = 5.0;

    /** Sends the players' sounds out as MIDI too (see MidiTap). Set before the
        audio starts or while it runs; nullptr stops it. The tap must outlive its use. */
    void setMidiTap (MidiTap* t) noexcept               { tap.store (t, std::memory_order_release); }

    /** Allocates: before the audio starts, never on the audio thread. */
    void prepare (double sampleRate);

    /** Audio thread, once before each render() and with as many samples, at most 2048: your
        guitar. Does nothing while the instrument or setGuitarEar() is off; not called: silence. */
    void hearInput (const float* mono, std::size_t count) noexcept;

    /** Audio thread: adds the instrument to `mono`. Untouched while closed and faded out. */
    void render (float* mono, std::size_t count) noexcept;

private:
    static constexpr std::size_t blockSize = 128;
    void renderBlock (float*, std::size_t) noexcept;
    void keepTime() noexcept;
    void beginBand() noexcept;
    void beginWithYou() noexcept;
    void followYou() noexcept;
    bool isLed() const noexcept;
    void endGuitarNote (double when) noexcept;
    void sendSong();
    void tellTape (std::size_t hand, float loud, int note, VoiceKind) noexcept;

    struct Hand { std::atomic<float> pitch { 60.0f }, bright { 0.5f }, loud { 0.0f }; std::atomic<int> note { 60 }; };
    std::array<Hand, numHands> hands;
    std::array<std::atomic<bool>, numPlayers> players { true, true, true, true };
    std::atomic<bool> open { false };
    std::atomic<int> manner { (int) Manner::mixed };
    std::atomic<int> tonic { 0 }, voice { 0 }, bandWish { 0 };
    std::atomic<bool> minor { false }, guitarOn { false }, tempoFromYou { false };
    std::atomic<double> roundTrip { 0.0 }, shownBpm { 92.0 };
    std::atomic<double> bpm { 92.0 };
    // The message thread's copy, and the way to the audio thread.
    Song song, projectSong;
    std::string chordText;
    bool following = false;
    Latest<Song> songFeed;
    struct Clock { bool runs = false; double beat = 0.0, at = 0.0; };
    Latest<Clock> clockFeed;
    std::atomic<int> shownChord { -1 };
    std::atomic<float> mood { 0.5f };
    GuestLink guest;
    TapeFeed tapeFeed;
    std::atomic<double> shownClock { 0.0 };
    analysis::OutputHistory yourSound { true, pauseSeconds + 1.0 };
    std::atomic<MidiTap*> tap { nullptr };

    std::atomic<bool> shownPlaying { false }, shownGuest { false };
    std::atomic<int> shownStep { 0 }, shownSpeaker { nobody }, shownNote { 0 };
    std::atomic<std::uint64_t> shownExchange { 0 };     ///< count, from and to together, so that they belong together
    std::atomic<float> shownLoudness { 0.0f };
    std::atomic<float> shownInput { 0.0f }, guitarPeak { 0.0f };
    std::atomic<std::uint32_t> guitarNotes { 0 };
    std::atomic<int> shownHeard { -1 }, heardKey { -1 };

    // Audio thread.
    Clock projectClock;
    Song newSong;
    double sampleRate = 48000.0, seconds = 0.0, untilStep = 0.0;
    float gate = 0.0f, loudness = 0.0f;
    bool waitForStart = false;
    std::uint32_t yoursTold = 0;
    struct Held { int note = -1; VoiceKind voice = VoiceKind::human; float loudest = 0.0f; };
    Held guitarHeld;
    static constexpr int guitarHand = TapeEvent::guitarHand;
    static_assert (guitarHand == (int) numHands);
    std::array<Held, numHands> held;                    ///< the notes the tape was told of
    Players band;
    GuitarEar guitarEar;
    KeyEar keyEar;
    TempoEar tempoEar;
    double askedBpm = 92.0, yourBpm = 0.0;              ///< 0: nobody has led yet
    double beatAt = 0.0, owed = 0.0;                    ///< their last beat; how much later they should be
    bool struckNew = false;
    std::optional<Key> keyTold;
    bool listening = false;
    double lastGuitar = 0.0, lastLoud = -100.0;
    std::array<float, 2048> input {};
    std::size_t inputCount = 0, inputAt = 0;
    PlayerSounds sounds;
    std::array<SingingVoice, numHands> voices;
    Echo echo;
    std::array<float, blockSize> mine {}, theirs {}, yours {};
};
} // namespace aurora::jam
