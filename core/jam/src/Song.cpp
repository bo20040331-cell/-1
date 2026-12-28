// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/Song.h"

#include <algorithm>
#include <cctype>

namespace aurora::jam
{
namespace
{
    struct StyleWords { const char* id; const char* name; std::array<const char*, 5> words; };
    constexpr std::array<StyleWords, numStyles> styles { {
        { "own", "跟着你弹", { "跟着我弹", "跟著我彈", "随便弹", "隨便彈", "free" } },
        { "blues", "蓝调", { "蓝调", "藍調", "布鲁斯", "布魯斯", "blues" } },
        { "jazz", "爵士", { "爵士", "jazz", "摇摆", "搖擺", "swing" } },
        { "rock", "摇滚", { "摇滚", "搖滾", "rock", nullptr, nullptr } },
        { "funk", "放克", { "放克", "funk", nullptr, nullptr, nullptr } },
        { "bossa", "巴萨诺瓦", { "巴萨", "巴薩", "波萨", "波薩", "bossa" } },
        { "lofi", "Lo-fi", { "lofi", "lo-fi", "lo fi", "低保真", nullptr } },
        { "house", "浩室", { "浩室", "house", "电音", "電音", "舞曲" } },
        { "ballad", "抒情", { "抒情", "慢歌", "ballad", nullptr, nullptr } } } };

    constexpr std::array<std::array<int, 4>, 6> intervals { { { 0, 4, 7, -1 }, { 0, 3, 7, -1 }, { 0, 4, 7, 10 }, { 0, 4, 7, 11 }, { 0, 3, 7, 10 }, { 0, 3, 6, -1 } } };
    constexpr std::array<const char*, 6> endings { "", "m", "7", "maj7", "m7", "dim" };
    int wrap12 (int n) noexcept { return ((n % 12) + 12) % 12; }

