// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/WebLookup.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

namespace aurora::agent
{
namespace
{
    using Json = nlohmann::json;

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

    bool isContinuation (char c) { return (static_cast<unsigned char> (c) & 0xc0) == 0x80; }

    /** At most `characters` characters, never half of one. */
    std::string firstCharacters (const std::string& s, int characters)
    {
        std::size_t at = 0;
        for (; at < s.size(); ++at)
            if (! isContinuation (s[at]) && characters-- == 0)
                break;
        return s.substr (0, at);
    }

    /** Text from outside: without control characters, and without the marks that turn the reading direction. */
    std::string plain (const std::string& s)
    {
        std::string out;
        for (std::size_t i = 0; i < s.size(); ++i)
        {
            const auto u = static_cast<unsigned char> (s[i]);
            if (u == 0xe2 && i + 2 < s.size())
            {
                const auto b = static_cast<unsigned char> (s[i + 1]), c = static_cast<unsigned char> (s[i + 2]);
                if ((b == 0x80 && ((c >= 0x8b && c <= 0x8f) || (c >= 0xaa && c <= 0xae))) || (b == 0x81 && c >= 0xa6 && c <= 0xa9))
                {
                    i += 2;
                    continue;
                }
            }
            if (u >= 0x20 ? u != 0x7f : u == '\n')
                out += s[i];
        }
        return out;
    }

    std::string encoded (const std::string& s)
    {
        static constexpr char hex[] = "0123456789ABCDEF";
        std::string out;
        for (const char c : s)
        {
            const auto u = static_cast<unsigned char> (c);
            if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9') || u == '-' || u == '_' || u == '.' || u == '~')
                out += c;
            else
            {
                out += '%';
                out += hex[u >> 4];
                out += hex[u & 15];
            }
        }
        return out;
    }

    bool hasChinese (const std::string& s)
    {
        return std::any_of (s.begin(), s.end(), [] (char c) { const auto u = static_cast<unsigned char> (c); return u >= 0xe3 && u <= 0xe9; });
    }

    int countCharacters (const std::string& s)
    {
        return static_cast<int> (std::count_if (s.begin(), s.end(), [] (char c) { return (static_cast<unsigned char> (c) & 0xc0) != 0x80; }));
    }

    /** For comparing a title with the question: no spaces, no case, and the
        characters of music and names in one script. */
    std::string alike (const std::string& text)
    {
        static constexpr std::array<std::pair<const char*, const char*>, 44> pairs { {
            { "藍", "蓝" }, { "調", "调" }, { "階", "阶" }, { "樂", "乐" }, { "聲", "声" }, { "彈", "弹" }, { "節", "节" }, { "譜", "谱" }, { "鋼", "钢" }, { "農", "农" }, { "爾", "尔" },
            { "貝", "贝" }, { "師", "师" }, { "風", "风" }, { "鄉", "乡" }, { "搖", "摇" }, { "滾", "滚" }, { "電", "电" }, { "錄", "录" }, { "混", "混" }, { "響", "响" }, { "壓", "压" },
            { "縮", "缩" }, { "學", "学" }, { "國", "国" }, { "華", "华" }, { "東", "东" }, { "張", "张" }, { "鄧", "邓" }, { "麗", "丽" }, { "傑", "杰" }, { "倫", "伦" }, { "陳", "陈" },
            { "劉", "刘" }, { "馬", "马" }, { "點", "点" }, { "對", "对" }, { "進", "进" }, { "關", "关" }, { "係", "系" }, { "靈", "灵" }, { "絃", "弦" }, { "長", "长" }, { "蕭", "萧" } } };
        auto s = lower (text);
        s.erase (std::remove (s.begin(), s.end(), ' '), s.end());
        for (const auto& [from, to] : pairs)
            for (auto at = s.find (from); at != std::string::npos; at = s.find (from, at))
                s.replace (at, std::string_view (from).size(), to), at += std::string_view (to).size();
        return s;
    }

    const char* siteFor (const std::string& query)
    {
        return hasChinese (query) ? "https://zh.wikipedia.org" : "https://en.wikipedia.org";
    }

    constexpr std::array webWords { "上网", "上網", "网上", "網上", "网路", "網路", "网络", "網絡", "维基", "維基", "google", "wikipedia", "look up", "lookup", "search the web", "search online", "search for" };
    constexpr std::array askWords { "查", "搜", "找", "google", "wikipedia", "look up", "lookup", "search" };

