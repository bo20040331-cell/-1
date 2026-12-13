// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/ToolRegistry.h"

#include <cstdint>
#include <string>
#include <vector>

namespace aurora::agent::cloud
{

/** The third tier of the assistant (M6e): when neither the built-in rules nor
    the local model understand a request, it can go to a cloud model with the
    user's own API key. Plain C++ here (request, answer, monthly limit), so it
    is tested without a network; the HTTPS call is CloudModelClient in
    core/agent/daw.

    What is sent: the system prompt (AURORA's tools and get_project's summary:
    tempo, time signature, track names/kinds/flags, clip counts) and the
    sentence. Never audio, file paths or the API key anywhere but the header. */

/** The user's settings. Stored on this computer only (Assistant.settings). */
struct CloudSettings
{
    bool enabled = false;
    std::string apiKey;                       ///< the user's own Anthropic API key
    std::string model = "claude-opus-5-5";
    int monthlyRequestLimit = 100;            ///< 0 = no cloud requests at all

    static constexpr int maxMonthlyRequestLimit = 10000;

    bool isUsable() const noexcept            { return enabled && ! apiKey.empty() && monthlyRequestLimit > 0; }
};

/** The models the user can pick in AI Studio, the default first. */
const std::vector<std::string>& selectableModels();

/** Requests sent in one calendar month ("YYYY-MM"); starts again each month. */
struct CloudUsage
{
    std::string month;
    int requests = 0;
    std::int64_t inputTokens = 0;
    std::int64_t outputTokens = 0;

    Json toJson() const;

    /** Reads a saved record. False for anything malformed (wrong types,
        negative or out-of-range numbers, no month): the caller must then NOT
        treat it as "nothing used" (see usedUpFor). Never throws. */
    static bool fromJson (const Json&, CloudUsage& out);

    /** A record that counts this month as used up: what a damaged record
        becomes, so a broken file can never give a fresh monthly allowance. */
    static CloudUsage usedUpFor (const std::string& month);

    /** The usage for `currentMonth`: this one, or zero if it is from another month. */
    CloudUsage forMonth (const std::string& currentMonth) const;
};

/** "YYYY-MM" in local time. */
std::string currentMonth();

/** Fails, with a message for the user, when this month's limit is used up.
    Otherwise counts the request (before it is sent, so a request that fails
    halfway still counts: the provider may have charged for it). */
core::Result reserveRequest (CloudUsage&, const CloudSettings&, const std::string& month);

/** Adds the tokens the provider reported. */
void recordTokens (CloudUsage&, std::int64_t inputTokens, std::int64_t outputTokens);

/** One HTTPS request, described without any network code. */
struct HttpRequest
{
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
};

inline constexpr const char* anthropicMessagesUrl = "https://api.anthropic.com/v1/messages";
inline constexpr const char* anthropicVersion = "2026-10-21";

/** A Messages API request for a plan. `url` is normally anthropicMessagesUrl
    (tests point it at a local server). */
HttpRequest buildAnthropicRequest (const CloudSettings&, const std::string& systemPrompt,
                                   const std::string& sentence, const std::string& url = anthropicMessagesUrl);

/** What the cloud model answered. */
struct CloudAnswer
{
    std::string text;                 ///< the answer's text blocks, joined
    std::int64_t inputTokens = 0;
    std::int64_t outputTokens = 0;
};

/** Reads the HTTP status and body. Errors (bad key, no credit, rate limit,
    overloaded, a refusal, a cut-off answer) become a failure with a short
    message for the user; the body is never shown, it could echo the request. */
core::Result readAnthropicResponse (int httpStatus, const std::string& body, CloudAnswer& out);

} // namespace aurora::agent::cloud
