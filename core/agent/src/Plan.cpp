// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/Plan.h"

namespace aurora::agent
{

using core::Result;

Json Plan::toJson() const
{
    Json steps_ = Json::array();

    for (const auto& s : steps)
    {
        Json step = { { "tool", s.tool }, { "arguments", s.arguments } };

        if (! s.explanation.empty())
            step["explanation"] = s.explanation;

        steps_.push_back (std::move (step));
    }

    Json j = { { "summary", summary }, { "steps", std::move (steps_) } };

    if (! request.empty())
        j["request"] = request;

    return j;
}

Result Plan::fromJson (const Json& j, Plan& out)
{
    if (! j.is_object())
        return Result::fail ("A plan must be a JSON object");

    Plan plan;

    const auto readText = [&j] (const char* key, std::string& target) -> Result
    {
        if (! j.contains (key) || j.at (key).is_null())
            return Result::ok();
        if (! j.at (key).is_string())
            return Result::fail (std::string ("Plan \"") + key + "\" must be text");
        target = j.at (key).get<std::string>();
        return Result::ok();
    };

    if (auto r = readText ("summary", plan.summary); r.failed())
        return r;
    if (auto r = readText ("request", plan.request); r.failed())
        return r;

    if (! j.contains ("steps") || ! j.at ("steps").is_array())
        return Result::fail ("A plan needs a \"steps\" list");

    int index = 0;

    for (const auto& s : j.at ("steps"))
    {
        ++index;
        const auto where = "Step " + std::to_string (index);

        if (! s.is_object())
            return Result::fail (where + " must be a JSON object");
        if (! s.contains ("tool") || ! s.at ("tool").is_string() || s.at ("tool").get<std::string>().empty())
            return Result::fail (where + " needs a \"tool\" name");

        PlanStep step;
        step.tool = s.at ("tool").get<std::string>();

        if (s.contains ("arguments") && ! s.at ("arguments").is_null())
        {
            if (! s.at ("arguments").is_object())
                return Result::fail (where + ": \"arguments\" must be a JSON object");
            step.arguments = s.at ("arguments");
        }

        if (s.contains ("explanation") && ! s.at ("explanation").is_null())
        {
            if (! s.at ("explanation").is_string())
                return Result::fail (where + ": \"explanation\" must be text");
            step.explanation = s.at ("explanation").get<std::string>();
        }

        plan.steps.push_back (std::move (step));
    }

    out = std::move (plan);
    return Result::ok();
}

} // namespace aurora::agent
