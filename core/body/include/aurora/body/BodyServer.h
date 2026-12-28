// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/body/BodyLink.h"
#include <juce_core/juce_core.h>
#include <functional>
#include <memory>
#include <string>

namespace aurora::body
{
/** Single-client BodyLink TCP endpoint on 127.0.0.1. All callbacks run on its
    connection thread and must not block or touch the UI.

    send* methods only queue (they never wait for the network) but do allocate and
    lock, so they are for non-audio threads. They send nothing, and return false,
    until the client has proved that it knows the token. */
class BodyServer
{
public:
    struct Callbacks
    {
        std::function<void (const ScheduledNote&)> scheduledNote;
        std::function<void (const CancelFuture&)> cancelFuture;
        std::function<void (const State&)> state;
        std::function<void (const UserSpeaking&)> userSpeaking;
        std::function<void (const Beat&)> beat;
        std::function<void()> disconnected;
    };

    explicit BodyServer (Callbacks);
    ~BodyServer();
    BodyServer (const BodyServer&) = delete;
    BodyServer& operator= (const BodyServer&) = delete;

    bool start (const juce::File& connectionFile = {}, int requestedPort = 0);
    void stop();
    bool isRunning() const noexcept;
    /** True only after the client sent the right token. Safe on the audio thread. */
    bool isConnected() const noexcept;
    int port() const noexcept;
    std::string token() const;
    /** Frames not sent because the client read too slowly. */
    std::uint64_t droppedFrameCount() const noexcept;
    bool sendTransport (const Transport&);
    bool sendMicrophone (const Microphone&);
    bool sendUserSpeaking (const UserSpeaking&);
    static juce::File connectionFile();

private:
    struct State;
    std::unique_ptr<State> state;
};
}
