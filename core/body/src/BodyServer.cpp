// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/body/BodyServer.h"

#include "aurora/core/OwnSocket.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#if ! JUCE_WINDOWS
 #include <csignal>
 #include <fcntl.h>
 #include <sys/socket.h>
 #include <sys/stat.h>
 #include <unistd.h>
#endif

namespace aurora::body
{
namespace
{
    using Clock = std::chrono::steady_clock;

    constexpr int pollMs = 50;
    constexpr auto helloTimeout = std::chrono::seconds (2);
    constexpr auto heartbeatTimeout = std::chrono::seconds (2);
    constexpr auto writeTimeout = std::chrono::seconds (1);   ///< a brain that reads nothing this long is dropped
    constexpr std::size_t maxQueuedFrames = 128;              ///< about a second of microphone blocks

    bool isLoopback (const juce::StreamingSocket& socket)
    {
        const auto peer = socket.getHostName();
        return peer == "127.0.0.1" || peer == "::1" || peer == "::ffff:127.0.0.1" || peer == "localhost";
    }

    /** Takes the same time wherever the first difference is. */
    bool sameToken (const std::string& a, const std::string& b) noexcept
    {
        if (a.empty() || a.size() != b.size())
            return false;

        unsigned difference = 0;
        for (std::size_t i = 0; i < a.size(); ++i)
            difference |= static_cast<unsigned> (static_cast<unsigned char> (a[i]) ^ static_cast<unsigned char> (b[i]));
        return difference == 0;
    }

    /** Writes the port and token so that only this user can read them. */
    bool writePrivateFile (const juce::File& file, const juce::String& text)
    {
        if (! file.getParentDirectory().createDirectory())
            return false;

       #if JUCE_WINDOWS
        return file.replaceWithText (text);   // the user's profile folder is already private
       #else
        const auto path = file.getFullPathName().toStdString();
        ::unlink (path.c_str());
        const int fd = ::open (path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, S_IRUSR | S_IWUSR);
        if (fd < 0)
            return false;

        const auto bytes = text.toStdString();
        const bool written = ::write (fd, bytes.data(), bytes.size()) == static_cast<ssize_t> (bytes.size());
        return (::close (fd) == 0) && written;
       #endif
    }
}

/** Two threads serve one client: the connection thread reads, the writer sends
    what send*() queued. send*() therefore never waits for the network. */
struct BodyServer::State
{
    explicit State (Callbacks c) : callbacks (std::move (c)) {}

    Callbacks callbacks;
    std::unique_ptr<juce::StreamingSocket> listener;
    std::thread thread;
    std::atomic<bool> stopping { false }, running { false }, authenticated { false };
    int boundPort = 0;
    std::string authToken;
    juce::File writtenFile;

    std::mutex outLock;
    std::condition_variable outChanged;
    std::deque<std::vector<std::byte>> outgoing;
    bool writerStopping = false;
    std::atomic<bool> clientFailed { false };
    std::atomic<std::uint64_t> droppedFrames { 0 };

    //==============================================================================
    bool send (Type type, std::vector<std::byte> payload)
    {
        if (! authenticated || payload.empty())
            return false;

        {
            const std::lock_guard<std::mutex> l (outLock);
            if (! authenticated)
                return false;

            if (outgoing.size() >= maxQueuedFrames)
            {
                droppedFrames.fetch_add (1, std::memory_order_relaxed);
                return false;
            }
            const auto now = static_cast<std::uint64_t> (std::chrono::duration_cast<std::chrono::nanoseconds> (Clock::now().time_since_epoch()).count());
            outgoing.push_back (encode (Frame { { type, 0, now }, std::move (payload) }));
        }
        outChanged.notify_one();
        return true;
    }

    bool writeAll (juce::StreamingSocket& socket, const std::vector<std::byte>& bytes)
    {
        std::size_t sent = 0;
        auto lastProgress = Clock::now();

        while (sent < bytes.size())
        {
            if (stopping || clientFailed)
                return false;

            // Reading leaves the socket non-blocking: a full send buffer returns at once.
            const auto n = socket.write (bytes.data() + sent, static_cast<int> (bytes.size() - sent));
            if (n > 0)
            {
                sent += static_cast<std::size_t> (n);
                lastProgress = Clock::now();
                continue;
            }
            if (Clock::now() - lastProgress > writeTimeout)
                return false;
            std::this_thread::sleep_for (std::chrono::milliseconds (2));
        }
        return true;
    }

