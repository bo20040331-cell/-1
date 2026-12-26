// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/McpSocketServer.h"

#include "aurora/core/OwnSocket.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#if ! JUCE_WINDOWS
 #include <csignal>
 #include <fcntl.h>
 #include <sys/socket.h>
 #include <sys/stat.h>
 #include <unistd.h>
#endif

namespace aurora::agent
{

using core::Result;

namespace
{
    constexpr int pollMs = 100;
    constexpr juce::uint32 authTimeoutMs = 5000;
    constexpr int writeTimeoutMs = 3000;   ///< a client that reads nothing this long is dropped
    constexpr int writeChunkBytes = 1024;

    /** One connected client: its socket, the thread that reads it and the
        thread that writes to it. Replies are queued by the message thread and
        written by the writer, so a client that stops reading can never block
        AURORA's user interface; it is disconnected instead. */
    struct Connection
    {
        std::unique_ptr<juce::StreamingSocket> socket;
        std::uint64_t session = 0;
        std::atomic<bool> finished { false };
        std::atomic<int> queuedMessages { 0 };   ///< handed to the message thread, not yet handled
        std::thread reader, writer;

        std::mutex outLock;
        std::condition_variable outChanged;
        std::deque<std::string> outgoing;
        std::size_t outgoingBytes = 0;

        /** Queues one line for the writer (any thread). Too much unread output: disconnected. */
        void writeLine (const std::string& text)
        {
            {
                const std::lock_guard<std::mutex> l (outLock);
                if (finished)
                    return;

                if (outgoingBytes + text.size() + 1 > McpSocketServer::maxQueuedReplyBytes)
                {
                    finished = true;
                }
                else
                {
                    outgoing.push_back (text + "\n");
                    outgoingBytes += text.size() + 1;
                }
            }
            outChanged.notify_all();
        }

        void finish()
        {
            {
                const std::lock_guard<std::mutex> l (outLock);
                finished = true;
            }
            outChanged.notify_all();
        }

        /** Writes queued lines until finished. Never closes the socket (the reader does). */
        void writeLoop()
        {
            for (;;)
            {
                std::string line;
                {
                    std::unique_lock<std::mutex> l (outLock);
                    outChanged.wait (l, [this] { return finished || ! outgoing.empty(); });
                    if (outgoing.empty())
                        return;   // finished: lines still queued are dropped below anyway
                    line = std::move (outgoing.front());
                    outgoing.pop_front();
                    outgoingBytes -= line.size();
                }

                if (! writeAll (line))
                {
                    finish();
                    return;
                }
            }
        }

        /** The reader's reads leave the socket non-blocking, so a full send
            buffer makes write() return at once; we retry in small chunks and
            give up when nothing could be sent for writeTimeoutMs. */
        bool writeAll (const std::string& line)
        {
            std::size_t sent = 0;
            auto lastProgress = std::chrono::steady_clock::now();

            while (sent < line.size())
            {
                if (finished)
                    return false;

                const auto size = static_cast<int> (std::min<std::size_t> (writeChunkBytes, line.size() - sent));
                const auto n = socket->write (line.data() + sent, size);

                if (n > 0)
                {
                    sent += static_cast<std::size_t> (n);
                    lastProgress = std::chrono::steady_clock::now();
                    continue;
                }

                if (std::chrono::steady_clock::now() - lastProgress > std::chrono::milliseconds (writeTimeoutMs))
                    return false;

                std::this_thread::sleep_for (std::chrono::milliseconds (5));
            }
            return true;
        }
    };
}

struct McpSocketServer::State
{
    State (McpServer& m, Dispatcher d) : mcp (m), dispatch (std::move (d)) {}

    McpServer& mcp;
    Dispatcher dispatch;

    mutable std::mutex lock;
    std::unique_ptr<juce::StreamingSocket> listener;
    std::thread acceptThread;
    std::vector<std::shared_ptr<Connection>> connections;
    std::atomic<bool> stopping { false };
    std::uint64_t nextSession = 1;
    bool running = false;
    int port = 0;
    std::string token;
    juce::File writtenFile;

    /** Kept alive by the server; dispatched lambdas only hold a weak_ptr, so a
        message that arrives after the server is gone is dropped. */
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);

    void acceptLoop()
    {
        while (! stopping)
        {
            // Never waits in accept(): on Windows closing the socket does not always end that wait.
            const auto ready = listener->waitUntilReady (true, pollMs);
            if (stopping)
                break;
            if (ready == 0)
                continue;

            std::unique_ptr<juce::StreamingSocket> client (ready > 0 ? listener->waitForNextConnection() : nullptr);
            if (client == nullptr)
            {
                std::this_thread::sleep_for (std::chrono::milliseconds (pollMs));
                continue;
            }
            core::keepSocketFromChildren (client->getRawSocketHandle());

            auto connection = std::make_shared<Connection>();
            connection->socket = std::move (client);

           #if JUCE_MAC
            // A write to a client that has gone must not kill AURORA with SIGPIPE.
            int one = 1;
            ::setsockopt (connection->socket->getRawSocketHandle(), SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof (one));
           #endif

            const std::lock_guard<std::mutex> l (lock);
            pruneFinished();
            connection->session = nextSession++;
            connection->writer = std::thread ([connection] { connection->writeLoop(); });
            connection->reader = std::thread ([this, connection] { readLoop (connection); });
            connections.push_back (std::move (connection));
        }
    }

