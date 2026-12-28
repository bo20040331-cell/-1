// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"

#include <atomic>
#include <functional>
#include <string>

namespace aurora::agent::brain
{

/** Sends one line to Aurora's brain program (BrainTalk.h) on 127.0.0.1 and waits
    for its line. Blocking: background thread only. `cancel` is looked at ten
    times a second; a cancelled call fails.
    @param early called (on this thread) with the words of a line {"saying": "..."}: the
    first sentence of an answer that is still being written. Such lines are not the answer. */
core::Result ask (int port, const std::string& line, int timeoutMs, const std::atomic<bool>* cancel, std::string& answerLine,
                  std::size_t longestAnswer = 256 * 1024, const std::function<void (const std::string&)>& early = {});

} // namespace aurora::agent::brain
