// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <string>
#include <vector>

/** Keeps one player connected without the user: when to start it, when to give
    it time, when to start it again. Plain C++ with the time passed in; the
    desktop app starts the programs (BandCaller). */
namespace aurora::agent
{

class StayConnected
{
public:
    enum class State
    {
        off,          ///< not meant to be here now (the AI connections are off)
        connecting,   ///< started, or about to be; it has not failed often
        here,
        failing       ///< did not work several times; it is still tried, but the user should know
    };

    /** @param patienceSeconds how long a running program may take to connect */
    explicit StayConnected (double patienceSeconds) : patience (patienceSeconds) {}

    /** Call about once a second.
        @returns true: start its program now (ending an old one that hangs) */
    bool update (double now, bool isHere, bool isRunning);

    /** Not meant to be here now. The next update() begins afresh. */
    void switchOff() noexcept;

    /** The user wants it now. The next update() starts it, unless it is here
        or was started only a moment ago. */
    void connectNow (double now) noexcept;

    State getState() const noexcept { return state; }

    /** How often in a row a program may fail before the user is told. */
    static constexpr int failuresToTell = 3;

private:
    static double pauseAfter (int failures) noexcept;

    double patience;
    State state = State::off;
    int failures = 0;
    double awaySince = 0.0, hereSince = 0.0, nextStart = 0.0;
    bool ownProgram = false;   ///< it was here with the program that AURORA started
    bool started = false;   ///< its program was started and its end not yet noticed
};

/** One line for the user: who is connected, who is still coming, who is not and why. */
struct BandState
{
    std::string name;
    StayConnected::State state = StayConnected::State::off;
    std::string reason;   ///< why it is not here, if known
};

/** Empty for an empty band. Text for people, in UTF-8. */
std::string describeBand (const std::vector<BandState>&);

} // namespace aurora::agent
