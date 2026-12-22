// SPDX-License-Identifier: AGPL-3.0-only
#include <catch2/catch_test_macros.hpp>
#include "aurora/body/BodyServer.h"
#include <atomic>
#include <chrono>
#include <thread>

using namespace aurora::body;

namespace
{
bool sendFrame (juce::StreamingSocket& socket, Type type, std::vector<std::byte> payload)
{
    const auto bytes = encode (Frame {{type, 0, 1}, std::move (payload)});
    return socket.write (bytes.data(), static_cast<int> (bytes.size())) == static_cast<int> (bytes.size());
}

bool receiveHeader (juce::StreamingSocket& socket)
{
    std::array<std::byte, 20> header {};
    int received = 0;
    while (received < static_cast<int> (header.size()))
    {
        if (socket.waitUntilReady (true, 500) <= 0) return false;
        const auto n = socket.read (header.data() + received, static_cast<int> (header.size()) - received, true);
        if (n <= 0) return false;
        received += n;
    }
    return true;
}
}

TEST_CASE ("BodyServer rejects a wrong hello token")
{
    std::atomic<int> disconnected {0};
    BodyServer server ({.disconnected = [&] { ++disconnected; }});
    REQUIRE (server.start (juce::File(), 0));
    juce::StreamingSocket client;
    REQUIRE (client.connect ("127.0.0.1", server.port(), 1000));
    REQUIRE (sendFrame (client, Type::hello, encodePayload (Hello {1, 1, "wrong"})));
    CHECK_FALSE (receiveHeader (client));
    for (int i = 0; i < 100 && disconnected == 0; ++i) std::this_thread::sleep_for (std::chrono::milliseconds (10));
    CHECK (disconnected == 1);
}

TEST_CASE ("BodyServer accepts the published token and disconnects after two seconds without heartbeat")
{
    std::atomic<int> disconnected {0};
    BodyServer server ({.disconnected = [&] { ++disconnected; }});
    const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("aurora-body-test.json");
    REQUIRE (server.start (file, 0));
    REQUIRE (file.existsAsFile());
    juce::StreamingSocket client;
    REQUIRE (client.connect ("127.0.0.1", server.port(), 1000));
    REQUIRE (sendFrame (client, Type::hello, encodePayload (Hello {1, 1, server.token()})));
    REQUIRE (receiveHeader (client));
    for (int i = 0; i < 260 && disconnected == 0; ++i) std::this_thread::sleep_for (std::chrono::milliseconds (10));
    CHECK (disconnected == 1);
    server.stop();
    CHECK_FALSE (file.existsAsFile());
}
