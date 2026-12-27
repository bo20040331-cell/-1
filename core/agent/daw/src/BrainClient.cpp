// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/BrainClient.h"

#include <juce_core/juce_core.h>

namespace aurora::agent::brain
{

using core::Result;

Result ask (int port, const std::string& line, int timeoutMs, const std::atomic<bool>* cancel, std::string& answerLine)
{
    constexpr std::size_t longestAnswer = 256 * 1024;
    juce::StreamingSocket socket;
    if (! socket.connect ("127.0.0.1", port, 2000))
        return Result::fail ("Aurora 的大脑没有回应");

    const auto out = line + "\n";
    for (std::size_t sent = 0; sent < out.size();)
    {
        const auto n = socket.waitUntilReady (false, 2000) == 1 ? socket.write (out.data() + sent, static_cast<int> (out.size() - sent)) : -1;
        if (n <= 0)
            return Result::fail ("Aurora 的大脑断线了");
        sent += static_cast<std::size_t> (n);
    }

    std::string got;
    char buffer[4096];
    const auto started = juce::Time::getMillisecondCounter();
    while (juce::Time::getMillisecondCounter() - started < static_cast<juce::uint32> (timeoutMs))
    {
        if (cancel != nullptr && *cancel)
            return Result::fail ("Cancelled");
        const auto ready = socket.waitUntilReady (true, 100);
        if (ready == 0)
            continue;
        const auto n = ready == 1 ? socket.read (buffer, sizeof (buffer), false) : -1;
        if (n <= 0 || got.size() > longestAnswer)
            return Result::fail ("Aurora 的大脑断线了");
        got.append (buffer, static_cast<std::size_t> (n));
        if (const auto end = got.find ('\n'); end != std::string::npos)
        {
            answerLine = got.substr (0, end);
            return Result::ok();
        }
    }
    return Result::fail ("Aurora 想太久了");
}

} // namespace aurora::agent::brain
