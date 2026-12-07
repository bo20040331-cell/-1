// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_events/juce_events.h>

#include <functional>

namespace aurora::desktop
{

/** `AURORA --smoke-test`: start normally, let the message loop run for a short
    time, then quit with exit code 0. Used by CI to check that the app starts,
    creates its window and the Tracktion engine, and shuts down cleanly.
    It cannot prove that the window looks right; a person still checks that. */
class SmokeTest final : private juce::Timer
{
public:
    static constexpr const char* commandLineFlag = "--smoke-test";

    static bool isRequested (const juce::String& commandLine);

    /** Calls onFinished once, after the message loop has run for runTimeMs. */
    SmokeTest (int runTimeMs, std::function<void()> onFinished);
    ~SmokeTest() override;

private:
    void timerCallback() override;

    std::function<void()> onFinished;
};

} // namespace aurora::desktop
