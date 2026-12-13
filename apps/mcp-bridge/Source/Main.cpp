// SPDX-License-Identifier: AGPL-3.0-only
// aurora-mcp: MCP stdio server that forwards to the running AURORA (see McpBridge.h).

#include "McpBridge.h"

#include <iostream>

#ifdef _WIN32
 #include <fcntl.h>
 #include <io.h>
 #include <stdio.h>
#endif

int main()
{
   #ifdef _WIN32
    // MCP lines end in "\n"; text mode would turn them into "\r\n".
    _setmode (_fileno (stdin), _O_BINARY);
    _setmode (_fileno (stdout), _O_BINARY);
   #endif

    std::ios::sync_with_stdio (false);

    aurora::mcpbridge::BridgeOptions options;
    options.connectionFile = aurora::mcpbridge::defaultConnectionFile();

    return aurora::mcpbridge::runBridge (std::cin, std::cout, std::cerr, options);
}
