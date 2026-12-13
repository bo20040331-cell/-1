// SPDX-License-Identifier: AGPL-3.0-only
// M6d: downloading the local model, against a small HTTP server on 127.0.0.1
// (no internet): success, damaged file, short download, HTTP error, cancel
// while the server stalls, and the "installed" check.

#include "aurora/agent/LocalModelStore.h"
#include "aurora/agent/Sha256.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <deque>
#include <mutex>
#include <optional>

using namespace aurora;

namespace
{
    enum class Serve { whole, notFound, shortBody, stall };

    /** Answers one GET with `body` in the chosen way. */
    class FakeServer final : private juce::Thread
    {
    public:
        FakeServer (Serve how, std::string bodyToSend)
            : juce::Thread ("Fake model server"), mode (how), body (std::move (bodyToSend))
        {
            REQUIRE (listener.createListener (0, "127.0.0.1"));
            startThread();
        }

        ~FakeServer() override
        {
            signalThreadShouldExit();
            listener.close();
            stopThread (5000);
        }

        std::string url() const { return "http://127.0.0.1:" + std::to_string (listener.getBoundPort()) + "/model.gguf"; }

    private:
        void run() override
        {
            std::unique_ptr<juce::StreamingSocket> client (listener.waitForNextConnection());
            if (client == nullptr)
                return;

            std::string data;
            char buffer[4096];
            while (data.find ("\r\n\r\n") == std::string::npos)
            {
                if (threadShouldExit() || client->waitUntilReady (true, 5000) != 1)
                    return;
                const auto n = client->read (buffer, sizeof (buffer), false);
                if (n <= 0)
                    return;
                data.append (buffer, static_cast<size_t> (n));
            }

            if (mode == Serve::notFound)
            {
                send (*client, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                juce::Thread::sleep (100);
                return;
            }

            send (*client, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: "
                               + std::to_string (body.size()) + "\r\nConnection: close\r\n\r\n");

            if (mode == Serve::whole)
                send (*client, body);
            else
                send (*client, body.substr (0, body.size() / 2));

            if (mode == Serve::stall)
            {
                while (! threadShouldExit())   // keeps the connection open, sends nothing more
                    juce::Thread::sleep (20);
                return;
            }

            juce::Thread::sleep (100);   // then close (cut short for shortBody)
        }

        /** Writes all of `text`. The earlier read left the socket non-blocking (JUCE), so a
            large body can come back partly written when the send buffer is full (macOS has a
            small loopback buffer): wait until writable and go on. */
        static void send (juce::StreamingSocket& s, const std::string& text)
        {
            std::size_t sent = 0;
            const auto end = juce::Time::getMillisecondCounter() + 10000;
            while (sent < text.size() && juce::Time::getMillisecondCounter() < end)
            {
                const auto n = s.write (text.data() + sent, static_cast<int> (std::min<std::size_t> (16384, text.size() - sent)));
                if (n > 0)
                    sent += static_cast<std::size_t> (n);
                else if (s.waitUntilReady (false, 100) < 0)
                    return;
            }
        }

        juce::StreamingSocket listener;
        Serve mode;
        std::string body;
    };

    /** Runs posted callbacks on the test thread, like the message thread would. */
    struct Poster
    {
        std::mutex lock;
        std::deque<std::function<void()>> queue;

        agent::LocalModelDownload::Post post()
        {
            return [this] (std::function<void()> f) { const std::lock_guard<std::mutex> l (lock); queue.push_back (std::move (f)); };
        }

        void run()
        {
            for (;;)
            {
                std::function<void()> f;
                {
                    const std::lock_guard<std::mutex> l (lock);
                    if (queue.empty())
                        return;
                    f = std::move (queue.front());
                    queue.pop_front();
                }
                f();
            }
        }
    };

    struct Folder
    {
        juce::TemporaryFile temp;
        juce::File dir = temp.getFile();
        Folder()  { dir.createDirectory(); }
        ~Folder() { dir.deleteRecursively(); }
        juce::File model() const { return dir.getChildFile ("Models").getChildFile ("model.gguf"); }
        juce::File part() const  { return model().getSiblingFile ("model.gguf.part"); }
    };

    std::string makeBody()
    {
        std::string body (300000, '\0');
        for (std::size_t i = 0; i < body.size(); ++i)
            body[i] = static_cast<char> ((i * 131) % 251);
        return body;
    }

    agent::LocalModelInfo infoFor (const FakeServer& server, const std::string& body)
    {
        agent::LocalModelInfo info;
        info.name = "Test model";
        info.fileName = "model.gguf";
        info.url = server.url();
        info.sha256 = agent::Sha256::ofText (body);
        info.approxBytes = static_cast<juce::int64> (body.size());
        info.licence = "test";
        return info;
    }

