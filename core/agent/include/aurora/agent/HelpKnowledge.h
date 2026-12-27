// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <string>
#include <vector>

namespace aurora::agent
{

enum class AssistantIntent { question, command, uncertain };

struct HelpAnswer
{
    std::string topic;
    std::string answer;
    std::string suggestedCommand;
};

/** Offline, plain C++ assistant help topics and lightweight intent/topic matching. */
class HelpKnowledge
{
public:
    static AssistantIntent classify (const std::string& utf8Text);
    /** "How do I ...?", "where is ...?": about using AURORA rather than about music. */
    static bool asksHow (const std::string& utf8Text);
    static bool answer (const std::string& utf8Question, HelpAnswer& out);
    static std::vector<std::string> topics();
};

} // namespace aurora::agent