    void writeLoop (juce::StreamingSocket& socket)
    {
        for (;;)
        {
            std::vector<std::byte> bytes;
            {
                std::unique_lock<std::mutex> l (outLock);
                outChanged.wait (l, [this] { return writerStopping || ! outgoing.empty(); });
                if (writerStopping)
                    return;
                bytes = std::move (outgoing.front());
                outgoing.pop_front();
            }

            if (! writeAll (socket, bytes))
            {
                clientFailed = true;   // the connection thread sees it within one poll
                return;
            }
        }
    }

    //==============================================================================
    bool readExact (juce::StreamingSocket& socket, std::byte* destination, std::size_t size, Clock::time_point deadline)
    {
        std::size_t done = 0;
        while (done < size)
        {
            if (stopping || clientFailed || Clock::now() >= deadline)
                return false;

            const auto ready = socket.waitUntilReady (true, pollMs);
            if (ready < 0)
                return false;
            if (ready == 0)
                continue;

            const auto n = socket.read (destination + done, static_cast<int> (size - done), false);
            if (n <= 0)
                return false;   // closed by the brain
            done += static_cast<std::size_t> (n);
        }
        return true;
    }

    bool receiveFrame (juce::StreamingSocket& socket, Frame& frame, Clock::time_point deadline)
    {
        constexpr std::size_t headerBytes = 20;
        std::vector<std::byte> bytes (headerBytes);
        if (! readExact (socket, bytes.data(), headerBytes, deadline))
            return false;

        std::uint32_t length = 0;
        for (std::size_t i = 0; i < 4; ++i)
            length |= std::to_integer<std::uint32_t> (bytes[8 + i]) << (8 * i);
        if (length > maxPayloadBytes)
            return false;

        bytes.resize (headerBytes + length);
        return readExact (socket, bytes.data() + headerBytes, length, deadline) && decode (bytes, frame);
    }

    template <typename Message>
    static bool deliver (const Frame& frame, const std::function<void (const Message&)>& callback)
    {
        Message message;
        if (! decodePayload (frame.payload, message))
            return false;
        if (callback)
            callback (message);
        return true;
    }

    /** Returns when the client leaves, breaks the protocol or goes silent. */
    void serve (juce::StreamingSocket& socket)
    {
        Frame frame;
        Hello hello;
        if (! receiveFrame (socket, frame, Clock::now() + helloTimeout) || frame.header.type != Type::hello
             || ! decodePayload (frame.payload, hello) || hello.minimumVersion > protocolVersion || hello.maximumVersion < protocolVersion
             || ! sameToken (hello.token, authToken))
            return;

        if (! writeAll (socket, encode (Frame { { Type::hello, 0, 0 }, encodePayload (VersionReply {}) })))
            return;

        // Only from here on may anything (above all the microphone) be sent.
        {
            const std::lock_guard<std::mutex> l (outLock);
            outgoing.clear();
            writerStopping = false;
            authenticated = true;
        }
        std::thread writer ([this, &socket] { writeLoop (socket); });

        auto lastHeartbeat = Clock::now();
        bool valid = true;
        while (valid && receiveFrame (socket, frame, lastHeartbeat + heartbeatTimeout))
        {
            switch (frame.header.type)
            {
                case Type::heartbeat:    valid = deliver<Heartbeat> (frame, [&] (const Heartbeat&) { lastHeartbeat = Clock::now(); }); break;
                case Type::note:         valid = deliver<ScheduledNote> (frame, callbacks.scheduledNote); break;
                case Type::cancelFuture: valid = deliver<CancelFuture> (frame, callbacks.cancelFuture); break;
                case Type::state:        valid = deliver<aurora::body::State> (frame, callbacks.state); break;
                case Type::userSpeaking: valid = deliver<UserSpeaking> (frame, callbacks.userSpeaking); break;
                case Type::voice:        valid = deliver<Voice> (frame, {}); break;   // checked; playing it comes later
                case Type::beat:         valid = deliver<Beat> (frame, callbacks.beat); break;
                case Type::hello:
                case Type::microphone:
                case Type::transport:    valid = false; break;   // only AURORA sends these
            }
        }

        {
            const std::lock_guard<std::mutex> l (outLock);
            authenticated = false;
            writerStopping = true;
            outgoing.clear();
        }
        clientFailed = true;   // ends a write in progress
        outChanged.notify_all();
        writer.join();
    }

