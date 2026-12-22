// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/body/BodyServer.h"

#include <catch2/catch_test_macros.hpp>
#include <atomic>
#include <chrono>
#include <optional>
#include <thread>

using namespace aurora::body;
using namespace std::chrono_literals;

namespace
{
/** A brain, as another program would write it. */
struct Client
{
    juce::StreamingSocket socket;

    bool connect (const BodyServer& server) { return socket.connect ("127.0.0.1", server.port(), 1000); }

    bool send (Type type, std::vector<std::byte> payload)
    {
        const auto bytes = encode (Frame { { type, 0, 1 }, std::move (payload) });
        return socket.write (bytes.data(), static_cast<int> (bytes.size())) == static_cast<int> (bytes.size());
    }
    bool hello (const std::string& token) { return send (Type::hello, encodePayload (Hello { 1, 1, token })); }
    bool heartbeat()                      { return send (Type::heartbeat, encodePayload (Heartbeat { 1 })); }

    bool readExact (std::byte* out, int size, int timeoutMs)
    {
        for (int done = 0; done < size;)
        {
            if (socket.waitUntilReady (true, timeoutMs) <= 0)
                return false;
            const auto n = socket.read (out + done, size - done, false);
            if (n <= 0)
                return false;
            done += n;
        }
        return true;
    }

    std::optional<Frame> receive (int timeoutMs = 1000)
    {
        std::vector<std::byte> bytes (20);
        if (! readExact (bytes.data(), 20, timeoutMs))
            return {};
        std::size_t length = 0;
        for (std::size_t i = 0; i < 4; ++i)
            length |= std::to_integer<std::size_t> (bytes[8 + i]) << (8 * i);
        bytes.resize (20 + length);
        Frame frame;
        if (! readExact (bytes.data() + 20, static_cast<int> (length), timeoutMs) || ! decode (bytes, frame))
            return {};
        return frame;
    }
};

template <typename Condition>
bool waitFor (Condition condition, std::chrono::milliseconds limit = 4000ms)
{
    const auto end = std::chrono::steady_clock::now() + limit;
    while (std::chrono::steady_clock::now() < end)
    {
        if (condition())
            return true;
        std::this_thread::sleep_for (5ms);
    }
    return condition();
}

struct Server
{
    std::atomic<int> disconnected { 0 }, notes { 0 };
    juce::TemporaryFile temporary { ".json" };
    BodyServer server { makeCallbacks() };

    Server() { REQUIRE (server.start (temporary.getFile())); }

    BodyServer::Callbacks makeCallbacks()
    {
        BodyServer::Callbacks c;
        c.scheduledNote = [this] (const ScheduledNote&) { ++notes; };
        c.disconnected = [this] { ++disconnected; };
        return c;
    }
};

const Microphone sound { 48000, std::vector<float> (480, 0.25f) };
}

TEST_CASE ("BodyServer gives a client without the token nothing, above all no microphone", "[body]")
{
    Server s;
    Client client;
    REQUIRE (client.connect (s.server));
    std::this_thread::sleep_for (100ms);
    CHECK_FALSE (s.server.isConnected());
    CHECK_FALSE (s.server.sendMicrophone (sound));   // connected, but has not said hello
    CHECK_FALSE (s.server.sendTransport ({ 1.0, 120.0, true }));

    REQUIRE (client.hello ("wrong"));
    CHECK_FALSE (client.receive().has_value());
    CHECK (waitFor ([&] { return s.disconnected == 1; }));
    CHECK_FALSE (s.server.isConnected());
}

TEST_CASE ("a client that never says hello does not keep the brain out", "[body]")
{
    Server s;
    Client silent, brain;
    REQUIRE (silent.connect (s.server));
    REQUIRE (brain.connect (s.server));
    REQUIRE (brain.hello (s.server.token()));
    const auto reply = brain.receive (4000);   // once the silent one is dropped after 2 s
    REQUIRE (reply.has_value());
    CHECK (reply->header.type == Type::hello);
    CHECK (waitFor ([&] { return s.server.isConnected(); }));
}

TEST_CASE ("the brain with the token hears, schedules, and is dropped when it goes silent", "[body]")
{
    Server s;
    const auto published = juce::JSON::parse (s.temporary.getFile());
    CHECK ((int) published["port"] == s.server.port());

    Client brain;
    REQUIRE (brain.connect (s.server));
    REQUIRE (brain.hello (published["token"].toString().toStdString()));
    REQUIRE (brain.receive().has_value());
    REQUIRE (waitFor ([&] { return s.server.isConnected(); }));

    CHECK (s.server.sendMicrophone (sound));
    const auto heard = brain.receive();
    REQUIRE (heard.has_value());
    Microphone decoded;
    REQUIRE ((heard->header.type == Type::microphone && decodePayload (heard->payload, decoded)));
    CHECK (decoded.samples == sound.samples);

    REQUIRE (brain.send (Type::note, encodePayload (ScheduledNote { 0, 60, 90, 4.0, 1.0 })));
    CHECK (waitFor ([&] { return s.notes == 1; }));
    REQUIRE (brain.send (Type::voice, encodePayload (Voice { 48000, { 0.1f, 0.2f } })));   // accepted, played later
    REQUIRE (brain.heartbeat());
    std::this_thread::sleep_for (300ms);
    CHECK (s.server.isConnected());

    CHECK (waitFor ([&] { return s.disconnected == 1; }));   // no more heartbeats
    CHECK_FALSE (s.server.isConnected());
    CHECK_FALSE (s.server.sendMicrophone (sound));
}

TEST_CASE ("a brain that does not read never makes AURORA wait", "[body]")
{
    Server s;
    Client brain;
    REQUIRE (brain.connect (s.server));
    REQUIRE (brain.hello (s.server.token()));
    REQUIRE (waitFor ([&] { return s.server.isConnected(); }));

    const Microphone large { 48000, std::vector<float> (48000, 0.1f) };
    auto longest = 0ms;
    for (int i = 0; i < 300; ++i)
    {
        const auto start = std::chrono::steady_clock::now();
        (void) s.server.sendMicrophone (large);
        longest = std::max (longest, std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now() - start));
    }
    CHECK (longest < 200ms);
    CHECK (s.server.droppedFrameCount() > 0);
    CHECK (waitFor ([&] { return s.disconnected == 1; }));   // stuck for a second: dropped
}

TEST_CASE ("BodyServer stops cleanly whatever the client does, and starts again", "[body]")
{
    juce::TemporaryFile temporary (".json");
    BodyServer server ({});
    server.stop();   // never started
    for (int round = 0; round < 3; ++round)
    {
        REQUIRE (server.start (temporary.getFile()));
        CHECK_FALSE (server.start (temporary.getFile()));
        Client client;
        REQUIRE (client.connect (server));
        if (round > 0)
            REQUIRE (client.hello (server.token()));
        if (round > 1)
            REQUIRE (waitFor ([&] { return server.isConnected(); }));
        server.stop();
        CHECK_FALSE (server.isRunning());
        CHECK_FALSE (server.isConnected());
        CHECK_FALSE (temporary.getFile().existsAsFile());
    }
}

TEST_CASE ("closing one AURORA keeps the connection file another one wrote", "[body]")
{
    juce::TemporaryFile temporary (".json");
    BodyServer first ({}), second ({});
    REQUIRE (first.start (temporary.getFile()));
    REQUIRE (second.start (temporary.getFile()));
    first.stop();
    CHECK (juce::JSON::parse (temporary.getFile())["token"].toString().toStdString() == second.token());
    second.stop();
    CHECK_FALSE (temporary.getFile().existsAsFile());
}
