// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/CloudModelClient.h"

#include <juce_core/juce_core.h>

#include <chrono>
#include <thread>

namespace aurora::agent::cloud
{

using core::Result;

namespace
{
Result send (const HttpRequest& request, bool post, int timeoutMs, const std::atomic<bool>* cancel,
             int& httpStatus, std::string& body)
{
    httpStatus = 0;
    body.clear();

    juce::String headers;
    for (const auto& [name, value] : request.headers)
        headers << juce::String::fromUTF8 (name.c_str()) << ": " << juce::String::fromUTF8 (value.c_str()) << "\r\n";

    // The address is complete and escaped already; JUCE must not take it apart.
    auto url = juce::URL::createWithoutParsing (juce::String::fromUTF8 (request.url.c_str()));
    if (post)
        url = url.withPOSTData (juce::MemoryBlock (request.body.data(), request.body.size()));

    // WebInputStream rather than URL::createInputStream: on an HTTP error the
    // latter returns nothing, and the error body says why (e.g. no credit).
    juce::WebInputStream stream (url, post);
    stream.withExtraHeaders (headers).withConnectionTimeout (timeoutMs);
    if (! post)
        stream.withNumRedirectsToFollow (0);   // only the site that was asked

    // Cancel (or AURORA closing) must not wait for a slow network: a watcher
    // aborts the connection as soon as the flag is set.
    std::atomic<bool> finished { false };
    std::thread watcher;
    if (cancel != nullptr)
        watcher = std::thread ([&]
        {
            while (! finished.load())
            {
                if (cancel->load())
                {
                    stream.cancel();
                    return;
                }
                std::this_thread::sleep_for (std::chrono::milliseconds (50));
            }
        });

    struct StopWatcher
    {
        std::atomic<bool>& finished;
        std::thread& watcher;
        ~StopWatcher() { finished = true; if (watcher.joinable()) watcher.join(); }
    } stopWatcher { finished, watcher };

    const auto connected = stream.connect (nullptr);

    if (cancel != nullptr && cancel->load())
        return Result::fail ("Cancelled");

    const auto status = stream.getStatusCode();
    if (! connected && status == 0)
        return Result::ok();   // httpStatus 0: no connection

    juce::MemoryOutputStream received;
    char buffer[8192];

    while (! stream.isExhausted())
    {
        if (cancel != nullptr && cancel->load())
            return Result::fail ("Cancelled");

        const auto n = stream.read (buffer, sizeof (buffer));
        if (n <= 0)
            break;
        received.write (buffer, static_cast<size_t> (n));

        if (received.getDataSize() > 4 * 1024 * 1024)   // a plan is a few KB
            return Result::fail ("The answer was far too large");
    }

    httpStatus = status;
    body.assign (static_cast<const char*> (received.getData()), received.getDataSize());
    return Result::ok();
}
}

Result postJson (const HttpRequest& request, int timeoutMs, const std::atomic<bool>* cancel, int& httpStatus, std::string& body)
{
    return send (request, true, timeoutMs, cancel, httpStatus, body);
}

Result getText (const HttpRequest& request, int timeoutMs, const std::atomic<bool>* cancel, int& httpStatus, std::string& body)
{
    return send (request, false, timeoutMs, cancel, httpStatus, body);
}

Result askForPlan (const CloudSettings& settings, const std::string& systemPrompt, const std::string& sentence,
                   const std::atomic<bool>* cancel, CloudAnswer& answer, const std::string& url)
{
    int status = 0;
    std::string body;

    if (auto r = postJson (buildAnthropicRequest (settings, systemPrompt, sentence, url), 120000, cancel, status, body); r.failed())
        return r;

    return readAnthropicResponse (status, body, answer);
}

} // namespace aurora::agent::cloud
