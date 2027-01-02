// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "ChildProgram.h"
#include "aurora/agent/BrainTalk.h"
#include "aurora/core/Result.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <vector>

namespace aurora::desktop
{

/** Starts the program that is Aurora's talking brain, when it is needed, and ends
    it with AURORA. It holds a large model, so it is not started before the user
    opens the conversation; it may also end by itself after a long silence and is
    then started again. Message thread only. */
class BrainCaller final : private juce::Timer
{
public:
    /** @param what how messages call it, @param settingsFile its setup's name */
    explicit BrainCaller (const char* what = "新大脑", const char* settingsFile = "aurora-brain.json") : name (juce::String::fromUTF8 (what)), fileName (settingsFile) {}

    /** <user app data>/AURORA/<settingsFile>, else the one in "Aurora新大腦"
        next to the program's folder. */
    juce::File findSetup() const;
    core::Result load (const juce::File& setupFile);
    bool isThere() const noexcept      { return ! setup.programs.empty(); }
    const agent::brain::Setup& getSetup() const noexcept { return setup; }

    /** Its script files and how each one's SHA-256 begins: which version answered. Read once per start. */
    juce::String describeProgram() const noexcept { return print; }

    bool isAwake() const;
    /** Starts it unless it is awake or waking. */
    void wake();
    /** Ends it; whoever waits is told. */
    void sleep();

    /** Wakes it if needed. `then` gets the way in, or why there is none (Hello::error). */
    void whenAwake (std::function<void (const agent::brain::Hello&)> then);

    int patienceMs = 240000;   ///< from start to its hello

private:
    void timerCallback() override;
    void finish (const agent::brain::Hello&);
    void fail (const char* why);   ///< after the name

    juce::String name, fileName, print;
    juce::File folder, helloFile;
    agent::brain::Setup setup;
    agent::brain::Hello hello;
    std::unique_ptr<ChildProgram> program;
    juce::uint32 startedMs = 0;
    std::vector<std::function<void (const agent::brain::Hello&)>> waiting;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BrainCaller)
};

} // namespace aurora::desktop
