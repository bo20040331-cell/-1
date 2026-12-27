// SPDX-License-Identifier: AGPL-3.0-only
#include "McpBridge.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <istream>
#include <mutex>
#include <ostream>
#include <set>
#include <thread>

#ifdef _WIN32
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <winsock2.h>
 #include <ws2tcpip.h>
 using SocketHandle = SOCKET;
 static constexpr SocketHandle invalidSocket = INVALID_SOCKET;
#else
 #include <arpa/inet.h>
 #include <netinet/in.h>
 #include <sys/socket.h>
 #include <unistd.h>
 using SocketHandle = int;
 static constexpr SocketHandle invalidSocket = -1;
#endif

namespace aurora::mcpbridge
{

using Json = nlohmann::json;

namespace
{
    //==============================================================================
    // A minimal blocking TCP client for 127.0.0.1.

    struct SocketLibrary
    {
       #ifdef _WIN32
        SocketLibrary()  { WSADATA data; ok = WSAStartup (MAKEWORD (2, 2), &data) == 0; }
        ~SocketLibrary() { if (ok) WSACleanup(); }
        bool ok = false;
       #endif
    };

    void closeSocket (SocketHandle s)
    {
       #ifdef _WIN32
        closesocket (s);
       #else
        ::close (s);
       #endif
    }

    void shutdownBoth (SocketHandle s)
    {
       #ifdef _WIN32
        ::shutdown (s, SD_BOTH);
       #else
        ::shutdown (s, SHUT_RDWR);
       #endif
    }

    SocketHandle connectLocal (int port)
    {
        const auto s = ::socket (AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == invalidSocket)
            return invalidSocket;

       #ifdef __APPLE__
        int one = 1;
        setsockopt (s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof (one));
       #endif

        sockaddr_in address {};
        address.sin_family = AF_INET;
        address.sin_port = htons (static_cast<unsigned short> (port));
        address.sin_addr.s_addr = htonl (INADDR_LOOPBACK);

        if (::connect (s, reinterpret_cast<sockaddr*> (&address), sizeof (address)) != 0)
        {
            closeSocket (s);
            return invalidSocket;
        }
        return s;
    }

    bool sendAll (SocketHandle s, const std::string& data)
    {
       #if defined (MSG_NOSIGNAL)
        constexpr int flags = MSG_NOSIGNAL;
       #else
        constexpr int flags = 0;
       #endif

        std::size_t sent = 0;
        while (sent < data.size())
        {
            const auto n = ::send (s, data.data() + sent, static_cast<int> (data.size() - sent), flags);
            if (n <= 0)
                return false;
            sent += static_cast<std::size_t> (n);
        }
        return true;
    }

    //==============================================================================
    struct ConnectionInfo
    {
        int port = 0;
        std::string token;
    };

    bool readConnectionFile (const std::filesystem::path& file, ConnectionInfo& info)
    {
        std::ifstream stream (file, std::ios::binary);
        if (! stream)
            return false;

        try
        {
            const auto j = Json::parse (stream);
            info.port = j.at ("port").get<int>();
            info.token = j.at ("token").get<std::string>();
            return info.port > 0 && info.port < 65536 && ! info.token.empty();
        }
        catch (const Json::exception&)
        {
            return false;
        }
    }

    /** The id of a request ("1", "\"abc\""), or empty for notifications and junk. */
    std::string requestId (const std::string& line)
    {
        try
        {
            const auto j = Json::parse (line);
            if (j.is_object() && j.contains ("method") && j.contains ("id") && ! j.at ("id").is_null())
                return j.at ("id").dump();
        }
        catch (const Json::exception&) {}
        return {};
    }

    /** The requestId of a notifications/cancelled, or empty. */
    std::string cancelledRequestId (const std::string& line)
    {
        try
        {
            const auto j = Json::parse (line);
            if (j.is_object() && ! j.contains ("id") && j.contains ("method") && j.at ("method") == "notifications/cancelled"
                && j.contains ("params") && j.at ("params").is_object() && j.at ("params").contains ("requestId")
                && ! j.at ("params").at ("requestId").is_null())
                return j.at ("params").at ("requestId").dump();
        }
        catch (const Json::exception&) {}
        return {};
    }

    /** The id of a response, or empty. */
    std::string responseId (const std::string& line)
    {
        try
        {
            const auto j = Json::parse (line);
            if (j.is_object() && ! j.contains ("method") && j.contains ("id") && ! j.at ("id").is_null())
                return j.at ("id").dump();
        }
        catch (const Json::exception&) {}
        return {};
    }

    /** The bridge's own request, never an id of the client. */
    constexpr const char* helloId = "aurora-mcp-hello";

    /** An initialize request again, with the bridge's own id; empty for any other line. */
    std::string helloAgain (const std::string& line)
    {
        try
        {
            auto j = Json::parse (line);
            if (j.is_object() && j.contains ("method") && j.at ("method") == "initialize" && j.contains ("id"))
            {
                j["id"] = helloId;
                return j.dump();
            }
        }
        catch (const Json::exception&) {}
        return {};
    }

