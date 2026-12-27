// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <filesystem>
#include <cstddef>
#include <iosfwd>
#include <string>

namespace aurora::mcpbridge
{

/** `aurora-mcp`: the program an MCP client (Claude Desktop, OpenCode, ...)
    starts. It speaks MCP over stdin/stdout (one JSON-RPC message per line)
    and forwards every line, both ways, to the running AURORA over a local
    TCP connection (port and token from AURORA's connection file, see
    aurora::agent::McpSocketServer). Plain C++ and the OS socket API, so it
    is a tiny program without JUCE.

    - If AURORA is not running (or MCP is off in AI Studio), each request is
      answered with an error saying so; the next request tries again.
    - When AURORA was started again, it comes back and introduces the client
      by itself, so the user sees the AI there without asking it something.
    - A message longer than maxLineBytes is not forwarded (error -32600).
    - After notifications/cancelled no answer is awaited for that request.
    - When stdin ends, it waits (up to `drainSeconds`) for answers still
      owed, then exits. */
struct BridgeOptions
{
    std::filesystem::path connectionFile;
    int comeBackMs = 3000;    ///< how often to look for an AURORA that was started again
    int drainSeconds = 600;   ///< a change can wait for the user's Apply this long
    std::size_t maxLineBytes = 1 << 20;   ///< longer messages are skipped and answered with an error (same limit as AURORA)
};

/** Runs until `in` ends. Returns the process exit code (0). */
int runBridge (std::istream& in, std::ostream& out, std::ostream& log, const BridgeOptions&);

/** The connection file AURORA writes: <user app data>/AURORA/mcp.json, the
    same folder as JUCE's userApplicationDataDirectory (%APPDATA% on Windows,
    ~/Library on macOS, ~/.config on Linux). Env AURORA_MCP_CONNECTION_FILE overrides it. */
std::filesystem::path defaultConnectionFile();

/** The error line sent for a request while AURORA cannot be reached. */
std::string notRunningReply (const std::string& requestLine);

} // namespace aurora::mcpbridge
