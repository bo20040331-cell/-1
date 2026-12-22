// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/body/BodyLink.h"
#include <juce_core/juce_core.h>
#include <functional>
#include <memory>
#include <string>

namespace aurora::body
{
/** Single-client BodyLink TCP endpoint. All callbacks run on its connection thread.
    send* methods may be called from non-audio threads only. */
class BodyServer
{
public:
    struct Callbacks
    {
        std::function<void (const ScheduledNote&)> scheduledNote;
        std::function<void (const CancelFuture&)> cancelFuture;
        std::function<void (const State&)> state;
        std::function<void (const UserSpeaking&)> userSpeaking;
        std::function<void()> disconnected;
    };

    explicit BodyServer (Callbacks);
    ~BodyServer();
    BodyServer (const BodyServer&) = delete;
    BodyServer& operator= (const BodyServer&) = delete;

    bool start (const juce::File& connectionFile = {}, int requestedPort = 0);
    void stop();
    bool isRunning() const noexcept;
    bool isConnected() const noexcept;
    int port() const noexcept;
    std::string token() const;
    bool sendTransport (const Transport&);
    bool sendMicrophone (const Microphone&);
    bool sendVoice (const Voice&);
    bool sendUserSpeaking (const UserSpeaking&);
    static juce::File connectionFile();

private:
    struct State;
    std::shared_ptr<State> state;
};
}