    //==============================================================================
    class Bridge
    {
    public:
        Bridge (std::ostream& o, std::ostream& l, const BridgeOptions& opts) : out (o), log (l), options (opts) {}

        ~Bridge() { stopWatching(); disconnect(); }

        /** Comes back to an AURORA that was started again without waiting for the
            AI app to ask for something: otherwise the user sees it missing. */
        void watch()
        {
            watcher = std::thread ([this]
            {
                std::unique_lock<std::mutex> l (watchLock);
                while (! watchEnds.wait_for (l, std::chrono::milliseconds (options.comeBackMs), [this] { return stopWatch; }))
                {
                    l.unlock();
                    comeBack();
                    l.lock();
                }
            });
        }

        void forward (const std::string& line)
        {
            const std::lock_guard<std::mutex> one (lineLock);

            // AURORA may have been started again since the client introduced itself:
            // then the new one has to be told who is there.
            const auto introduction = helloAgain (line);
            if (! connected())
            {
                connect();
                if (introduction.empty() && ! hello.empty() && connected())
                    (void) sendAll (socket, hello + "\n");
            }
            if (! introduction.empty())
                hello = introduction;

            const auto id = requestId (line);

            // A cancelled request gets no answer (MCP): stop waiting for one.
            if (const auto cancelled = cancelledRequestId (line); ! cancelled.empty())
            {
                const std::lock_guard<std::mutex> l (lock);
                owed.erase (cancelled);
                changed.notify_all();
            }

            if (connected())
            {
                if (! id.empty())
                {
                    const std::lock_guard<std::mutex> l (lock);
                    owed.insert (id);
                }

                if (sendAll (socket, line + "\n"))
                    return;

                log << "aurora-mcp: lost the connection to AURORA\n";
                disconnect();

                const std::lock_guard<std::mutex> l (lock);
                owed.erase (id);
            }

            if (! id.empty())
                writeOut (notRunningReply (line));
        }

        /** Writes one line to the client (stdout). */
        void reply (const std::string& line)   { writeOut (line); }

        /** After stdin ended: wait for the answers still owed, then stop. */
        void drain()
        {
            stopWatching();
            std::unique_lock<std::mutex> l (lock);
            changed.wait_for (l, std::chrono::seconds (options.drainSeconds),
                              [this] { return owed.empty() || ! readerRunning; });
            l.unlock();
            disconnect();
        }

    private:
        std::ostream& out;
        std::ostream& log;
        BridgeOptions options;

        std::mutex lock, outLock;
        std::mutex lineLock;   ///< connecting and sending: the client's lines, or coming back
        std::mutex watchLock;
        std::condition_variable watchEnds;
        std::thread watcher;
        bool stopWatch = false;
        std::string deadEnd;   ///< the last port and key that nobody answered
        int skipped = 0;
        std::condition_variable changed;
        std::set<std::string> owed;
        std::string hello;   ///< what to tell an AURORA that was started later; reader thread never touches it
        SocketHandle socket = invalidSocket;
        std::thread reader;
        bool readerRunning = false;

        void stopWatching()
        {
            {
                const std::lock_guard<std::mutex> l (watchLock);
                stopWatch = true;
            }
            watchEnds.notify_all();
            if (watcher.joinable())
                watcher.join();
        }

        void comeBack()
        {
            const std::lock_guard<std::mutex> one (lineLock);
            if (hello.empty() || connected())
                return;

            // Windows takes two seconds to say that a port is closed; a file left by an
            // AURORA that is gone is tried only now and then, so no request waits for it.
            ConnectionInfo info;
            if (! readConnectionFile (options.connectionFile, info))
                return;
            const auto place = std::to_string (info.port) + " " + info.token;
            if (place == deadEnd && ++skipped < 10)
                return;
            skipped = 0;
            connect();
            deadEnd = connected() ? std::string() : place;
            if (connected())
                (void) sendAll (socket, hello + "\n");
        }

        bool connected()
        {
            const std::lock_guard<std::mutex> l (lock);
            return socket != invalidSocket && readerRunning;
        }

        void connect()
        {
            disconnect();

            ConnectionInfo info;
            if (! readConnectionFile (options.connectionFile, info))
                return;

            const auto s = connectLocal (info.port);
            if (s == invalidSocket)
                return;

            if (! sendAll (s, Json ({ { "auth", info.token } }).dump() + "\n"))
            {
                closeSocket (s);
                return;
            }

            const std::lock_guard<std::mutex> l (lock);
            socket = s;
            readerRunning = true;
            reader = std::thread ([this, s] { readLoop (s); });
        }

        void disconnect()
        {
            SocketHandle s = invalidSocket;
            {
                const std::lock_guard<std::mutex> l (lock);
                s = socket;
                socket = invalidSocket;
            }

            if (s != invalidSocket)
                shutdownBoth (s);   // wakes the reader

            if (reader.joinable())
                reader.join();

            if (s != invalidSocket)
                closeSocket (s);
        }