    /** The chord on a step of the key, with the sevenths the style asks for. */
    ChordOf onDegree (Key key, int degree, Style style) noexcept
    {
        const auto n = key.chord (degree);
        const auto third = wrap12 (n[1] - n[0]), fifth = wrap12 (n[2] - n[0]);
        using K = ChordOf::Kind;
        const auto root = wrap12 (n[0]);
        if (style == Style::blues)
            return { root, third == 3 && degree != 5 ? K::minor7 : K::dominant7 };
        const bool sevenths = style == Style::jazz || style == Style::bossa || style == Style::lofi || style == Style::funk;
        if (fifth == 6)
            return { root, K::diminished };
        if (! sevenths)
            return { root, third == 3 ? K::minor : K::major };
        return { root, third == 3 ? K::minor7 : wrap12 (key.noteAt (degree + 5) - root) == 11 ? K::major7 : K::dominant7 };
    }
}

const char* styleId (Style s) noexcept   { return styles[(std::size_t) s].id; }
const char* styleName (Style s) noexcept { return styles[(std::size_t) s].name; }

std::optional<Style> parseStyle (std::string_view id) noexcept
{
    for (std::size_t i = 0; i < styles.size(); ++i)
        if (id == styles[i].id)
            return (Style) i;
    return {};
}

std::optional<Style> styleIn (const std::string& words)
{
    auto low = words;
    for (auto& c : low)
        if (c >= 'A' && c <= 'Z') c = (char) (c - 'A' + 'a');
    const auto isLetter = [&low] (std::size_t i) { return i < low.size() && std::isalpha ((unsigned char) low[i]) != 0; };
    for (std::size_t i = 0; i < styles.size(); ++i)
        for (const auto* w : styles[i].words)
            if (w != nullptr)
            {
                const std::string_view word (w);
                // An English word stands alone: "rock", not "rocket".
                for (auto at = low.find (word); at != std::string::npos; at = low.find (word, at + 1))
                    if ((unsigned char) word[0] >= 128 || (! isLetter (at + word.size()) && (at == 0 || ! isLetter (at - 1))))
                        return (Style) i;
            }
    return {};
}

bool swings (Style s) noexcept { return s == Style::blues || s == Style::jazz || s == Style::lofi; }

ChordOf::Notes ChordOf::notes() const noexcept
{
    Notes n;
    for (const auto i : intervals[(std::size_t) kind])
        if (i >= 0)
            n.pitch[n.count++] = 48 + wrap12 (root + i - 2) + 2;     // 50 .. 61, whatever the inversion
    for (std::size_t i = 1; i < n.count; ++i)
        for (auto k = i; k > 0 && n.pitch[k - 1] > n.pitch[k]; --k)
            std::swap (n.pitch[k - 1], n.pitch[k]);
    return n;
}

bool ChordOf::contains (int note) const noexcept
{
    return std::any_of (intervals[(std::size_t) kind].begin(), intervals[(std::size_t) kind].end(), [&] (int i) { return i >= 0 && wrap12 (note - root - i) == 0; });
}

int ChordOf::bass() const noexcept { return 31 + wrap12 (root - 7); }

std::string chordName (ChordOf c)
{
    static constexpr std::array<const char*, 12> names { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
    return std::string (names[(std::size_t) wrap12 (c.root)]) + endings[(std::size_t) c.kind];
}

std::optional<ChordOf> Song::at (int bar) const noexcept
{
    const auto n = (int) std::min (count, maxBars);
    if (n == 0)
        return {};
    auto i = bar - firstBar;
    if (goesRound)
        i = ((i % n) + n) % n;
    return i >= 0 && i < n ? bars[(std::size_t) i] : std::nullopt;
}

std::string readChords (std::string_view text, Key key, Song& into)
{
    Song s;
    s.style = into.style;
    for (std::size_t i = 0; i < text.size();)
    {
        if (std::string_view (" ,|-\t").find (text[i]) != std::string_view::npos) { ++i; continue; }
        auto end = std::min (text.find_first_of (" ,|\t", i), text.size());
        auto word = text.substr (i, end - i);
        if (word[0] >= '1' && word[0] <= '7')
        {
            // Degrees may also stand close together: "1564", "1-5-6-4".
            word = word.substr (0, 1);
            end = i + 1;
        }
        i = end;
        if (s.count == Song::maxBars / 2)
            return "at most 32 chords, one per bar";

        if (word[0] >= '1' && word[0] <= '7')
        {
            s.bars[s.count++] = onDegree (key, word[0] - '0', s.style);
            continue;
        }
        static constexpr std::array<int, 7> letters { 9, 11, 0, 2, 4, 5, 7 };
        const auto refuse = [&] { return "\"" + std::string (word) + "\" is not a chord. Examples: C, Am, G7, Fmaj7, Dm7, Bdim, or degrees 1 to 7"; };
        if (word[0] < 'A' || word[0] > 'G')
            return refuse();
        ChordOf c { letters[(std::size_t) (word[0] - 'A')], ChordOf::Kind::major };
        std::size_t at = 1;
        if (at < word.size() && (word[at] == '#' || word[at] == 'b'))
            c.root = wrap12 (c.root + (word[at++] == '#' ? 1 : -1));
        const auto rest = word.substr (at);
        using K = ChordOf::Kind;
        struct Ending { std::string_view text; K kind; };
        static constexpr std::array<Ending, 17> known { { { "", K::major }, { "maj", K::major }, { "m", K::minor }, { "min", K::minor }, { "7", K::dominant7 }, { "9", K::dominant7 }, { "13", K::dominant7 },
            { "maj7", K::major7 }, { "M7", K::major7 }, { "maj9", K::major7 }, { "m7", K::minor7 }, { "min7", K::minor7 }, { "m9", K::minor7 }, { "dim", K::diminished }, { "dim7", K::diminished }, { "m7b5", K::diminished }, { "5", K::major } } };
        const auto found = std::find_if (known.begin(), known.end(), [rest] (const Ending& e) { return e.text == rest; });
        if (found == known.end())
            return refuse();
        c.kind = found->kind;
        s.bars[s.count++] = c;
    }
    if (s.count == 0)
        return "chords is empty";
    into = s;
    return {};
}

void useOwnChords (Song& s, Key key) noexcept
{
    const auto play = [&] (std::initializer_list<int> degrees)
    {
        s.bars.fill ({});
        s.count = 0;
        for (const auto d : degrees)
            s.bars[s.count++] = onDegree (key, d, s.style);
    };
    s.firstBar = 0;
    s.goesRound = true;
    switch (s.style)
    {
        case Style::blues:  play ({ 1, 4, 1, 1, 4, 4, 1, 1, 5, 4, 1, 5 }); break;
        case Style::jazz:   play ({ 2, 5, 1, 6 }); break;
        case Style::bossa:  play ({ 1, 1, 2, 5 }); break;
        case Style::rock:   play ({ 1, 4, 5, 4 }); break;
        case Style::funk:   play ({ 1, 1, 4, 1 }); break;
        case Style::lofi:   play ({ 4, 3, 2, 1 }); break;
        case Style::house:  play ({ 6, 4, 1, 5 }); break;
        case Style::ballad: play ({ 1, 5, 6, 4 }); break;
        case Style::own:    play ({}); break;
    }
}

std::string chordsInWords (const Song& s)
{
    std::string all;
    for (std::size_t i = 0; i < std::min (s.count, Song::maxBars); ++i)
        all += (i == 0 ? "" : " ") + (s.bars[i] ? chordName (*s.bars[i]) : std::string ("-"));
    return all;
}
} // namespace aurora::jam
