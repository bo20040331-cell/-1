// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/ToolRegistry.h"

#include <algorithm>
#include <limits>
#include <cmath>
#include <sstream>

namespace aurora::agent
{

using core::Result;

namespace
{
    const char* typeName (ParameterType t)
    {
        switch (t)
        {
            case ParameterType::integer: return "integer";
            case ParameterType::number:  return "number";
            case ParameterType::string:  return "string";
            case ParameterType::boolean: return "boolean";
        }
        return "string";
    }

    std::string formatNumber (double v)
    {
        std::ostringstream s;
        s << v;
        return s.str();
    }

    bool isGiven (const Json& args, const std::string& name)
    {
        return args.contains (name) && ! args.at (name).is_null();
    }
}

Json ToolSpec::inputSchema() const
{
    Json properties = Json::object();
    Json required = Json::array();

    for (const auto& p : parameters)
    {
        Json prop = { { "type", typeName (p.type) } };

        if (! p.description.empty())
            prop["description"] = p.description;
        if (p.minimum)
            prop["minimum"] = *p.minimum;
        if (p.maximum)
            prop["maximum"] = *p.maximum;
        if (! p.allowedValues.empty())
            prop["enum"] = p.allowedValues;

        properties[p.name] = std::move (prop);

        if (p.required)
            required.push_back (p.name);
    }

    Json schema = { { "type", "object" }, { "properties", std::move (properties) }, { "additionalProperties", false } };

    if (! required.empty())
        schema["required"] = std::move (required);

    return schema;
}

//==============================================================================
Result ToolRegistry::add (Tool tool)
{
    if (tool.spec.name.empty())
        return Result::fail ("A tool needs a name");
    if (contains (tool.spec.name))
        return Result::fail ("Tool \"" + tool.spec.name + "\" is already registered");
    const auto functions = static_cast<int> (static_cast<bool> (tool.makeCommand))
                         + static_cast<int> (static_cast<bool> (tool.read))
                         + static_cast<int> (static_cast<bool> (tool.act));
    if (tool.spec.requiresApproval ? (! tool.act || functions != 1)
                                   : (tool.spec.modifiesProject ? (! tool.makeCommand || functions != 1)
                                                                : (! tool.read || functions != 1)))
        return Result::fail ("Tool \"" + tool.spec.name + "\" has no function to run");

    for (const auto& group : tool.spec.oneOf)
        if (group.empty())
            return Result::fail ("Tool \"" + tool.spec.name + "\": a oneOf group is empty");

    for (const auto& group : tool.spec.oneOf)
        for (const auto& name : group)
            if (std::none_of (tool.spec.parameters.begin(), tool.spec.parameters.end(),
                              [&] (const ToolParameter& p) { return p.name == name; }))
                return Result::fail ("Tool \"" + tool.spec.name + "\": oneOf names unknown parameter \"" + name + "\"");

    tools.push_back (std::move (tool));
    return Result::ok();
}

const Tool* ToolRegistry::find (const std::string& name) const
{
    for (const auto& t : tools)
        if (t.spec.name == name)
            return &t;

    return nullptr;
}

std::vector<const ToolSpec*> ToolRegistry::list() const
{
    std::vector<const ToolSpec*> result;
    result.reserve (tools.size());

    for (const auto& t : tools)
        result.push_back (&t.spec);

    return result;
}

Result ToolRegistry::checkArguments (const ToolSpec& spec, const Json& args)
{
    const auto where = [&] (const std::string& param) { return spec.name + ": \"" + param + "\""; };

    if (! args.is_object())
        return Result::fail (spec.name + ": arguments must be a JSON object");

    for (const auto& [key, value] : args.items())
        if (std::none_of (spec.parameters.begin(), spec.parameters.end(),
                          [&key] (const ToolParameter& p) { return p.name == key; }))
            return Result::fail (spec.name + ": unknown argument \"" + key + "\"");

    for (const auto& p : spec.parameters)
    {
        if (! isGiven (args, p.name))
        {
            if (p.required)
                return Result::fail (where (p.name) + " is required");
            continue;
        }

        const auto& v = args.at (p.name);

        switch (p.type)
        {
            case ParameterType::boolean:
                if (! v.is_boolean())
                    return Result::fail (where (p.name) + " must be true or false");
                break;

            case ParameterType::string:
                if (! v.is_string())
                    return Result::fail (where (p.name) + " must be text");
                if (! p.allowedValues.empty()
                    && std::find (p.allowedValues.begin(), p.allowedValues.end(), v.get<std::string>()) == p.allowedValues.end())
                    return Result::fail (where (p.name) + " must be one of the allowed values");
                break;

            case ParameterType::integer:
            case ParameterType::number:
            {
                if (! v.is_number())
                    return Result::fail (where (p.name) + " must be a number");

                const auto d = v.get<double>();

                if (! std::isfinite (d))
                    return Result::fail (where (p.name) + " must be a finite number");
                if (p.type == ParameterType::integer && std::floor (d) != d)
                    return Result::fail (where (p.name) + " must be a whole number");
                // Tools convert whole numbers to int: anything outside its range is refused here.
                if (p.type == ParameterType::integer
                    && (d < static_cast<double> (std::numeric_limits<int>::min()) || d > static_cast<double> (std::numeric_limits<int>::max())))
                    return Result::fail (where (p.name) + " is far too large");
                if (p.minimum && d < *p.minimum)
                    return Result::fail (where (p.name) + " must be at least " + formatNumber (*p.minimum));
                if (p.maximum && d > *p.maximum)
                    return Result::fail (where (p.name) + " must be at most " + formatNumber (*p.maximum));
                break;
            }
        }
    }

    if (! spec.oneOf.empty())
    {
        int groupsGiven = 0;

        for (const auto& group : spec.oneOf)
        {
            if (group.empty())
                return Result::fail (spec.name + ": the tool's argument groups are malformed");

            const bool all = std::all_of (group.begin(), group.end(), [&] (const std::string& n) { return isGiven (args, n); });
            const bool any = std::any_of (group.begin(), group.end(), [&] (const std::string& n) { return isGiven (args, n); });

            if (any && ! all)
                return Result::fail (spec.name + ": give all of the arguments of a group, or none");
            if (all)
                ++groupsGiven;
        }

        if (groupsGiven != 1)
        {
            std::string names;
            for (const auto& group : spec.oneOf)
                names += (names.empty() ? "" : " or ") + group.front();

            return Result::fail (spec.name + ": give exactly one of " + names);
        }
    }

    return Result::ok();
}

} // namespace aurora::agent