        void readLoop (SocketHandle s)
        {
            std::string buffer;
            char chunk[4096];

            for (;;)
            {
                const auto n = ::recv (s, chunk, static_cast<int> (sizeof (chunk)), 0);
                if (n <= 0)
                    break;

                buffer.append (chunk, static_cast<std::size_t> (n));

                for (auto newline = buffer.find ('\n'); newline != std::string::npos; newline = buffer.find ('\n'))
                {
                    const auto line = buffer.substr (0, newline);
                    buffer.erase (0, newline + 1);

                    if (line.empty())
                        continue;

                    const auto id = responseId (line);
                    if (id == Json (helloId).dump())
                        continue;   // the client did not ask

                    writeOut (line);

                    if (! id.empty())
                    {
                        const std::lock_guard<std::mutex> l (lock);
                        owed.erase (id);
                        changed.notify_all();
                    }
                }
            }

            // AURORA closed the connection: answers still owed will not come.
            std::set<std::string> lost;
            {
                const std::lock_guard<std::mutex> l (lock);
                readerRunning = false;
                lost.swap (owed);
            }

            for (const auto& id : lost)
                writeOut (Json ({ { "jsonrpc", "2.0" }, { "id", Json::parse (id) },
                                  { "error", { { "code", -32000 }, { "message", "AURORA closed the connection before answering" } } } }).dump());

            changed.notify_all();
        }

        void writeOut (const std::string& line)
        {
            const std::lock_guard<std::mutex> l (outLock);
            out << line << '\n';
            out.flush();
        }
    };
}

//==============================================================================
std::string notRunningReply (const std::string& requestLine)
{
    Json id = nullptr;

    try
    {
        const auto j = Json::parse (requestLine);
        if (j.is_object() && j.contains ("id"))
            id = j.at ("id");
    }
    catch (const Json::exception&) {}

    return Json ({ { "jsonrpc", "2.0" }, { "id", id },
                   { "error", { { "code", -32000 },
                                { "message", "AURORA is not running, or MCP is off. Start AURORA and turn on "
                                             "\"Allow AI apps (MCP)\" in the AI Studio workspace." } } } }).dump();
}

std::filesystem::path defaultConnectionFile()
{
   #ifdef _WIN32
    if (const wchar_t* overridden = _wgetenv (L"AURORA_MCP_CONNECTION_FILE"); overridden != nullptr && *overridden != 0)
        return std::filesystem::path (overridden);
   #else
    if (const char* overridden = std::getenv ("AURORA_MCP_CONNECTION_FILE"); overridden != nullptr && *overridden != 0)
        return std::filesystem::path (overridden);
   #endif

   #ifdef _WIN32
    const wchar_t* appData = _wgetenv (L"APPDATA");
    std::filesystem::path base = appData != nullptr ? std::filesystem::path (appData) : std::filesystem::path();
   #elif defined (__APPLE__)
    const char* home = std::getenv ("HOME");
    std::filesystem::path base = std::filesystem::path (home != nullptr ? home : "") / "Library";
   #else
    const char* home = std::getenv ("HOME");
    std::filesystem::path base = std::filesystem::path (home != nullptr ? home : "") / ".config";
   #endif

    return base / "AURORA" / "mcp.json";
}

namespace
{
    enum class LineRead { ok, tooLong, end };

    /** Reads one line of at most `maxBytes` bytes; a longer one is skipped to its end. */
    LineRead readBoundedLine (std::istream& in, std::string& line, std::size_t maxBytes)
    {
        line.clear();
        auto* buffer = in.rdbuf();
        bool tooLong = false;
        bool any = false;

        for (;;)
        {
            const auto c = buffer->sbumpc();
            if (c == std::char_traits<char>::eof())
            {
                in.setstate (std::ios::eofbit);
                if (! any)
                    return LineRead::end;
                break;
            }

            any = true;
            if (c == '\n')
                break;

            if (line.size() >= maxBytes)
                tooLong = true;   // keep reading to the end of the line, keep nothing
            else
                line.push_back (static_cast<char> (c));
        }

        return tooLong ? LineRead::tooLong : LineRead::ok;
    }
}

int runBridge (std::istream& in, std::ostream& out, std::ostream& log, const BridgeOptions& options)
{
    [[maybe_unused]] SocketLibrary sockets;   // WSAStartup on Windows
    Bridge bridge (out, log, options);
    bridge.watch();
    std::string line;

    for (;;)
    {
        const auto read = readBoundedLine (in, line, options.maxLineBytes);
        if (read == LineRead::end)
            break;

        if (read == LineRead::tooLong)
        {
            log << "aurora-mcp: skipped a message longer than " << options.maxLineBytes << " bytes\n";
            bridge.reply (Json ({ { "jsonrpc", "2.0" }, { "id", nullptr },
                                  { "error", { { "code", -32600 }, { "message", "Message too long" } } } }).dump());
            continue;
        }

        if (! line.empty() && line.back() == '\r')
            line.pop_back();

        if (! line.empty())
            bridge.forward (line);
    }

    bridge.drain();
    return 0;
}

} // namespace aurora::mcpbridge
