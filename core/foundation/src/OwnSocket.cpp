// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/core/OwnSocket.h"

#ifdef _WIN32
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <fcntl.h>
#endif

namespace aurora::core
{

bool keepSocketFromChildren (std::intptr_t rawSocketHandle) noexcept
{
   #ifdef _WIN32
    return SetHandleInformation (reinterpret_cast<HANDLE> (rawSocketHandle), HANDLE_FLAG_INHERIT, 0) != 0;
   #else
    return ::fcntl (static_cast<int> (rawSocketHandle), F_SETFD, FD_CLOEXEC) == 0;
   #endif
}

} // namespace aurora::core
