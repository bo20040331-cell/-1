// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/body/BodyServer.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace aurora::body
{
namespace
{
constexpr int pollMs = 50;
constexpr auto heartbeatTimeout = std::chrono::seconds (2);

bool readExact (juce::StreamingSocket& socket, void* destination, int size, const std::atomic<bool>& stopping,
                std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max())
{
    auto* out = static_cast<char*> (destination);
    int done = 0;
    while (done < size && ! stopping)
    {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        if (socket.waitUntilReady (true, pollMs) <= 0) continue;
        const auto n = socket.read (out + done, size - done, true);
        if (n <= 0) return false;
        done += n;
    }
    return done == size;
}

bool writeAll (juce::StreamingSocket& socket, const std::vector<std::byte>& bytes)
{
    std::size_t sent = 0;
    while (sent < bytes.size())
    {
        const auto n = socket.write (bytes.data() + sent, static_cast<int> (bytes.size() - sent));
        if (n <= 0) return false;
        sent += static_cast<std::size_t> (n);
    }
    return true;
}

bool loopback (juce::StreamingSocket& socket)
{
    const auto peer = socket.getHostName();
    return peer == "127.0.0.1" || peer == "::1" || peer == "::ffff:127.0.0.1";
}
}

struct BodyServer::State
{
    explicit State (Callbacks c) : callbacks (std::move (c)) {}
    Callbacks callbacks;
    mutable std::mutex mutex;
    std::unique_ptr<juce::StreamingSocket> listener, client;
    std::thread thread;
    std::atomic<bool> stopping { false }, running { false }, connected { false };
    int boundPort = 0;
    std::string authToken;
    juce::File writtenFile;

    void run()
    {
        while (! stopping)
        {
            std::unique_ptr<juce::StreamingSocket> incoming (listener->waitForNextConnection());
            if (! incoming || stopping) break;
            if (! loopback (*incoming)) { incoming->close(); continue; }
            { std::lock_guard<std::mutex> guard (mutex); client = std::move (incoming); }
            connected = true;
            serve();
            { std::lock_guard<std::mutex> guard (mutex); if (client) client->close(); client.reset(); }
            connected = false;
            if (! stopping && callbacks.disconnected) callbacks.disconnected();
        }
        running = false;
    }

    bool receiveFrame (Frame& frame, std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max())
    {
        std::array<std::byte, 20> header {};
        if (! readExact (*client, header.data(), static_cast<int> (header.size()), stopping, deadline)) return false;
        const auto length = std::uint32_t (std::to_integer<unsigned char> (header[8]))
                          | (std::uint32_t (std::to_integer<unsigned char> (header[9])) << 8)
                          | (std::uint32_t (std::to_integer<unsigned char> (header[10])) << 16)
                          | (std::uint32_t (std::to_integer<unsigned char> (header[11])) << 24);
        if (length > maxPayloadBytes) return false;
        std::vector<std::byte> bytes (header.begin(), header.end());
        bytes.resize (header.size() + length);
        if (length && ! readExact (*client, bytes.data() + header.size(), static_cast<int> (length), stopping, deadline)) return false;
        return decode (bytes, frame);
    }

    void serve()
    {
        Frame frame;
        if (! receiveFrame (frame) || frame.header.type != Type::hello) return;
        Hello hello;
        if (! decodePayload (frame.payload, hello) || hello.minimumVersion > 1 || hello.maximumVersion < 1
            || hello.token != authToken) return;
        const auto replyPayload = encodePayload (VersionReply {1});
        if (! writeAll (*client, encode (Frame {{Type::hello, 0, 0}, replyPayload}))) return;
        auto lastHeartbeat = std::chrono::steady_clock::now();
        while (! stopping)
        {
            Frame incoming;
            if (! receiveFrame (incoming, lastHeartbeat + heartbeatTimeout)) return;
            switch (incoming.header.type)
            {
                case Type::heartbeat: { Heartbeat value; if (! decodePayload (incoming.payload, value)) return; lastHeartbeat = std::chrono::steady_clock::now(); break; }
                case Type::note: { ScheduledNote value; if (! decodePayload (incoming.payload, value)) return; if (callbacks.scheduledNote) callbacks.scheduledNote (value); break; }
                case Type::cancelFuture: { CancelFuture value; if (! decodePayload (incoming.payload, value)) return; if (callbacks.cancelFuture) callbacks.cancelFuture (value); break; }
                case Type::state: { aurora::body::State value; if (! decodePayload (incoming.payload, value)) return; if (callbacks.state) callbacks.state (value); break; }
                case Type::userSpeaking: { UserSpeaking value; if (! decodePayload (incoming.payload, value)) return; if (callbacks.userSpeaking) callbacks.userSpeaking (value); break; }
                default: return;
            }
            if (std::chrono::steady_clock::now() - lastHeartbeat >= heartbeatTimeout) return;
        }
    }
};

BodyServer::BodyServer (Callbacks callbacks) : state (std::make_shared<State> (std::move (callbacks))) {}
BodyServer::~BodyServer() { stop(); }
juce::File BodyServer::connectionFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("AURORA").getChildFile ("body-link.json");
}
bool BodyServer::start (const juce::File& requestedFile, int requestedPort)
{
    auto& s = *state;
    if (s.running) return false;
    auto listener = std::make_unique<juce::StreamingSocket>();
    if (! listener->createListener (requestedPort, "127.0.0.1")) return false;
    s.boundPort = listener->getBoundPort();
    s.authToken = (juce::Uuid().toString() + juce::Uuid().toString()).toStdString();
    const auto file = requestedFile == juce::File() ? connectionFile() : requestedFile;
    juce::DynamicObject::Ptr object = new juce::DynamicObject();
    object->setProperty ("port", s.boundPort);
    object->setProperty ("token", juce::String::fromUTF8 (s.authToken.c_str()));
    if (! file.getParentDirectory().createDirectory() || ! file.replaceWithText (juce::JSON::toString (juce::var (object), true))) return false;
    s.writtenFile = file;
    s.listener = std::move (listener);
    s.stopping = false; s.running = true;
    s.thread = std::thread ([&s] { s.run(); });
    return true;
}
void BodyServer::stop()
{
    auto& s = *state;
    if (! s.running.exchange (false)) return;
    s.stopping = true;
    if (s.listener) s.listener->close();
    { std::lock_guard<std::mutex> guard (s.mutex); if (s.client) s.client->close(); }
    if (s.thread.joinable()) s.thread.join();
    if (s.writtenFile != juce::File()) s.writtenFile.deleteFile();
    s.writtenFile = {};
    s.listener.reset(); s.boundPort = 0; s.authToken.clear();
}
bool BodyServer::isRunning() const noexcept { return state->running; }
bool BodyServer::isConnected() const noexcept { return state->connected.load(); }
int BodyServer::port() const noexcept { return state->boundPort; }
std::string BodyServer::token() const { return state->authToken; }
bool BodyServer::sendTransport (const Transport& v) { std::lock_guard<std::mutex> guard (state->mutex); return state->client && writeAll (*state->client, encode (Frame {{Type::transport,0,0}, encodePayload (v)})); }
bool BodyServer::sendMicrophone (const Microphone& v) { std::lock_guard<std::mutex> guard (state->mutex); return state->client && writeAll (*state->client, encode (Frame {{Type::microphone,0,0}, encodePayload (v)})); }
bool BodyServer::sendVoice (const Voice& v) { std::lock_guard<std::mutex> guard (state->mutex); return state->client && writeAll (*state->client, encode (Frame {{Type::voice,0,0}, encodePayload (v)})); }
bool BodyServer::sendUserSpeaking (const UserSpeaking& v) { std::lock_guard<std::mutex> guard (state->mutex); return state->client && writeAll (*state->client, encode (Frame {{Type::userSpeaking,0,0}, encodePayload (v)})); }
}
