// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"

#include <atomic>
#include <string>

namespace aurora::agent::brain
{

/** Sends one line to Aurora's brain program (BrainTalk.h) on 127.0.0.1 and waits
    for its line. Blocking: background thread only. `cancel` is looked at ten
    times a second; a cancelled call fails. */
core::Result ask (int port, const std::string& line, int timeoutMs, const std::atomic<bool>* cancel, std::string& answerLine,
                  std::size_t longestAnswer = 256 * 1024);

} // namespace aurora::agent::brain