    bool strip (std::string& s, bool atStart)
    {
        static constexpr std::array around { " ", "\t", "\n", "　", "，", "。", "、", "：", "；", "！", "？", ",", ".", ":", ";", "!", "?", "「", "」", "“", "”", "\"" };
        static constexpr std::array before {
            "你", "可以", "可不可以", "能不能", "能", "帮我", "幫我", "帮忙", "幫忙", "请", "請", "麻烦", "麻煩", "我想", "我要", "aurora",
            "到维基百科", "到維基百科", "在维基百科", "在維基百科", "用维基百科", "用維基百科", "维基百科", "維基百科", "维基", "維基",
            "上网", "上網", "到网上", "到網上", "在网上", "在網上", "去网上", "去網上", "网上", "網上", "网路上", "網路上", "网络上", "網絡上", "去",
            "查询一下", "查詢一下", "查询", "查詢", "查一下", "查一查", "查查看", "查查", "查找", "查", "搜索一下", "搜尋一下", "搜索", "搜尋", "搜寻", "搜一下", "搜", "找一下", "找", "一下", "看看",
            "什么是", "什麼是", "谁是", "誰是", "关于", "關於",
            "please ", "can you ", "could you ", "look up ", "lookup ", "search the web for ", "search the web ", "search online for ", "search online ", "search wikipedia for ", "search for ", "search ",
            "google 一下", "google一下", "google ", "wikipedia ", "what is ", "who is ", "who was " };
        static constexpr std::array after {
            "吧", "吗", "嗎", "好吗", "好嗎", "谢谢", "謝謝", "是什么", "是什麼", "是谁", "是誰", "是什么意思", "是什麼意思", "的资料", "的資料", "资料", "資料",
            "上网查一下", "上網查一下", "上网查", "上網查", "帮我查一下", "幫我查一下", "帮我查", "幫我查", "查一下", "on the web", "online", "on wikipedia", " please" };

        const auto text = lower (s);
        std::size_t longest = 0;
        const auto tryPart = [&] (std::string_view p)
        {
            if (p.size() > longest && (atStart ? text.starts_with (p) : text.ends_with (p)))
                longest = p.size();
        };
        for (const char* p : around) tryPart (p);
        if (atStart) for (const char* p : before) tryPart (p);
        else         for (const char* p : after)  tryPart (p);
        if (longest == 0)
            return false;
        if (atStart) s.erase (0, longest);
        else         s.erase (s.size() - longest);
        return true;
    }
}

bool WebLookup::isAskedFor (const std::string& text)
{
    auto s = lower (text);
    for (const char* other : { "检查", "檢查", "不要查", "别查", "別查", "不要上网", "不要上網", "别上网", "別上網", "don't look up", "don't search" })
        if (s.find (other) != std::string::npos)
            return false;
    if (hasAny (s, webWords))
        return hasAny (s, askWords);
    return hasAny (s, std::array { "查一下", "查查", "查一查", "帮我查", "幫我查", "搜一下", "搜索一下", "搜尋一下" })
        && ! hasAny (s, std::array { "轨", "軌", "音量", "片段", "工程", "专案", "專案", "项目", "項目", "小节", "小節", "效果", "插件", "速度", "这首", "這首" });
}

std::string WebLookup::queryFrom (const std::string& text)
{
    auto s = plain (text);
    std::replace (s.begin(), s.end(), '\n', ' ');
    while (strip (s, true) || strip (s, false)) {}
    return firstCharacters (s, maxQueryCharacters);
}

cloud::HttpRequest WebLookup::request (const std::string& query, const std::string& site)
{
    const bool chinese = hasChinese (query);
    const bool traditional = hasAny (query, std::array { "樂", "麼", "誰", "網", "聲", "彈", "調", "藍", "爾", "歷", "風", "們", "個", "這", "國", "學", "節", "靈", "魂樂", "鋼", "譜", "華", "東", "張", "鄧" });
    cloud::HttpRequest r;
    r.url = (site.empty() ? std::string (siteFor (query)) : site)
          + "/w/api.php?action=query&format=json&formatversion=2&generator=search&gsrlimit=3&gsrsearch=" + encoded (query)
          + "&prop=extracts&exintro=1&explaintext=1&exlimit=max&exchars=700"
          + (chinese ? (traditional ? "&variant=zh-tw" : "&variant=zh-cn") : "");
    r.headers = { { "User-Agent", "AURORA-DAW/0.0.1 (desktop music app; one request when the user asks)" }, { "Accept", "application/json" } };
    return r;
}

WebLookup::Found WebLookup::answer (const std::string& query, int httpStatus, const std::string& body)
{
    if (httpStatus == 0)
        return { "没连上网，这次查不了「" + query + "」。其他功能不用网络，照常能用。", {} };
    if (httpStatus == 429)
        return { "维基百科说现在查得太频繁，过一会儿再试。", {} };
    if (httpStatus != 200)
        return { "维基百科现在没有正常回答（" + std::to_string (httpStatus) + "），过一会儿再试。", {} };

    const auto j = Json::parse (body, nullptr, false);
    if (! j.is_object() || j.contains ("error"))
        return { "维基百科的回答我看不懂，这次没查到。", {} };

    struct Page { std::string title, text; long long id = 0, index = 0; };
    std::vector<Page> pages;
    if (const auto q = j.find ("query"); q != j.end() && q->is_object())
        if (const auto list = q->find ("pages"); list != q->end() && list->is_array())
            for (const auto& p : *list)
            {
                if (! p.is_object() || ! p.contains ("title") || ! p["title"].is_string()
                    || ! p.contains ("pageid") || ! p["pageid"].is_number_integer())
                    continue;
                Page one;
                one.title = firstCharacters (plain (p["title"].get<std::string>()), 80);
                one.id = p["pageid"].get<long long>();
                if (p.contains ("extract") && p["extract"].is_string())
                    one.text = plain (p["extract"].get<std::string>());
                if (p.contains ("index") && p["index"].is_number_integer())
                    one.index = p["index"].get<long long>();
                pages.push_back (std::move (one));
            }
    std::stable_sort (pages.begin(), pages.end(), [] (const Page& a, const Page& b) { return a.index < b.index; });

    // The page that is called like the question, wherever it stands; else the first one.
    const auto hasText = [] (const Page& p) { return p.text.find_first_not_of (" \n") != std::string::npos; };
    const auto wanted = alike (query);
    auto best = std::find_if (pages.begin(), pages.end(), [&] (const Page& p) { return hasText (p) && alike (p.title) == wanted; });
    const bool exact = best != pages.end();
    if (! exact)
        best = std::find_if (pages.begin(), pages.end(), hasText);
    if (best == pages.end())
        return { "维基百科上没找到「" + query + "」。换个说法再试试？", {} };

    auto text = firstCharacters (best->text, 600);
    if (text.size() < best->text.size())
        text += "…";
    const auto source = siteFor (query) + std::string ("/?curid=") + std::to_string (best->id);
    auto out = (exact ? "维基百科「" + best->title + "」：\n"
                      : "没有正好叫「" + query + "」的条目，最接近的是「" + best->title + "」，不一定是你要的：\n") + text
             + "\n\n出处：" + source + "（文字授权 CC BY-SA 4.0）";
    std::string others;
    for (const auto& p : pages)
        if (p.id != best->id)
            others += (others.empty() ? "" : "、") + p.title;
    if (! others.empty())
        out += "\n也可能是：" + others;
    return { out + "\n（这是网上的原文，我没有改，也不保证都对。）", source };
}

std::string WebLookup::switchedOff()
{
    return "上网查资料现在是关着的，所以我没有连出去。要用的话，在 View 菜单打开「允许上网查资料」。";
}

bool WebLookup::isTooLong (const std::string& query)
{
    return countCharacters (query) > (hasChinese (query) ? 24 : 70);
}

std::string WebLookup::tooLong()
{
    return "这句太长，维基百科会查到不相干的东西，所以我没去查。用几个字说就好，例如「上网查卡农」。";
}

std::string WebLookup::whatToLookUp()
{
    return "你想查什么？例如「上网查蓝调音阶」。我只会把要查的那几个字送给维基百科。";
}

std::string WebLookup::commandFor (const std::string& question)
{
    const auto q = queryFrom (question);
    return q.empty() || isTooLong (q) ? std::string() : "上网查：" + q;
}

} // namespace aurora::agent
