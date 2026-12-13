// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/CloudModel.h"

#include <algorithm>
#include <ctime>
#include <limits>

namespace aurora::agent::cloud
{

using core::Result;

Json CloudUsage::toJson() const
{
    return { { "month", month }, { "requests", requests },
             { "input_tokens", inputTokens }, { "output_tokens", outputTokens } };
}

const std::vector<std::string>& selectableModels()
{
    static const std::vector<std::string> models { "claude-opus-5-5", "claude-sonnet-5-5", "claude-haiku-5-5" };
    return models;
}

bool CloudUsage::fromJson (const Json& j, CloudUsage& out)
{
    if (! j.is_object())
        return false;

    const auto readCount = [&j] (const char* key, std::int64_t max, std::int64_t& value)
    {
        const auto it = j.find (key);
        if (it == j.end() || ! it->is_number_integer())
            return false;
        if (it->is_number_unsigned())
        {
            if (it->get<std::uint64_t>() > static_cast<std::uint64_t> (max))
                return false;
            value = static_cast<std::int64_t> (it->get<std::uint64_t>());
            return true;
        }
        value = it->get<std::int64_t>();
        return value >= 0 && value <= max;
    };

    const auto month = j.find ("month");
    if (month == j.end() || ! month->is_string() || month->get_ref<const std::string&>().size() != 7)
        return false;

    std::int64_t requests = 0, inputTokens = 0, outputTokens = 0;
    if (! readCount ("requests", 1000000000, requests)
        || ! readCount ("input_tokens", std::numeric_limits<std::int64_t>::max() / 2, inputTokens)
        || ! readCount ("output_tokens", std::numeric_limits<std::int64_t>::max() / 2, outputTokens))
        return false;

    out.month = month->get<std::string>();
    out.requests = static_cast<int> (requests);
    out.inputTokens = inputTokens;
    out.outputTokens = outputTokens;
    return true;
}

CloudUsage CloudUsage::usedUpFor (const std::string& month)
{
    CloudUsage u;
    u.month = month;
    u.requests = CloudSettings::maxMonthlyRequestLimit;   // at least any limit the user can set
    return u;
}

CloudUsage CloudUsage::forMonth (const std::string& currentMonthText) const
{
    if (month == currentMonthText)
        return *this;

    CloudUsage fresh;
    fresh.month = currentMonthText;
    return fresh;
}

std::string currentMonth()
{
    const auto now = std::time (nullptr);
    std::tm local {};
   #if defined (_WIN32)
    localtime_s (&local, &now);
   #else
    localtime_r (&now, &local);
   #endif
    char text[16] {};
    std::strftime (text, sizeof (text), "%Y-%m", &local);
    return text;
}

Result reserveRequest (CloudUsage& usage, const CloudSettings& settings, const std::string& month)
{
    usage = usage.forMonth (month);

    if (! settings.enabled)
        return Result::fail ("The cloud model is switched off");
    if (settings.apiKey.empty())
        return Result::fail ("No API key for the cloud model");
    if (usage.requests >= settings.monthlyRequestLimit)
        return Result::fail ("This month's cloud limit (" + std::to_string (settings.monthlyRequestLimit)
                             + " requests) is used up; raise it in AI Studio or wait for next month");

    ++usage.requests;
    return Result::ok();
}

void recordTokens (CloudUsage& usage, std::int64_t inputTokens, std::int64_t outputTokens)
{
    usage.inputTokens += std::max<std::int64_t> (0, inputTokens);
    usage.outputTokens += std::max<std::int64_t> (0, outputTokens);
}

namespace
{
    /** Models that take the server-side refusal fallback (Claude API docs). */
    bool takesRefusalFallback (const std::string& model)
    {
        for (const char* m : { "claude-opus-5-5", "claude-opus-5", "claude-sonnet-5-5", "claude-fable-5-1", "claude-fable-5-2" })
            if (model == m)
                return true;
        return false;
    }
}

HttpRequest buildAnthropicRequest (const CloudSettings& settings, const std::string& systemPrompt,
                                   const std::string& sentence, const std::string& url)
{
    Json body = {
        { "model", settings.model },
        { "max_tokens", 16000 },
        // A plan is a small, simple answer: low effort keeps the thinking (and the bill) short.
        { "output_config", { { "effort", "low" } } },
        { "system", systemPrompt },
        { "messages", Json::array ({ { { "role", "user" }, { "content", sentence } } }) }
    };

    HttpRequest request;
    request.url = url;
    request.headers = { { "content-type", "application/json" },
                        { "x-api-key", settings.apiKey },
                        { "anthropic-version", anthropicVersion } };

    if (takesRefusalFallback (settings.model))
    {
        body["fallbacks"] = "default";
        request.headers.emplace_back ("anthropic-beta", "server-side-fallback-2026-07-01");
    }

    request.body = body.dump();
    return request;
}

Result readAnthropicResponse (int httpStatus, const std::string& body, CloudAnswer& out)
{
    Json j;
    try
    {
        j = Json::parse (body);
    }
    catch (const Json::parse_error&)
    {
        j = nullptr;
    }

    if (httpStatus != 200)
    {
        switch (httpStatus)
        {
            case 0:   return Result::fail ("Could not reach the cloud model (no internet connection?)");
            case 401: return Result::fail ("The cloud model refused the API key; check it in AI Studio");
            case 403: return Result::fail ("This API key may not use the cloud model");
            case 404: return Result::fail ("The cloud model name is not known to the provider");
            case 413: return Result::fail ("The request was too large for the cloud model");
            case 429: return Result::fail ("The cloud model is rate-limited right now; try again in a minute");
            case 529: return Result::fail ("The cloud model is overloaded right now; try again later");
            default: break;
        }

        // 400 for "no credit" and similar: the provider's own short message is safe to show.
        if (j.is_object() && j.contains ("error") && j["error"].is_object() && j["error"].contains ("message")
            && j["error"]["message"].is_string())
        {
            auto message = j["error"]["message"].get<std::string>();
            if (message.size() > 200)
                message = message.substr (0, 200) + "...";
            return Result::fail ("The cloud model answered with an error: " + message);
        }

        return Result::fail ("The cloud model answered with an error (HTTP " + std::to_string (httpStatus) + ")");
    }

    if (! j.is_object() || ! j.contains ("content") || ! j["content"].is_array())
        return Result::fail ("The cloud model's answer could not be read");

    const auto stopReason = j.value ("stop_reason", std::string());
    if (stopReason == "refusal")
        return Result::fail ("The cloud model declined this request");
    if (stopReason == "max_tokens")
        return Result::fail ("The cloud model's answer was cut off");

    CloudAnswer answer;
    for (const auto& block : j["content"])
        if (block.is_object() && block.value ("type", std::string()) == "text" && block.contains ("text") && block["text"].is_string())
            answer.text += block["text"].get<std::string>();

    if (auto usage = j.find ("usage"); usage != j.end() && usage->is_object())
    {
        answer.inputTokens = usage->value ("input_tokens", std::int64_t (0));
        answer.outputTokens = usage->value ("output_tokens", std::int64_t (0));
    }

    if (answer.text.empty())
        return Result::fail ("The cloud model gave an empty answer");

    out = std::move (answer);
    return Result::ok();
}

} // namespace aurora::agent::cloud
