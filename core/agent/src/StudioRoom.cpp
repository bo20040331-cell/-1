// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/StudioRoom.h"

#include <algorithm>

namespace aurora::agent
{

namespace
{
    /** Line breaks and tabs become spaces, other control characters go; no spaces at the ends. */
    std::string cleaned (const std::string& text)
    {
        std::string out;
        for (const char c : text)
        {
            const auto u = static_cast<unsigned char> (c);
            if (c == '\n' || c == '\r' || c == '\t')
                out += ' ';
            else if (u >= 0x20 && u != 0x7f)
                out += c;
        }
        const auto first = out.find_first_not_of (' ');
        return first == std::string::npos ? std::string() : out.substr (first, out.find_last_not_of (' ') - first + 1);
    }
}

bool StudioRoom::sayAsUser (const std::string& text)
{
    auto t = cleaned (text);
    if (t.empty() || t.size() > maxBytes)
        return false;
    sinceUser = 0;
    add ({}, std::move (t), true);
    return true;
}

std::string StudioRoom::sayAsAi (const std::string& name, const std::string& text)
{
    auto t = cleaned (text);
    if (t.empty())
        return "Nothing to say";
    if (t.size() > maxBytes)
        return "Too long: at most " + std::to_string (maxBytes) + " bytes";
    if (sinceUser >= maxWithoutUser)
        return "The AIs have talked a lot among themselves. Wait until the user says something";
    ++sinceUser;
    add (name, std::move (t), false);
    return {};
}

void StudioRoom::add (std::string from, std::string text, bool byUser)
{
    messages.push_back ({ ++last, std::move (from), std::move (text), byUser });
    if (messages.size() > maxMessages)
        messages.pop_front();
    if (onMessage)
    {
        const auto copy = messages.back();   // the listener may add another one
        onMessage (copy);
    }
}

} // namespace aurora::agent
