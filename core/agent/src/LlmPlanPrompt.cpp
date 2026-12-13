// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/LlmPlanPrompt.h"

#include <sstream>

namespace aurora::agent::llm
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
            case ParameterType::string:  return "text";
            case ParameterType::boolean: return "true/false";
        }
        return "text";
    }

    std::string number (double v)
    {
        std::ostringstream s;
        s << v;
        return s.str();
    }

    std::string describeTool (const ToolSpec& spec)
    {
        std::string line = "- " + spec.name + ": " + spec.description;

        if (spec.parameters.empty())
            return line + " No arguments.";

        line += " Arguments:";
        for (const auto& p : spec.parameters)
        {
            line += " " + p.name + " (" + typeName (p.type);
            if (p.minimum && p.maximum)
                line += " " + number (*p.minimum) + " to " + number (*p.maximum);
            else if (p.minimum)
                line += " >= " + number (*p.minimum);
            if (! p.allowedValues.empty())
            {
                line += ", one of";
                for (const auto& v : p.allowedValues)
                    line += " \"" + v + "\"";
            }
            line += p.required ? ", required)" : ", optional)";
            if (! p.description.empty())
                line += " = " + p.description;
            line += ";";
        }

        for (const auto& group : spec.oneOf)
        {
            (void) group;
            line += " Give exactly one of:";
            for (const auto& g : spec.oneOf)
                line += " " + g.front();
            line += ".";
            break;
        }
        return line;
    }

    /** "\"a\"" for GBNF: a literal that matches the JSON string "a". */
    std::string jsonStringLiteral (const std::string& text)
    {
        std::string out = "\"\\\"";
        for (char c : text)
        {
            if (c == '"' || c == '\\')
                out += "\\\\\\";
            out += c;
        }
        return out + "\\\"\"";
    }
}

std::string buildSystemPrompt (const ToolRegistry& tools, const Json& project)
{
    std::ostringstream s;

    s << "You are the assistant inside AURORA, a digital audio workstation. Turn the user's request into a plan of tool calls.\n"
         "Tools that change the project (use only these):\n";

    for (const auto* spec : tools.list())
        if (spec->modifiesProject)
            s << describeTool (*spec) << "\n";

    s << "Tracks are numbered from 1 at the top, as in the project below. Steps run in order; a later step sees what earlier steps did "
         "(a track added at the bottom gets the next number).\n";

    if (! project.is_null())
        s << "The project now: " << project.dump (-1, ' ', false, Json::error_handler_t::replace) << "\n";

    s << "Answer with one JSON object and nothing else:\n"
         "{\"summary\": \"short title\", \"steps\": [{\"tool\": \"tool name\", \"arguments\": {...}, \"explanation\": \"what this step does\"}]}\n"
         "Write the summary and explanations in the user's language. Use only the arguments listed for each tool.\n"
         "If the request cannot be done with these tools, answer {\"error\": \"short reason in the user's language\"}.\n"
         "Example: user \"mute the drums\" with track 1 named \"Drums\" -> "
         "{\"summary\": \"Mute the drums\", \"steps\": [{\"tool\": \"set_track_mute\", \"arguments\": {\"track\": 1, \"muted\": true}, "
         "\"explanation\": \"Mute track 1 (Drums)\"}]}\n"
         "Example: user \"帮我写一首歌\" -> {\"error\": \"AURORA 的助手现在只能修改专案设置和音轨，还不会写歌。\"}\n";

    return s.str();
}

std::string buildPlanGrammar (const ToolRegistry& tools)
{
    std::string toolNames;
    for (const auto* spec : tools.list())
        if (spec->modifiesProject)
            toolNames += (toolNames.empty() ? "" : " | ") + jsonStringLiteral (spec->name);

    if (toolNames.empty())
        toolNames = "\"\\\"none\\\"\"";

    std::ostringstream g;
    g << "root ::= ws ( plan | refusal ) ws\n"
         "plan ::= \"{\" ws \"\\\"summary\\\"\" ws \":\" ws string ws \",\" ws \"\\\"steps\\\"\" ws \":\" ws "
         "\"[\" ws step ( ws \",\" ws step ){0," << (maxModelSteps - 1) << "} ws \"]\" ws \"}\"\n"
         "refusal ::= \"{\" ws \"\\\"error\\\"\" ws \":\" ws string ws \"}\"\n"
         "step ::= \"{\" ws \"\\\"tool\\\"\" ws \":\" ws tool ws \",\" ws \"\\\"arguments\\\"\" ws \":\" ws object ws \",\" ws "
         "\"\\\"explanation\\\"\" ws \":\" ws string ws \"}\"\n"
         "tool ::= " << toolNames << "\n"
         "object ::= \"{\" ws ( pair ( ws \",\" ws pair ){0,7} )? ws \"}\"\n"
         "pair ::= string ws \":\" ws value\n"
         "value ::= string | number | \"true\" | \"false\"\n"
         "string ::= \"\\\"\" ( [^\"\\\\\\x7F\\x00-\\x1F] | \"\\\\\" ( [\"\\\\/bfnrt] | \"u\" [0-9a-fA-F]{4} ) )* \"\\\"\"\n"
         "number ::= \"-\"? ( \"0\" | [1-9] [0-9]{0,6} ) ( \".\" [0-9]{1,4} )?\n"
         "ws ::= [ \\t\\n]{0,8}\n";
    return g.str();
}

Result parsePlanOutput (const std::string& text, const std::string& request, Plan& out)
{
    const auto begin = text.find ('{');
    const auto end = text.rfind ('}');

    if (begin == std::string::npos || end == std::string::npos || end < begin)
        return Result::fail ("The model gave no answer that AURORA can use");

    Json j;
    try
    {
        j = Json::parse (text.substr (begin, end - begin + 1));
    }
    catch (const Json::parse_error&)
    {
        return Result::fail ("The model's answer was not valid JSON");
    }

    if (j.is_object() && j.contains ("error") && ! j.contains ("steps"))
    {
        const auto reason = j.at ("error").is_string() ? j.at ("error").get<std::string>() : std::string ("no reason given");
        return Result::fail (reason.empty() ? std::string ("The model could not make a plan") : reason);
    }

    Plan plan;
    if (auto r = Plan::fromJson (j, plan); r.failed())
        return Result::fail ("The model's plan is malformed: " + r.getError());

    if (plan.steps.empty())
        return Result::fail ("The model's plan has no steps");

    plan.request = request;
    out = std::move (plan);
    return Result::ok();
}

} // namespace aurora::agent::llm
