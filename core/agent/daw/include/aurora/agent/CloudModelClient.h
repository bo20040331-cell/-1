// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/CloudModel.h"

#include <atomic>

namespace aurora::agent::cloud
{

/** Sends one HttpRequest (POST) and waits for the answer (M6e). Blocking:
    call it on a background thread, never on the message or audio thread.
    `cancel` is checked while the answer is read; a cancelled call fails.
    Returns ok with the status in `httpStatus` (0 when nothing came back:
    no connection) and the body in `body`. */
core::Result postJson (const HttpRequest&, int timeoutMs, const std::atomic<bool>* cancel,
                       int& httpStatus, std::string& body);

/** The same as a GET without a body (WebLookup). Follows no redirect. */
core::Result getText (const HttpRequest&, int timeoutMs, const std::atomic<bool>* cancel,
                      int& httpStatus, std::string& body);

/** Sends the plan request and reads the answer (the caller turns its text into a Plan with llm::parsePlanOutput). */
core::Result askForPlan (const CloudSettings&, const std::string& systemPrompt, const std::string& sentence,
                         const std::atomic<bool>* cancel, CloudAnswer& answer,
                         const std::string& url = anthropicMessagesUrl);

} // namespace aurora::agent::cloud
