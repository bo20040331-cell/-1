// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "ChildProgram.h"
#include "aurora/agent/BandRoster.h"
#include "aurora/agent/StayConnected.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <vector>

namespace aurora::desktop
{

/** Starts the players of the user's list (agent::BandRoster) as programs of
    their own. They run without a window, write to a log file next to the list,
    and end with AURORA. Message thread only. */
class BandCaller final : private juce::Timer
{
public:
    /** @param connected whether that member is here already and listens */
    using IsHere = std::function<bool (const agent::BandMember&)>;

    explicit BandCaller (IsHere connected);
    ~BandCaller() override;

    /** Reads the list; without a file nobody can be called. */
    core::Result load (const juce::File& list);
    /** <user app data>/AURORA/band.json, else 樂手名單.json next to the program's folder. */
    static juce::File findList();
    bool isEmpty() const noexcept    { return members.empty(); }
    /** @param client its name when it is connected. True: it plays and does not talk. */
    bool isPlayer (const std::string& client) const;

    /** The user said something: starts whoever is called and not here. */
    void userSaid (const std::string& words);
    /** From now on those that come with AURORA are kept connected: started unless
        they are here, and started again when they end or hang (StayConnected).
        @param playersAllowed false while the AI connections are off; the brain has its own */
    void keepThoseWithAurora (std::function<bool()> playersAllowed);
    /** The user pressed "connect": whoever is not here is started at once. */
    void connectNow();
    /** Those that come with AURORA: who is here, who is coming, who is not and why. */
    std::vector<agent::BandState> getStates() const;

    /** Aurora's brain is about to be started, or was a moment ago and needs a while before it connects.
        False again when it ended, or when it takes so long that something is wrong. */
    bool isBrainWaking() const;

    /** News for the user: who is being called, who did not make it and why. */
    std::function<void (const juce::String&)> onNews;

private:
    struct Running { std::size_t member; std::unique_ptr<ChildProgram> program; juce::File log; juce::uint32 startedMs; };
    struct Kept { std::size_t member; agent::StayConnected keeper; juce::String reason; bool wasHere, told; };
    static constexpr juce::uint32 longestWakingMs = 120000;

    void start (std::size_t member, const std::string& words);
    /** Ends an old one and starts it. @returns why that was not possible, or empty */
    juce::String launch (std::size_t member, const std::string& words);
    void keepConnected();
    bool isRunning (std::size_t member) const;
    void timerCallback() override;

    IsHere isHere;
    juce::File folder;
    std::vector<agent::BandMember> members;
    std::vector<Running> running;
    std::vector<Kept> kept;
    std::function<bool()> playersAllowed = [] { return false; };
    bool startIsDue = false;   ///< those with AURORA have not been started yet
};

} // namespace aurora::desktop
