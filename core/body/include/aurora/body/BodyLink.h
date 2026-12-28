// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>
#include <string>

namespace aurora::body
{
enum class Type : std::uint16_t { hello = 1, microphone = 2, transport = 3, note = 4, cancelFuture = 5,
    voice = 6, state = 7, userSpeaking = 8, heartbeat = 9, beat = 10 };
/** 2: microphone blocks say where they are in the stream, and brains can report beats. */
inline constexpr std::uint16_t protocolVersion = 2;
enum class AiState : std::uint8_t { resting, listening, thinking, speaking, playing };
struct Header { Type type {}; std::uint32_t length = 0; std::uint64_t timestamp = 0; };
struct Frame { Header header; std::vector<std::byte> payload; };
struct ScheduledNote;
struct Hello { std::uint16_t minimumVersion = protocolVersion, maximumVersion = protocolVersion; std::string token; };
/** `position` counts the samples of the stream up to the first one here. It keeps
    counting when blocks are lost, so a brain sees the gap. */
struct Microphone { std::uint32_t sampleRate = 48000; std::vector<float> samples; std::uint64_t position = 0; };
struct Transport { double beat = 0, bpm = 120; bool playing = false; };
struct CancelFuture {};
struct Voice { std::uint32_t sampleRate = 48000; std::vector<float> samples; };
struct State { AiState value = AiState::resting; };
struct UserSpeaking { bool speaking = false; };
struct Heartbeat { std::uint64_t sequence = 0; };
struct VersionReply { std::uint16_t selectedVersion = protocolVersion; };
/** A beat the brain heard, or expects. The body drums to these (BeatSource.h). */
struct Beat
{
    std::uint64_t sequence = 0;      ///< goes up with every beat
    std::uint64_t inputSample = 0;   ///< where in the microphone stream the beat is; may lie ahead
    double bpm = 120.0;
    float confidence = 0.0f;         ///< 0 to 1
    std::uint8_t beatInBar = 1;      ///< 1 is the first beat of the bar
    std::uint8_t beatsPerBar = 4;
};
inline constexpr std::uint32_t maxPayloadBytes = 1u << 20;
std::vector<std::byte> encode(const Frame&);
bool decode(std::span<const std::byte>, Frame&) noexcept;
std::vector<std::byte> encodePayload(const Hello&);
std::vector<std::byte> encodePayload(const Microphone&);
std::vector<std::byte> encodePayload(const Transport&);
std::vector<std::byte> encodePayload(const ScheduledNote&);
std::vector<std::byte> encodePayload(const CancelFuture&);
std::vector<std::byte> encodePayload(const Voice&);
std::vector<std::byte> encodePayload(const State&);
std::vector<std::byte> encodePayload(const UserSpeaking&);
std::vector<std::byte> encodePayload(const Heartbeat&);
std::vector<std::byte> encodePayload(const VersionReply&);
std::vector<std::byte> encodePayload(const Beat&);
bool decodePayload(std::span<const std::byte>, Hello&) noexcept;
bool decodePayload(std::span<const std::byte>, Microphone&) noexcept;
bool decodePayload(std::span<const std::byte>, Transport&) noexcept;
bool decodePayload(std::span<const std::byte>, ScheduledNote&) noexcept;
bool decodePayload(std::span<const std::byte>, CancelFuture&) noexcept;
bool decodePayload(std::span<const std::byte>, Voice&) noexcept;
bool decodePayload(std::span<const std::byte>, State&) noexcept;
bool decodePayload(std::span<const std::byte>, UserSpeaking&) noexcept;
bool decodePayload(std::span<const std::byte>, Heartbeat&) noexcept;
bool decodePayload(std::span<const std::byte>, VersionReply&) noexcept;
/** Checks only the size: isUsable() (BeatSource.h) judges the numbers. */
bool decodePayload(std::span<const std::byte>, Beat&) noexcept;

template <typename T, std::size_t Capacity>
class SpscFifo
{
    static_assert(Capacity > 1);
public:
    bool push(const T& value) noexcept
    {
        const auto w = write.load(std::memory_order_relaxed), next = (w + 1) % Capacity;
        if (next == read.load(std::memory_order_acquire)) { dropped.fetch_add(1, std::memory_order_relaxed); return false; }
        data[w] = value; write.store(next, std::memory_order_release); return true;
    }
    template <typename Writer>
    bool tryWrite(Writer&& writer) noexcept
    {
        const auto w = write.load(std::memory_order_relaxed), next = (w + 1) % Capacity;
        if (next == read.load(std::memory_order_acquire)) { dropped.fetch_add(1, std::memory_order_relaxed); return false; }
        writer(data[w]); write.store(next, std::memory_order_release); return true;
    }
    bool pop(T& value) noexcept
    {
        const auto r = read.load(std::memory_order_relaxed);
        if (r == write.load(std::memory_order_acquire)) return false;
        value = data[r]; read.store((r + 1) % Capacity, std::memory_order_release); return true;
    }
    void clear() noexcept { T value {}; while (pop(value)) {} }
    std::uint64_t droppedCount() const noexcept { return dropped.load(std::memory_order_relaxed); }
private:
    std::array<T, Capacity> data {};
    std::atomic<std::size_t> read { 0 }, write { 0 };
    std::atomic<std::uint64_t> dropped { 0 };
};

struct ScheduledNote { std::uint8_t track = 0, pitch = 60, velocity = 100; double beat = 0, length = 1; };

/** Notes waiting for their beat. schedule(), cancelFuture() and disconnected()
    belong to one producer thread (the connection), the rest to the audio thread. */
class NoteScheduler
{
public:
    static constexpr std::size_t capacity = 256;
    bool schedule (const ScheduledNote&) noexcept;
    /** Forgets the notes scheduled so far; notes scheduled after this call stay. */
    void cancelFuture() noexcept;
    /** Like cancelFuture, and asks for the sounding notes to fade out. */
    void disconnected() noexcept;

