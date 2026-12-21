// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>

namespace aurora::engine
{

/** Fixed-capacity SPSC queue for audio-block extrema. push() is intended for
    one audio producer; pop() for one message-thread consumer. Full queues drop. */
template <std::size_t Capacity = 256>
class RecordingPeakQueue
{
    static_assert (Capacity > 1);
public:
    struct Peak { float minimum = 0.0f, maximum = 0.0f; };

    bool push (const float* samples, int count) noexcept
    {
        if (samples == nullptr || count <= 0) return false;
        float lo = samples[0], hi = samples[0];
        for (int i = 1; i < count; ++i) { lo = samples[i] < lo ? samples[i] : lo; hi = samples[i] > hi ? samples[i] : hi; }
        const auto w = write.load (std::memory_order_relaxed);
        const auto next = (w + 1) % Capacity;
        if (next == read.load (std::memory_order_acquire)) return false;
        slots[w] = { lo, hi };
        write.store (next, std::memory_order_release);
        return true;
    }

    bool pop (Peak& peak) noexcept
    {
        const auto r = read.load (std::memory_order_relaxed);
        if (r == write.load (std::memory_order_acquire)) return false;
        peak = slots[r];
        read.store ((r + 1) % Capacity, std::memory_order_release);
        return true;
    }

private:
    std::array<Peak, Capacity> slots {};
    std::atomic<std::size_t> write { 0 }, read { 0 };
};

} // namespace aurora::engine
