// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/BandRoster.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>

namespace aurora::agent
{

using core::Result;
using Json = nlohmann::json;

namespace
{
    std::string lower (std::string s)
    {
        for (auto& c : s)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char> (c - 'A' + 'a');
        return s;
    }

    template <std::size_t N>
    bool hasAny (const std::string& text, const std::array<const char*, N>& parts)
    {
        return std::any_of (parts.begin(), parts.end(), [&text] (const char* p) { return text.find (p) != std::string::npos; });
    }

    std::vector<std::string> strings (const Json& member, const char* key)
    {
        std::vector<std::string> out;
        if (const auto it = member.find (key); it != member.end())
        {
            if (it->is_string())
                out.push_back (it->get<std::string>());
            else if (it->is_array())
                for (const auto& s : *it)
                    if (s.is_string())
                        out.push_back (s.get<std::string>());
        }
        return out;
    }

    std::string text (const Json& member, const char* key)
    {
        const auto all = strings (member, key);
        return all.empty() ? std::string() : all.front();
    }

    bool flag (const Json& member, const char* key)
    {
        const auto it = member.find (key);
        return it != member.end() && it->is_boolean() && it->get<bool>();
    }
}

Result parseBandRoster (const std::string& json, std::vector<BandMember>& out)
{
    const auto j = Json::parse (json, nullptr, false);
    if (! j.is_object() || ! j.contains ("members") || ! j.at ("members").is_array())
        return Result::fail ("The list of players is not valid JSON with \"members\"");

    std::vector<BandMember> members;
    for (const auto& m : j.at ("members"))
    {
        if (! m.is_object()) continue;
        BandMember b;
        b.name = text (m, "name");
        b.calls = strings (m, "call");
        b.client = text (m, "client");
        b.programs = strings (m, "program");
        b.arguments = strings (m, "arguments");
        b.quietArguments = m.contains ("with_aurora_arguments") ? strings (m, "with_aurora_arguments") : b.arguments;
        b.folder = text (m, "folder");
        b.stays = flag (m, "stays");
        b.withAurora = flag (m, "with_aurora");
        b.brain = flag (m, "brain");
        if (b.name.empty() || b.programs.empty())
            return Result::fail ("Every player in the list needs a name and a program");
        b.calls.push_back (b.name);
        std::erase_if (b.calls, [] (const std::string& c) { return c.empty(); });
        members.push_back (std::move (b));
        if (members.size() == 24) break;
    }
    out = std::move (members);
    return Result::ok();
}

std::vector<std::size_t> whoIsCalled (const std::string& words, const std::vector<BandMember>& members)
{
    static const std::array everybody { "大家", "所有人", "全部人", "全员", "全員", "全都", "everybody", "everyone" };
    static const std::array comeWords { "来", "來", "进", "進", "叫", "找", "请", "請", "come", "join", "call" };

    auto said = lower (words);
    const auto start = said.find_first_not_of (" @\t\r\n");
    said = start == std::string::npos ? std::string() : said.substr (start);
    const bool come = hasAny (said, comeWords);

    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        const bool named = std::any_of (members[i].calls.begin(), members[i].calls.end(), [&] (const std::string& c)
        {
            const auto at = said.find (lower (c));
            return at == 0 || (at != std::string::npos && come);
        });
        if (named || (come && hasAny (said, everybody)))
            out.push_back (i);
    }
    return out;
}

std::string bandPrompt (const BandMember& member, const std::string& words)
{
    return "你是「" + member.name + "」，使用者剛從 AURORA（他的音樂軟體）的即興工作室叫你進去當樂手。"
           "只用 aurora 這個 MCP 的工具，不要動電腦上的檔案，也不要跑指令。\n"
           "使用者說：「" + words + "」\n"
           "1. 先用 studio_talk 簡短打招呼，讓他知道你到了。\n"
           "2. 他要你彈，就先用 get_project 和 get_notes 看大家彈了什麼、和弦在哪裡換（chords），再在自己的軌上寫。寫完播放過，就用 listen_back 聽一下真的聲音，不對就改；只是問你話，就回答他。不要改別人的軌，除非他要你改。\n"
           "3. 做完用 studio_talk 說一聲，再用 studio_talk 的 wait_seconds 留下來聽。連續五分鐘沒人找你，就說再見然後結束。\n"
           "說話用繁體中文，一兩句就好。";
}

std::vector<std::string> bandArguments (const BandMember& member, const std::string& words)
{
    if (words.empty())
        return member.quietArguments;
    auto out = member.arguments;
    const auto prompt = bandPrompt (member, words);
    static const std::string mark = "{prompt}";
    for (auto& a : out)
        if (const auto at = a.find (mark); at != std::string::npos)
            a.replace (at, mark.size(), prompt);
    return out;
}

std::string windowsCommandLine (const std::string& program, const std::vector<std::string>& arguments)
{
    // The rules of CommandLineToArgvW and the C runtime: backslashes count only before a quote.
    std::string line = "\"" + program + "\"";
    for (const auto& a : arguments)
    {
        line += " \"";
        std::size_t slashes = 0;
        for (const char c : a)
        {
            if (c == '\\') { ++slashes; continue; }
            line.append (c == '"' ? slashes * 2 + 1 : slashes, '\\');
            slashes = 0;
            line += c;
        }
        line.append (slashes * 2, '\\');
        line += '"';
    }
    return line;
}

} // namespace aurora::agent
