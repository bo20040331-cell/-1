// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/BandRoster.h"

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

    /** The user said something: starts whoever is called and not here. */
    void userSaid (const std::string& words);
    /** Starts those that come with AURORA, unless they are here.
        @param allowed false: this time nobody comes (AI connections are off) */
    void startThoseWithAurora (bool allowed);

    /** Aurora's brain is about to be started, or was a moment ago and needs a while before it connects.
        False again when it ended, or when it takes so long that something is wrong. */
    bool isBrainWaking() const;

    /** News for the user: who is being called, who did not make it and why. */
    std::function<void (const juce::String&)> onNews;

private:
    class Program;
    struct Running { std::size_t member; std::unique_ptr<Program> program; juce::File log; juce::uint32 startedMs; };
    static constexpr juce::uint32 longestWakingMs = 120000;

    void start (std::size_t member, const std::string& words);
    bool isRunning (std::size_t member) const;
    juce::File findProgram (const agent::BandMember&) const;
    void timerCallback() override;

    IsHere isHere;
    juce::File folder;
    std::vector<agent::BandMember> members;
    std::vector<Running> running;
    bool startIsDue = false;   ///< those with AURORA have not been started yet
};

} // namespace aurora::desktop