    /** Joins and forgets clients that have gone. Caller holds `lock`. */
    void pruneFinished()
    {
        for (auto it = connections.begin(); it != connections.end();)
        {
            if ((*it)->finished)
            {
                if ((*it)->reader.joinable())
                    (*it)->reader.join();   // the reader joins the writer
                it = connections.erase (it);
            }
            else
            {
                ++it;
            }
        }
    }

    void readLoop (std::shared_ptr<Connection> connection)
    {
        auto& socket = *connection->socket;
        std::string buffer;
        bool authenticated = false;
        const auto startMs = juce::Time::getMillisecondCounter();
        char chunk[4096];

        while (! stopping && ! connection->finished)
        {
            if (! authenticated && juce::Time::getMillisecondCounter() - startMs > authTimeoutMs)
                break;

            const auto ready = socket.waitUntilReady (true, pollMs);
            if (ready < 0)
                break;
            if (ready == 0)
                continue;

            const auto n = socket.read (chunk, static_cast<int> (sizeof (chunk)), false);
            if (n <= 0)
                break;   // closed by the client

            buffer.append (chunk, static_cast<std::size_t> (n));

            bool tooLong = false;

            for (auto newline = buffer.find ('\n'); newline != std::string::npos; newline = buffer.find ('\n'))
            {
                if (newline > maxLineBytes)
                {
                    tooLong = true;
                    break;
                }

                auto line = buffer.substr (0, newline);
                buffer.erase (0, newline + 1);

                if (! line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.empty())
                    continue;

                if (! authenticated)
                {
                    if (! isValidAuth (line))
                    {
                        connection->writeLine (R"({"jsonrpc":"2.0","id":null,"error":{"code":-32001,"message":"Not authorised"}})");
                        flushThenFinish (*connection);
                        break;
                    }
                    authenticated = true;
                    continue;
                }

                // A client that sends faster than AURORA handles its messages is dropped.
                if (connection->queuedMessages.load() >= static_cast<int> (maxQueuedMessages))
                {
                    connection->finish();
                    break;
                }

                deliver (line, connection);
            }

            if (tooLong || buffer.size() > maxLineBytes)
                break;   // over-long line, complete or not: disconnected
        }

        // Closing tells the client (aurora-mcp) that this side is done; replies
        // still on their way from the message thread are dropped.
        connection->finish();
        if (connection->writer.joinable())
            connection->writer.join();   // returns within writeTimeoutMs
        connection->socket->close();

        if (authenticated)
            dispatchSessionClosed (connection->session);
    }

    /** Lets the writer send what is queued (the refusal), briefly, then finishes. */
    static void flushThenFinish (Connection& connection)
    {
        for (int i = 0; i < 20; ++i)
        {
            {
                const std::lock_guard<std::mutex> l (connection.outLock);
                if (connection.outgoing.empty())
                    break;
            }
            std::this_thread::sleep_for (std::chrono::milliseconds (10));
        }
        connection.finish();
    }

    /** The client's changes still waiting for the user are withdrawn. */
    void dispatchSessionClosed (std::uint64_t session)
    {
        std::weak_ptr<bool> aliveFlag = alive;
        auto* server = &mcp;
        dispatch ([aliveFlag, server, session]
        {
            if (! aliveFlag.expired())
                server->closeSession (session);
        });
    }

    bool isValidAuth (const std::string& line) const
    {
        try
        {
            const auto j = Json::parse (line);
            return j.is_object() && j.contains ("auth") && j.at ("auth").is_string() && j.at ("auth").get<std::string>() == token;
        }
        catch (const Json::exception&)
        {
            return false;
        }
    }

    void deliver (const std::string& line, const std::shared_ptr<Connection>& connection)
    {
        std::weak_ptr<bool> aliveFlag = alive;
        std::weak_ptr<Connection> weakConnection = connection;
        auto* server = &mcp;
        const auto session = connection->session;

        ++connection->queuedMessages;

        dispatch ([aliveFlag, weakConnection, server, line, session]
        {
            if (auto c = weakConnection.lock())
                --c->queuedMessages;

            if (aliveFlag.expired())
                return;

            server->handleLine (line, [weakConnection] (const Json& reply)
            {
                if (auto c = weakConnection.lock())
                    c->writeLine (reply.dump (-1, ' ', false, Json::error_handler_t::replace));
            }, session);
        });
    }
};

