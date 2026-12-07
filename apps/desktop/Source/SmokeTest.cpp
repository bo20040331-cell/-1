// SPDX-License-Identifier: AGPL-3.0-only
#include "SmokeTest.h"

namespace aurora::desktop
{

bool SmokeTest::isRequested (const juce::String& commandLine)
{
    return juce::StringArray::fromTokens (commandLine, true).contains (commandLineFlag);
}

SmokeTest::SmokeTest (int runTimeMs, std::function<void()> callback)
    : onFinished (std::move (callback))
{
    startTimer (runTimeMs);
}

SmokeTest::~SmokeTest()
{
    stopTimer();
}

void SmokeTest::timerCallback()
{
    stopTimer();

    if (auto callback = std::exchange (onFinished, nullptr))
        callback();
}

} // namespace aurora::desktop
