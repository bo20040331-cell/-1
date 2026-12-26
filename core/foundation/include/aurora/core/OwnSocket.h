// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cstdint>

namespace aurora::core
{

/** Keeps a socket out of the programs AURORA starts.

    A program that inherits a listening socket keeps the port open after
    AURORA closed it: others still connect there and nobody ever answers, and
    on Windows AURORA's own accept() does not return. Call it right after a
    socket was made or accepted.
    @returns false when the system refused */
bool keepSocketFromChildren (std::intptr_t rawSocketHandle) noexcept;

} // namespace aurora::core