//==============================================================================
namespace
{
    /** Writes the connection file so that only this user can read it (the
        token lets a program control AURORA). On Windows the file is in the
        user's own %APPDATA%, which other users cannot read. */
    Result writePrivateFile (const juce::File& file, const std::string& text)
    {
        const auto failed = [&file] { return Result::fail ("Could not write " + file.getFullPathName().toStdString()); };

        if (! file.getParentDirectory().createDirectory())
            return failed();

       #if JUCE_WINDOWS
        if (! file.replaceWithText (juce::String::fromUTF8 (text.c_str())))
            return failed();
       #else
        // Created with owner-only permissions from the start; an existing
        // file is removed first so its old permissions do not carry over.
        const auto path = file.getFullPathName().toStdString();
        ::unlink (path.c_str());

        const int fd = ::open (path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_TRUNC | O_CLOEXEC, S_IRUSR | S_IWUSR);
        if (fd < 0)
            return failed();

        bool ok = ::fchmod (fd, S_IRUSR | S_IWUSR) == 0;   // in case the umask or file system changed it

        std::size_t written = 0;
        while (ok && written < text.size())
        {
            const auto n = ::write (fd, text.data() + written, text.size() - written);
            ok = n > 0;
            if (ok)
                written += static_cast<std::size_t> (n);
        }

        ok = (::close (fd) == 0) && ok;
        if (! ok)
        {
            ::unlink (path.c_str());
            return failed();
        }
       #endif

        return Result::ok();
    }
}

McpSocketServer::McpSocketServer (McpServer& server, Dispatcher dispatcher)
    : state (std::make_shared<State> (server, std::move (dispatcher)))
{
}

McpSocketServer::~McpSocketServer()
{
    stop();
}

juce::File McpSocketServer::connectionFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("AURORA")
               .getChildFile ("mcp.json");
}

Result McpSocketServer::start (const juce::File& fileToWrite, int requestedPort)
{
    auto& s = *state;

    if (isRunning())
        return Result::fail ("The MCP server is already running");

   #if JUCE_LINUX
    // Linux has no SO_NOSIGPIPE: a write to a client that has gone must not kill AURORA.
    std::signal (SIGPIPE, SIG_IGN);
   #endif

    auto listener = std::make_unique<juce::StreamingSocket>();
    if (! listener->createListener (requestedPort, "127.0.0.1"))
        return Result::fail ("Could not open a local port for MCP clients");
    core::keepSocketFromChildren (listener->getRawSocketHandle());   // the players AURORA starts must not hold this port

    const auto port = listener->getBoundPort();
    const auto token = (juce::Uuid().toString() + juce::Uuid().toString()).toStdString();

    if (fileToWrite != juce::File())
    {
        const Json info = { { "port", port }, { "token", token } };

        if (auto r = writePrivateFile (fileToWrite, info.dump (2)); r.failed())
            return r;
    }

    {
        const std::lock_guard<std::mutex> l (s.lock);
        s.listener = std::move (listener);
        s.port = port;
        s.token = token;
        s.writtenFile = fileToWrite;
        s.stopping = false;
        s.running = true;
    }

    s.acceptThread = std::thread ([&s] { s.acceptLoop(); });
    return Result::ok();
}

void McpSocketServer::stop()
{
    auto& s = *state;

    {
        const std::lock_guard<std::mutex> l (s.lock);
        if (! s.running)
            return;
        s.stopping = true;
    }

    // First of all nobody new is sent to this port.
    if (s.writtenFile != juce::File())
        s.writtenFile.deleteFile();

    if (s.acceptThread.joinable())
        s.acceptThread.join();   // looks at `stopping` every pollMs
    s.listener->close();

    std::vector<std::shared_ptr<Connection>> connections;
    {
        const std::lock_guard<std::mutex> l (s.lock);
        connections.swap (s.connections);
    }

    for (auto& c : connections)
    {
        if (c->reader.joinable())
            c->reader.join();   // readers poll `stopping` every pollMs and close their socket
    }

    const std::lock_guard<std::mutex> l (s.lock);
    s.listener.reset();
    s.writtenFile = juce::File();
    s.running = false;
    s.port = 0;
    s.token.clear();
    s.alive = std::make_shared<bool> (true);   // messages still queued for the old clients are dropped
}

bool McpSocketServer::isRunning() const
{
    const std::lock_guard<std::mutex> l (state->lock);
    return state->running;
}

int McpSocketServer::getPort() const
{
    const std::lock_guard<std::mutex> l (state->lock);
    return state->port;
}

std::string McpSocketServer::getToken() const
{
    const std::lock_guard<std::mutex> l (state->lock);
    return state->token;
}

int McpSocketServer::getNumClients() const
{
    const std::lock_guard<std::mutex> l (state->lock);
    int n = 0;
    for (const auto& c : state->connections)
        if (! c->finished)
            ++n;
    return n;
}

} // namespace aurora::agent
