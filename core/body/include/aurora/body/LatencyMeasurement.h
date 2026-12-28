// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cstdint>

namespace aurora::body
{

/** Allocation-free sample counter used by the settings window's audio probe. */
class LatencyMeasurement
{
public:
    void arm() noexcept { state = State::waitingForOutput; samples = 0; result = 0; pulseSamplesRemaining = 47; }
    void cancel() noexcept { state = State::idle; }

    /** Called once per sample by the device callback. Returns true for the pulse sample. */
    bool process (float input, float threshold = 0.08f) noexcept
    {
        if (state == State::waitingForOutput)
        {
            state = State::waitingForReturn;
            return true;
        }
        if (state != State::waitingForReturn)
            return false;

        ++samples;
        if (pulseSamplesRemaining > 0)
        {
            --pulseSamplesRemaining;
            return true;
        }
        if (input >= threshold || input <= -threshold)
        {
            result = samples;
            state = State::complete;
        }
        return false;
    }

    bool completed() const noexcept { return state == State::complete; }
    std::uint64_t roundTripSamples() const noexcept { return result; }
    bool pending() const noexcept { return state == State::waitingForOutput || state == State::waitingForReturn; }

private:
    enum class State { idle, waitingForOutput, waitingForReturn, complete };
    State state = State::idle;
    std::uint64_t samples = 0, result = 0;
    unsigned pulseSamplesRemaining = 47;
};

} // namespace aurora::body