    void run()
    {
        while (! stopping)
        {
            // Never waits in accept(): on Windows closing the socket does not always end that wait.
            const auto ready = listener->waitUntilReady (true, pollMs);
            if (stopping)
                break;
            const std::unique_ptr<juce::StreamingSocket> client (ready > 0 ? listener->waitForNextConnection() : nullptr);
            if (client == nullptr)
            {
                if (ready != 0)
                    std::this_thread::sleep_for (std::chrono::milliseconds (pollMs));
                continue;
            }
            core::keepSocketFromChildren (client->getRawSocketHandle());
            if (! isLoopback (*client))
                continue;

           #if JUCE_MAC
            int one = 1;   // a brain that has gone must not end AURORA with SIGPIPE
            ::setsockopt (client->getRawSocketHandle(), SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof (one));
           #endif

            clientFailed = false;
            serve (*client);
            client->close();
            if (callbacks.disconnected)
                callbacks.disconnected();
        }
    }
};

//==============================================================================
BodyServer::BodyServer (Callbacks callbacks) : state (std::make_unique<State> (std::move (callbacks))) {}
BodyServer::~BodyServer() { stop(); }

juce::File BodyServer::connectionFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("AURORA/body-link.json");
}

bool BodyServer::start (const juce::File& requestedFile, int requestedPort)
{
    auto& s = *state;
    if (s.running)
        return false;

   #if ! (JUCE_WINDOWS || JUCE_MAC)
    std::signal (SIGPIPE, SIG_IGN);   // Linux (tests only) has no per-socket switch
   #endif

    auto listener = std::make_unique<juce::StreamingSocket>();
    if (! listener->createListener (requestedPort, "127.0.0.1"))
        return false;

    core::keepSocketFromChildren (listener->getRawSocketHandle());   // the players AURORA starts must not hold this port
    s.boundPort = listener->getBoundPort();
    s.authToken = (juce::Uuid().toString() + juce::Uuid().toString()).toStdString();

    juce::DynamicObject::Ptr object = new juce::DynamicObject();
    object->setProperty ("port", s.boundPort);
    object->setProperty ("token", juce::String (s.authToken));

    const auto file = requestedFile == juce::File() ? connectionFile() : requestedFile;
    if (! writePrivateFile (file, juce::JSON::toString (juce::var (object.get()), true)))
    {
        s.boundPort = 0;
        s.authToken.clear();
        return false;
    }

    s.writtenFile = file;
    s.listener = std::move (listener);
    s.stopping = false;
    s.running = true;
    s.thread = std::thread ([&s] { s.run(); });
    return true;
}

void BodyServer::stop()
{
    auto& s = *state;
    s.stopping = true;
    if (s.thread.joinable())
        s.thread.join();   // looks at `stopping` every pollMs
    if (s.listener != nullptr)
        s.listener->close();
    s.running = false;

    // Another AURORA window may have written its own port there since.
    if (s.writtenFile != juce::File()
         && juce::JSON::parse (s.writtenFile)["token"].toString().toStdString() == s.authToken)
        s.writtenFile.deleteFile();

    s.writtenFile = juce::File();
    s.listener.reset();
    s.boundPort = 0;
    s.authToken.clear();
}

bool BodyServer::isRunning() const noexcept                { return state->running; }
bool BodyServer::isConnected() const noexcept              { return state->authenticated; }
int BodyServer::port() const noexcept                      { return state->boundPort; }
std::string BodyServer::token() const                      { return state->authToken; }
std::uint64_t BodyServer::droppedFrameCount() const noexcept { return state->droppedFrames; }
bool BodyServer::sendTransport (const Transport& v)        { return state->send (Type::transport, encodePayload (v)); }
bool BodyServer::sendMicrophone (const Microphone& v)      { return state->send (Type::microphone, encodePayload (v)); }
bool BodyServer::sendUserSpeaking (const UserSpeaking& v)  { return state->send (Type::userSpeaking, encodePayload (v)); }
} // namespace aurora::body
