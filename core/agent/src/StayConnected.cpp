// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/StayConnected.h"

#include <algorithm>
#include <array>

namespace aurora::agent
{

namespace
{
    constexpr double settledSeconds = 60.0;     ///< here this long: earlier failures are forgotten
    constexpr double returnSeconds = 15.0;      ///< one started by hand gets this long to come back by itself
}

double StayConnected::pauseAfter (int failures) noexcept
{
    constexpr std::array<double, 5> pauses { 2.0, 5.0, 15.0, 30.0, 60.0 };
    return failures <= 0 ? 0.0
         : failures <= static_cast<int> (pauses.size()) ? pauses[static_cast<std::size_t> (failures - 1)]
                                                        : 300.0;   // never gives up, but does not load a big model all the time
}

bool StayConnected::update (double now, bool isHere, bool isRunning)
{
    if (isHere)
    {
        if (state != State::here)
            hereSince = now;
        else if (now - hereSince >= settledSeconds)
            failures = 0;
        state = State::here;
        ownProgram = isRunning;
        return false;
    }

    if (state == State::off)
    {
        failures = 0;
        awaySince = nextStart = now;
        started = isRunning;
    }
    else if (state == State::here)
    {
        awaySince = now;
        // Ours has ended: nobody else will bring it back. One started by hand may return.
        started = isRunning || ownProgram;
        nextStart = now + (started ? 0.0 : returnSeconds);
    }

    bool start = false;
    if (isRunning)
    {
        started = true;
        if (now - awaySince >= patience)
        {
            ++failures;   // it runs and does not come: it hangs
            start = true;
        }
    }
    else
    {
        if (started)
        {
            started = false;
            ++failures;
            nextStart = now + pauseAfter (failures);
        }
        start = now >= nextStart;
    }

    if (start)
    {
        started = true;
        awaySince = now;
    }
    state = failures >= failuresToTell ? State::failing : State::connecting;
    return start;
}

void StayConnected::switchOff() noexcept { state = State::off; }

void StayConnected::connectNow (double now) noexcept
{
    if (state == State::here || state == State::off)
        return;
    failures = 0;
    nextStart = now;
    started = false;
    if (now - awaySince >= patience * 0.5)
        awaySince = now - patience;   // it had time enough
    state = State::connecting;
}

std::string describeBand (const std::vector<BandState>& band)
{
    const auto part = [&band] (StayConnected::State wanted, const char* title)
    {
        std::string text;
        for (const auto& b : band)
            if (b.state == wanted)
                text += (text.empty() ? std::string (title) : std::string ("、")) + b.name
                      + (b.reason.empty() || wanted == StayConnected::State::here ? std::string() : "（" + b.reason + "）");
        return text;
    };

    if (! band.empty() && std::all_of (band.begin(), band.end(), [] (const auto& b) { return b.state == StayConnected::State::here; }))
        return part (StayConnected::State::here, "都接上了：");

    std::string line;
    for (const auto& p : { part (StayConnected::State::here, "已接上："), part (StayConnected::State::connecting, "正在连："),
                           part (StayConnected::State::failing, "连不上："), part (StayConnected::State::off, "没有连：") })
        if (! p.empty())
            line += (line.empty() ? "" : "　") + p;
    return line;
}

} // namespace aurora::agent
