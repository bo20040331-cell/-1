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
    voice = 6, state = 7, userSpeaking = 8, heartbeat = 9 };
enum class AiState : std::uint8_t { resting, listening, thinking, speaking, playing };
struct Header { Type type {}; std::uint32_t length = 0; std::uint64_t timestamp = 0; };
struct Frame { Header header; std::vector<std::byte> payload; };
struct ScheduledNote;
struct Hello { std::uint16_t minimumVersion = 1, maximumVersion = 1; std::string token; };
struct Microphone { std::uint32_t sampleRate = 48000; std::vector<float> samples; };
struct Transport { double beat = 0, bpm = 120; bool playing = false; };
struct CancelFuture {};
struct Voice { std::uint32_t sampleRate = 48000; std::vector<float> samples; };
struct State { AiState value = AiState::resting; };
struct UserSpeaking { bool speaking = false; };
struct Heartbeat { std::uint64_t sequence = 0; };
struct VersionReply { std::uint16_t selectedVersion = 1; };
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
class NoteScheduler
{
public:
    static constexpr std::size_t capacity = 256;
    bool schedule(const ScheduledNote&) noexcept;
    void cancelFuture() noexcept;
    void transportChanged() noexcept;
    void disconnected() noexcept;
    bool popDue(double beat, ScheduledNote&) noexcept;
    std::uint64_t pendingDroppedCount() const noexcept { return pendingDropped.load(std::memory_order_relaxed); }
    std::uint64_t fifoDroppedCount() const noexcept { return notes.droppedCount(); }
    void notePendingDrop() noexcept { pendingDropped.fetch_add(1, std::memory_order_relaxed); }
    bool voiceShouldFade() const noexcept { return fadeVoice.load(std::memory_order_acquire); }
    void voiceStarted() noexcept { fadeVoice.store(false, std::memory_order_release); }
private:
    SpscFifo<ScheduledNote, capacity> notes;
    std::atomic<bool> fadeVoice { false };
    std::array<ScheduledNote, capacity> pending {};
    std::size_t pendingCount = 0;
    std::atomic<bool> clearRequested { false };
    std::atomic<std::uint64_t> pendingDropped { 0 };
};

/** Fixed-storage audio boundary. The callback only copies samples, updates atomics,
    and renders the private audition oscillator; socket work belongs to its consumer. */
class AudioBridge
{
public:
    static constexpr std::size_t blockCapacity = 64;
    static constexpr std::size_t maxBlockSamples = 2048;
    struct AudioBlock { std::uint32_t count = 0; std::array<float, maxBlockSamples> samples {}; };
    bool pushMicrophone (const float*, std::size_t) noexcept;
    bool popMicrophone (AudioBlock& b) noexcept { return microphone.pop (b); }
    float inputRms() const noexcept { return inRms.load (std::memory_order_relaxed); }
    float outputRms() const noexcept { return outRms.load (std::memory_order_relaxed); }
    std::uint64_t scheduledDroppedCount() const noexcept { return scheduler.pendingDroppedCount() + scheduler.fifoDroppedCount(); }
    void renderPreview (float* mono, std::size_t count, double sampleRate, double startBeat,
                        double bpm, bool playing) noexcept;
    void schedule (const ScheduledNote& n) noexcept { scheduler.schedule (n); }
    void transportChanged() noexcept { scheduler.transportChanged(); }
    void disconnected() noexcept { scheduler.disconnected(); }
private:
    SpscFifo<AudioBlock, blockCapacity> microphone;
    NoteScheduler scheduler;
    std::atomic<float> inRms { 0.0f }, outRms { 0.0f };
    std::atomic<int> fadeRemaining { 0 };
    int fadeTotal = 0;
    std::uint64_t renderSample = 0;
    double phase = 0.0;
    bool fadingOut = false;
    bool haveTransport = false;
    double lastBpm = 0.0, expectedBeat = 0.0;
    int activePitch = -1;
    std::uint64_t noteOffSample = 0;
    struct Voice { int pitch = -1; float velocity = 0.0f; double phase = 0.0; std::uint64_t start = 0, off = 0; };
    std::array<Voice, 16> voices {};
    int transitionFadeRemaining = 0;
};
} // namespace aurora::body
