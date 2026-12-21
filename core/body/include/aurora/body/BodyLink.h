// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace aurora::body
{
enum class Type : std::uint16_t { hello = 1, microphone = 2, transport = 3, note = 4, cancelFuture = 5,
    voice = 6, state = 7, userSpeaking = 8, heartbeat = 9 };
enum class AiState : std::uint8_t { resting, listening, thinking, speaking, playing };
struct Header { Type type {}; std::uint32_t length = 0; std::uint64_t timestamp = 0; };
struct Frame { Header header; std::vector<std::byte> payload; };
inline constexpr std::uint32_t maxPayloadBytes = 1u << 20;
std::vector<std::byte> encode(const Frame&);
bool decode(std::span<const std::byte>, Frame&) noexcept;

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
    bool voiceShouldFade() const noexcept { return fadeVoice.load(std::memory_order_acquire); }
    void voiceStarted() noexcept { fadeVoice.store(false, std::memory_order_release); }
private:
    SpscFifo<ScheduledNote, capacity> notes;
    std::atomic<bool> fadeVoice { false };
};
} // namespace aurora::body