    /** Audio thread: the playhead jumped, stopped or changed speed. */
    void transportChanged() noexcept;
    /** Audio thread: moves what was scheduled into the waiting list. Once per block. */
    void collect() noexcept;
    /** Audio thread: takes the earliest note at or before this beat. */
    bool popDue (double beat, ScheduledNote&) noexcept;
    /** Audio thread: forgets notes whose time was before this beat. */
    void dropLate (double oldestBeat) noexcept;
    /** Audio thread: true once after disconnected(). */
    bool takeFadeRequest() noexcept { return fadeRequested.exchange (false, std::memory_order_acq_rel); }

    void noteDropped() noexcept { dropped.fetch_add (1, std::memory_order_relaxed); }
    std::uint64_t droppedCount() const noexcept { return dropped.load (std::memory_order_relaxed) + events.droppedCount(); }

private:
    // Cancelling travels in the queue, in order with the notes, so a brain can
    // cancel and send its new notes at once without losing the new ones.
    struct Event { bool cancel = false; ScheduledNote note; };
    SpscFifo<Event, capacity> events;
    std::atomic<bool> cancelRequested { false }, fadeRequested { false };
    std::array<ScheduledNote, capacity> pending {};
    std::size_t pendingCount = 0;
    std::array<ScheduledNote, 32> played {};   ///< the latest ones, to know a repeated note
    std::size_t playedCount = 0;
    std::atomic<std::uint64_t> dropped { 0 };
};

/** The playhead as the audio thread sees it. The message thread publishes the
    real position now and then (about 30 times a second); in between, the audio
    thread counts samples. Small differences are smoothed out, a jump is taken
    over at once. */
class BeatClock
{
public:
    struct Position { double beat = 0.0, bpm = 120.0; bool playing = false; };

    /** One publishing thread. Never blocks. */
    void publish (double beat, double bpm, bool playing) noexcept;

    /** Audio thread: the position of the first sample of a block of this length. */
    Position advance (std::size_t numSamples, double sampleRate) noexcept;

private:
    // A sequence lock whose fields are atomics: the audio thread never waits, it
    // keeps counting when it meets a half-written position.
    std::atomic<std::uint32_t> sequence { 0 };
    std::atomic<double> publishedBeat { 0.0 }, publishedBpm { 120.0 };
    std::atomic<bool> publishedPlaying { false };

    std::uint32_t seen = 0;
    Position now;
    double correction = 0.0;
};

/** Fixed-storage audio boundary. The callback only copies samples, updates atomics,
    and renders the private audition oscillator; socket work belongs to its consumer. */
class AudioBridge
{
public:
    static constexpr std::size_t blockCapacity = 64;
    static constexpr std::size_t maxBlockSamples = 2048;
    struct AudioBlock { std::uint64_t position = 0; std::uint32_t count = 0; std::array<float, maxBlockSamples> samples {}; };

    /** Audio thread. Longer buffers must be handed over in parts of maxBlockSamples. */
    bool pushMicrophone (const float*, std::size_t, std::uint64_t streamPosition = 0) noexcept;
    bool popMicrophone (AudioBlock& b) noexcept { return microphone.pop (b); }
    float inputRms() const noexcept { return inRms.load (std::memory_order_relaxed); }
    float outputRms() const noexcept { return outRms.load (std::memory_order_relaxed); }

    /** Audio thread. Replaces the contents of `mono`. */
    void renderPreview (float* mono, std::size_t count, double sampleRate, double startBeat,
                        double bpm, bool playing) noexcept;

    // The connection thread.
    void schedule (const ScheduledNote& n) noexcept { scheduler.schedule (n); }
    void cancelFuture() noexcept { scheduler.cancelFuture(); }
    void disconnected() noexcept { scheduler.disconnected(); }

    std::uint64_t scheduledDroppedCount() const noexcept { return scheduler.droppedCount(); }

private:
    struct Tone { int pitch = -1; float velocity = 0.0f; double phase = 0.0; std::uint64_t start = 0, off = 0, end = 0; };
    void releaseAll (double sampleRate, double seconds) noexcept;

    SpscFifo<AudioBlock, blockCapacity> microphone;
    NoteScheduler scheduler;
    std::atomic<float> inRms { 0.0f }, outRms { 0.0f };
    std::array<Tone, 16> tones {};
    std::uint64_t renderSample = 0;
    bool wasPlaying = false;
    double lastBpm = 0.0, expectedBeat = 0.0;
};
} // namespace aurora::body