    /** Starts the download and runs callbacks until it finishes (or the time is up). */
    std::optional<core::Result> runDownload (agent::LocalModelDownload& download, Poster& poster, int timeoutMs = 10000,
                                             std::function<void()> whileRunning = {})
    {
        std::optional<core::Result> finished;
        download.start ([] (double) {}, [&finished] (core::Result r) { finished = r; });

        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds (timeoutMs);
        while (! finished.has_value() && std::chrono::steady_clock::now() < end)
        {
            poster.run();
            if (whileRunning)
                whileRunning();
            juce::Thread::sleep (10);
        }
        return finished;
    }
}

TEST_CASE ("Local model download: a good file is checked, moved into place and marked installed", "[engine][agent][llm]")
{
    const auto body = makeBody();
    FakeServer server (Serve::whole, body);
    Folder folder;
    Poster poster;
    const auto info = infoFor (server, body);

    CHECK_FALSE (agent::isLocalModelInstalledAt (info, folder.model()));

    agent::LocalModelDownload download (info, folder.model(), poster.post());
    const auto result = runDownload (download, poster);
    REQUIRE (result.has_value());
    INFO (result->getError());
    REQUIRE (result->wasOk());

    CHECK (folder.model().getSize() == static_cast<juce::int64> (body.size()));
    CHECK_FALSE (folder.part().exists());
    CHECK (agent::isLocalModelInstalledAt (info, folder.model()));

    // The file changed afterwards (other size): no longer counts as installed.
    REQUIRE (folder.model().appendText ("x"));
    CHECK_FALSE (agent::isLocalModelInstalledAt (info, folder.model()));

    // A file put there by hand, without the check, does not count either.
    agent::forgetLocalModel (folder.model());
    REQUIRE (folder.model().replaceWithText ("not a model"));
    CHECK_FALSE (agent::isLocalModelInstalledAt (info, folder.model()));
}

TEST_CASE ("Local model download: failures leave no file behind", "[engine][agent][llm]")
{
    const auto body = makeBody();

    struct Case { Serve how; bool wrongChecksum; const char* says; };
    for (const auto& c : { Case { Serve::whole, true, "damaged" },
                           Case { Serve::notFound, false, "404" },
                           Case { Serve::shortBody, false, "" } })
    {
        FakeServer server (c.how, body);
        Folder folder;
        Poster poster;
        auto info = infoFor (server, body);
        if (c.wrongChecksum)
            info.sha256 = std::string (64, '0');

        agent::LocalModelDownload download (info, folder.model(), poster.post());
        const auto result = runDownload (download, poster);
        REQUIRE (result.has_value());
        INFO (result->getError());
        CHECK (result->failed());
        CHECK (result->getError().find (c.says) != std::string::npos);
        CHECK_FALSE (folder.model().exists());
        CHECK_FALSE (folder.part().exists());
        CHECK_FALSE (agent::isLocalModelInstalledAt (info, folder.model()));
    }
}

TEST_CASE ("Local model download: cancel stops a stalled download at once", "[engine][agent][llm]")
{
    const auto body = makeBody();
    FakeServer server (Serve::stall, body);
    Folder folder;
    Poster poster;
    const auto info = infoFor (server, body);

    agent::LocalModelDownload download (info, folder.model(), poster.post());

    // Cancel once the server has started sending and then went quiet.
    const auto started = std::chrono::steady_clock::now();
    bool cancelled = false;
    std::chrono::steady_clock::time_point cancelledAt;
    const auto result = runDownload (download, poster, 10000, [&]
    {
        if (! cancelled && std::chrono::steady_clock::now() - started > std::chrono::milliseconds (500))
        {
            cancelled = true;
            cancelledAt = std::chrono::steady_clock::now();
            download.cancel();
        }
    });

    REQUIRE (result.has_value());
    CHECK (result->getError() == "Download cancelled");
    CHECK (std::chrono::steady_clock::now() - cancelledAt < std::chrono::seconds (3));   // not the 20 s timeout
    CHECK_FALSE (folder.part().exists());
    CHECK_FALSE (folder.model().exists());
    CHECK_FALSE (download.isRunning());
}

TEST_CASE ("Local model download: destroying it during a stalled download returns quickly and reports nothing", "[engine][agent][llm]")
{
    const auto body = makeBody();
    FakeServer server (Serve::stall, body);
    Folder folder;
    Poster poster;
    bool reported = false;

    auto download = std::make_unique<agent::LocalModelDownload> (infoFor (server, body), folder.model(), poster.post());
    download->start ([] (double) {}, [&reported] (core::Result) { reported = true; });
    juce::Thread::sleep (500);
    poster.run();   // progress from before

    // As when AURORA closes: the destructor cancels and waits for the thread.
    const auto before = std::chrono::steady_clock::now();
    download.reset();
    CHECK (std::chrono::steady_clock::now() - before < std::chrono::seconds (3));

    poster.run();
    CHECK_FALSE (reported);
    CHECK_FALSE (folder.part().exists());
}
