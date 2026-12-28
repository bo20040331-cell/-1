// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/notebook/Notebook.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>

namespace aurora::notebook
{
namespace
{
    using Json = nlohmann::json;

    bool continues (char c) { return (static_cast<unsigned char> (c) & 0xc0) == 0x80; }

    /** What two texts can have in common: words of Latin letters and digits, and pairs of
        neighbouring Chinese characters. Words that every question has do not count. */
    std::set<std::string> termsOf (const std::string& text)
    {
        static const std::set<std::string> empty { "the", "a", "an", "is", "are", "of", "in", "on", "to", "and", "what", "who", "how", "when", "where", "do", "does",
                                                   "什么", "什麼", "怎么", "怎麼", "多少", "哪里", "哪裡", "一下", "查一", "上网", "上網", "网查", "網查", "请问", "請問", "是谁", "是誰", "现在", "現在", "今天", "可以", "我想", "想知", "知道" };
        std::set<std::string> terms;
        std::string word, last;
        const auto take = [&terms] (const std::string& t) { if (! empty.contains (t)) terms.insert (t); };
        const auto endWord = [&] { if (word.size() > 1) take (word); word.clear(); };
        for (std::size_t i = 0; i < text.size();)
        {
            const auto c = text[i];
            if (static_cast<unsigned char> (c) < 0x80)
            {
                last.clear();
                if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) word += c;
                else if (c >= 'A' && c <= 'Z') word += static_cast<char> (c - 'A' + 'a');
                else endWord();
                ++i;
                continue;
            }
            endWord();
            auto end = i + 1;
            while (end < text.size() && continues (text[end])) ++end;
            const auto one = text.substr (i, end - i);
            i = end;
            // Chinese characters are 3 bytes from U+3400 on; punctuation of that size ends the run.
            if (one.size() != 3 || static_cast<unsigned char> (one[0]) < 0xe3 || static_cast<unsigned char> (one[0]) >= 0xef || one.starts_with ("\xe3\x80"))
            {
                last.clear();
                continue;
            }
            if (! last.empty()) take (last + one);
            last = one;
        }
        endWord();
        return terms;
    }

    std::string cut (std::string s, std::size_t bytes)
    {
        if (s.size() <= bytes) return s;
        while (bytes > 0 && continues (s[bytes])) --bytes;
        s.resize (bytes);
        return s;
    }

    std::string text (const Json& j, const char* key)
    {
        return j.is_object() && j.contains (key) && j.at (key).is_string() ? j.at (key).get<std::string>() : std::string();
    }
}

int Notebook::add (Note note)
{
    std::erase_if (note.sources, [] (const Source& s) { return ! s.url.starts_with ("https://") && ! s.url.starts_with ("http://"); });
    if (note.asked.empty() || note.text.empty() || note.sources.empty())
        return 0;
    note.asked = cut (std::move (note.asked), 300);
    note.text = cut (std::move (note.text), maxText);
    std::erase_if (notes, [&note] (const Note& n) { return n.asked == note.asked; });
    if (notes.size() >= maxNotes)
        notes.erase (notes.begin());
    note.id = nextId++;
    notes.push_back (std::move (note));
    return notes.back().id;
}

bool Notebook::remove (int id)
{
    return std::erase_if (notes, [id] (const Note& n) { return n.id == id; }) > 0;
}

std::vector<Note> Notebook::find (const std::string& question, std::size_t atMost) const
{
    const auto wanted = termsOf (question);
    std::vector<std::pair<double, const Note*>> fitting;
    for (const auto& n : notes)
    {
        const auto asked = termsOf (n.asked), said = termsOf (n.text);
        double score = 0.0;
        for (const auto& t : wanted)
            score += asked.contains (t) ? 1.0 : said.contains (t) ? 0.5 : 0.0;
        if (! wanted.empty() && score >= 0.4 * static_cast<double> (wanted.size()))
            fitting.emplace_back (score, &n);
    }
    std::stable_sort (fitting.begin(), fitting.end(), [] (const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second->id > b.second->id; });
    std::vector<Note> found;
    for (const auto& [score, n] : fitting)
        if (found.size() < atMost)
            found.push_back (*n);
    return found;
}

std::string Notebook::toJson() const
{
    Json all = Json::array();
    for (const auto& n : notes)
    {
        Json sources = Json::array();
        for (const auto& s : n.sources)
            sources.push_back ({ { "title", s.title }, { "url", s.url } });
        Json one { { "asked", n.asked }, { "text", n.text }, { "date", n.date }, { "by", n.by } };
        one["sources"] = std::move (sources);
        all.push_back (std::move (one));
    }
    Json book { { "version", 1 } };
    book["notes"] = std::move (all);
    return book.dump (2, ' ', false, Json::error_handler_t::replace);
}

bool Notebook::fromJson (const std::string& json)
{
    const auto book = Json::parse (json, nullptr, false);
    if (! book.is_object() || ! book.contains ("notes") || ! book.at ("notes").is_array())
        return false;
    Notebook read;
    for (const auto& j : book.at ("notes"))
    {
        Note n { 0, text (j, "asked"), text (j, "text"), text (j, "date"), text (j, "by"), {} };
        if (j.is_object() && j.contains ("sources") && j.at ("sources").is_array())
            for (const auto& s : j.at ("sources"))
                n.sources.push_back ({ text (s, "title"), text (s, "url") });
        (void) read.add (std::move (n));
    }
    *this = std::move (read);
    return true;
}
} // namespace aurora::notebook
