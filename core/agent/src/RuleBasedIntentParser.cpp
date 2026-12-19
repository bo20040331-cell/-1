// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/RuleBasedIntentParser.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <optional>
#include <sstream>
#include <string_view>

namespace aurora::agent
{

using core::Result;

namespace
{
    //==============================================================================
    // Text helpers. The request is UTF-8; only ASCII letters are lower-cased,
    // so Chinese text (multi-byte) is matched byte for byte.

    std::string lowerAscii (std::string s)
    {
        for (auto& c : s)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char> (c - 'A' + 'a');
        return s;
    }

    bool hasChinese (const std::string& s)
    {
        // Any byte of a multi-byte UTF-8 sequence; the CJK range starts with 0xE4..0xE9.
        return std::any_of (s.begin(), s.end(), [] (char c)
        {
            const auto b = static_cast<unsigned char> (c);
            return b >= 0xE4 && b <= 0xE9;
        });
    }

    bool containsAny (const std::string& s, std::initializer_list<std::string_view> words)
    {
        return std::any_of (words.begin(), words.end(), [&s] (std::string_view w) { return s.find (w) != std::string::npos; });
    }

    /** True if the word occurs as a whole English word (letters around it do not count). */
    bool containsWord (const std::string& s, std::string_view word)
    {
        const auto isLetter = [] (char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };

        for (auto pos = s.find (word); pos != std::string::npos; pos = s.find (word, pos + 1))
        {
            const bool startOk = pos == 0 || ! isLetter (s[pos - 1]);
            const auto end = pos + word.size();
            const bool endOk = end >= s.size() || ! isLetter (s[end]);

            if (startOk && endOk)
                return true;
        }
        return false;
    }

    bool containsAnyWord (const std::string& s, std::initializer_list<std::string_view> words)
    {
        return std::any_of (words.begin(), words.end(), [&s] (std::string_view w) { return containsWord (s, w); });
    }

    std::string trim (const std::string& s)
    {
        static const std::string_view spaces[] = { " ", "\t", "\n", "\r", "\xE3\x80\x80" /* ideographic space */ };

        std::size_t begin = 0, end = s.size();
        bool changed = true;

        while (changed)
        {
            changed = false;
            for (auto sp : spaces)
            {
                if (end - begin >= sp.size() && s.compare (begin, sp.size(), sp) == 0)    { begin += sp.size(); changed = true; }
                if (end - begin >= sp.size() && s.compare (end - sp.size(), sp.size(), sp) == 0) { end -= sp.size(); changed = true; }
            }
        }
        return s.substr (begin, end - begin);
    }

    void replaceAll (std::string& s, std::string_view from, std::string_view to)
    {
        for (auto pos = s.find (from); pos != std::string::npos; pos = s.find (from, pos + to.size()))
            s.replace (pos, from.size(), to);
    }

    std::vector<std::string> splitIntoParts (const std::string& request)
    {
        const char sep = '\x01';
        auto s = request;

        for (auto w : { "\xEF\xBC\x8C" /* ， */, "\xE3\x80\x82" /* 。 */, "\xEF\xBC\x9B" /* ； */, "\xE3\x80\x81" /* 、 */, ";", "\n",
                        "然后", "并且", "接着", "同时", "另外", "之后" })
            replaceAll (s, w, std::string (1, sep));

        // English joiners, only as whole words; "," too (also splits Chinese written with ASCII commas).
        {
            auto lower = lowerAscii (s);
            for (auto w : { " and then ", " then ", " and also ", " and ", " also " })
            {
                for (auto pos = lower.find (w); pos != std::string::npos; pos = lower.find (w))
                {
                    s.replace (pos, std::string_view (w).size(), std::string (1, sep));
                    lower.replace (pos, std::string_view (w).size(), std::string (1, sep));
                }
            }
            replaceAll (s, ",", std::string (1, sep));
        }

        std::vector<std::string> parts;
        std::stringstream stream (s);
        std::string part;

        while (std::getline (stream, part, sep))
        {
            part = trim (part);
            // Drop leading "and"/"then" left over at the very start, and full stops.
            while (! part.empty() && (part.back() == '.' || part.back() == '!' || part.back() == '?'))
                part.pop_back();
            part = trim (part);

            if (! part.empty())
                parts.push_back (part);
        }
        return parts;
    }

    //==============================================================================
    // Numbers: "120", "-6", "2.5", "一百二十", "两", "负六".

    struct FoundNumber
    {
        double value = 0.0;
        std::size_t begin = 0, end = 0;
    };

    constexpr std::string_view chineseDigits[] = { "零", "一", "二", "三", "四", "五", "六", "七", "八", "九" };

    std::optional<int> chineseDigitAt (const std::string& s, std::size_t pos, std::size_t& length)
    {
        for (int d = 0; d < 10; ++d)
            if (s.compare (pos, chineseDigits[d].size(), chineseDigits[d]) == 0)
            {
                length = chineseDigits[d].size();
                return d;
            }

        for (auto [w, d] : { std::pair<std::string_view, int> { "两", 2 }, { "〇", 0 } })
            if (s.compare (pos, w.size(), w) == 0)
            {
                length = w.size();
                return d;
            }

        return std::nullopt;
    }

    /** Chinese number starting at pos (一..九百九十九), or nothing. */
    std::optional<FoundNumber> chineseNumberAt (const std::string& s, std::size_t pos)
    {
        std::size_t p = pos;
        int total = 0, current = 0;
        bool any = false;

        while (p < s.size())
        {
            std::size_t len = 0;

            if (auto d = chineseDigitAt (s, p, len))
            {
                current = *d;
                p += len;
                any = true;
            }
            else if (s.compare (p, std::string_view ("十").size(), "十") == 0)
            {
                total += (current == 0 ? 1 : current) * 10;
                current = 0;
                p += std::string_view ("十").size();
                any = true;
            }
            else if (s.compare (p, std::string_view ("百").size(), "百") == 0 && any)
            {
                total += (current == 0 ? 1 : current) * 100;
                current = 0;
                p += std::string_view ("百").size();
            }
            else
            {
                break;
            }
        }

        if (! any)
            return std::nullopt;

        return FoundNumber { static_cast<double> (total + current), pos, p };
    }

    /** First number at or after `from`. */
    std::optional<FoundNumber> findNumber (const std::string& s, std::size_t from = 0)
    {
        for (std::size_t i = from; i < s.size(); ++i)
        {
            const auto c = s[i];

            if (c >= '0' && c <= '9')
            {
                std::size_t begin = i;
                bool negative = false;

                if (begin > 0 && (s[begin - 1] == '-' || s[begin - 1] == '+'))
                {
                    negative = s[begin - 1] == '-';
                    --begin;
                }
                else if (begin >= 3 && s.compare (begin - 3, 3, "负") == 0)
                {
                    negative = true;
                    begin -= 3;
                }

                std::size_t end = i;
                while (end < s.size() && ((s[end] >= '0' && s[end] <= '9') || s[end] == '.'))
                    ++end;

                const auto value = std::strtod (s.substr (i, end - i).c_str(), nullptr);
                return FoundNumber { negative ? -value : value, begin, end };
            }

            if (auto n = chineseNumberAt (s, i))
            {
                if (i >= 3 && s.compare (i - 3, 3, "负") == 0)
                {
                    n->value = -n->value;
                    n->begin -= 3;
                }
                return n;
            }
        }
        return std::nullopt;
    }

    std::string formatNumber (double v)
    {
        std::ostringstream s;
        s << std::round (v * 100.0) / 100.0;
        return s.str();
    }

    //==============================================================================
    // Track references.

    struct TrackReference
    {
        Json arguments = Json::object();   ///< {"track": n} or {"track_name": "..."}
        std::string zh, en;                ///< "第 2 轨" / "track 2"
        std::size_t end = 0;               ///< where the reference ends in the text
    };

    /** A parsed number as an int, kept far inside int's range: larger values
        stay larger than any valid value, so the later checks refuse them. */
    int toBoundedInt (double v)
    {
        constexpr double limit = 1.0e9;
        if (! std::isfinite (v))
            return static_cast<int> (limit);
        return static_cast<int> (std::clamp (v, -limit, limit));
    }

    std::optional<TrackReference> findQuotedName (const std::string& s)
    {
        static const std::pair<std::string_view, std::string_view> quotes[] = {
            { "\xE2\x80\x9C", "\xE2\x80\x9D" },   // “ ”
            { "\xE3\x80\x8C", "\xE3\x80\x8D" },   // 「 」
            { "\xE3\x80\x8E", "\xE3\x80\x8F" },   // 『 』
            { "\"", "\"" },
            { "'", "'" } };

        for (auto [open, close] : quotes)
        {
            const auto a = s.find (open);
            if (a == std::string::npos)
                continue;

            const auto b = s.find (close, a + open.size());
            if (b == std::string::npos)
                continue;

            const auto name = trim (s.substr (a + open.size(), b - a - open.size()));
            if (name.empty())
                continue;

            TrackReference ref;
            ref.arguments = { { "track_name", name } };
            ref.zh = "“" + name + "”轨";
            ref.en = "track \"" + name + "\"";
            ref.end = b + close.size();
            return ref;
        }
        return std::nullopt;
    }

    std::optional<TrackReference> findTrack (const std::string& text)
    {
        const auto s = lowerAscii (text);

        auto byNumber = [] (double n, std::size_t end) -> std::optional<TrackReference>
        {
            if (n < 1.0 || std::floor (n) != n)
                return std::nullopt;

            TrackReference ref;
            ref.arguments = { { "track", toBoundedInt (n) } };
            ref.zh = "第 " + formatNumber (n) + " 轨";
            ref.en = "track " + formatNumber (n);
            ref.end = end;
            return ref;
        };

        // 第二轨 / 第 2 条轨 / 第3个音轨
        for (auto pos = s.find ("第"); pos != std::string::npos; pos = s.find ("第", pos + 1))
        {
            auto from = pos + std::string_view ("第").size();
            while (from < s.size() && s[from] == ' ')
                ++from;

            if (auto n = findNumber (s, from); n && n->begin == from)
            {
                auto after = s.substr (n->end);
                after = trim (after);
                if (containsAny (after.substr (0, std::min<std::size_t> (after.size(), 12)), { "轨", "条", "个", "track" }))
                    return byNumber (n->value, n->end);
            }
        }

        // 轨道 2 / 音轨2 / track 2 / track #2
        for (auto word : { "轨道", "音轨", "track", "轨" })
        {
            for (auto pos = s.find (word); pos != std::string::npos; pos = s.find (word, pos + 1))
            {
                auto from = pos + std::string_view (word).size();
                while (from < s.size() && (s[from] == ' ' || s[from] == '#'))
                    ++from;

                if (auto n = findNumber (s, from); n && n->begin == from)
                    return byNumber (n->value, n->end);
            }
        }

        if (auto quoted = findQuotedName (text))
            return quoted;

        return std::nullopt;
    }

    //==============================================================================
    /** Builds the steps of one part of the request. */
    /** Lower-case copy in which "一点", "一些", "一下" ("a bit") are blanked out
        (same length, so positions still match the original text): they are not
        the number one. */
    std::string normalise (const std::string& text)
    {
        auto s = lowerAscii (text);
        for (auto w : { "一点", "一些", "一下" })
            replaceAll (s, w, std::string (std::string_view (w).size(), ' '));
        return s;
    }

    /** "四三拍" = 3/4: Chinese names the beat unit first. */
    bool findChineseMeter (const std::string& s, int& numerator, int& denominator)
    {
        for (auto pai = s.find ("拍"); pai != std::string::npos; pai = s.find ("拍", pai + 1))
        {
            std::size_t len1 = 0, len2 = 0;

            if (pai < 6)
                continue;

            const auto first = chineseDigitAt (s, pai - 6, len1);
            const auto second = chineseDigitAt (s, pai - 3, len2);

            if (first && second && len1 == 3 && len2 == 3 && *first > 0 && *second > 0)
            {
                denominator = *first;
                numerator = *second;
                return true;
            }
        }
        return false;
    }

    class PartParser
    {
    public:
        /** lastTrack: the track the previous part named, used when this part names
            none ("把第二轨调小声，再加一点混响"); updated when this part names one. */
        PartParser (const std::string& partText, bool chineseText, const ToolRegistry& r, std::optional<TrackReference>& previousTrack)
            : text (partText), s (normalise (partText)), zh (chineseText), registry (r), lastTrack (previousTrack) {}

        /** Fails with a message for the user. */
        bool didNotUnderstand = false;

        Result parse (std::vector<PlanStep>& steps)
        {
            if (isMetronome())       return metronome (steps);
            if (isLoop())            return loop (steps);
            if (isRename())         return rename (steps);
            if (isTimeSignature())  return timeSignature (steps);
            if (isTempo())          return tempo (steps);
            if (isMasterVolume())   return masterVolume (steps);
            if (isRemoveEffect())   return Result::fail (say ("AURORA 现在还不能用一句话去掉效果器，请在 Mix 页面里删除。",
                                                              "AURORA cannot remove effects by text yet; remove it in the Mix workspace."));
            if (isEffect())         return effect (steps);
            if (isTrackVolume())    return trackVolume (steps);
            if (isMute())           return trackFlag (steps, true);
            if (isSolo())           return trackFlag (steps, false);
            if (isSetInstrument()) return setInstrument (steps);
            if (isRepeatClip())     return repeatClip (steps);
            if (isDelete())         return deleteTrack (steps);
            if (isAddTrack())       return addTrack (steps);

            return notUnderstood();
        }

    private:
        const std::string& text;
        const std::string s;   // lower-case copy
        const bool zh;
        const ToolRegistry& registry;
        std::optional<TrackReference>& lastTrack;

        std::string say (const std::string& chinese, const std::string& english) const { return zh ? chinese : english; }

        Result notUnderstood()
        {
            didNotUnderstand = true;
            return Result::fail (say ("我还听不懂「" + text + "」。可以这样说：把速度设为 120、把第二轨静音、加一条乐器轨、总音量调小一点。",
                                      "I don't understand \"" + text + "\" yet. Try: set the tempo to 120, mute track 2, add an instrument track, make the master quieter."));
        }

        Result needsTool (const std::string& tool, const std::string& zhWhat, const std::string& enWhat) const
        {
            if (registry.contains (tool))
                return Result::ok();

            return Result::fail (say ("AURORA 现在还不能" + zhWhat + "（这个功能还没装好）。",
                                      "AURORA cannot " + enWhat + " yet (that feature is not available)."));
        }

        Result needTrack (std::optional<TrackReference>& ref) const
        {
            ref = findTrack (text);

            if (ref)
            {
                lastTrack = ref;
            }
            else if (lastTrack)
            {
                ref = lastTrack;
                ref->end = 0;   // the reference is in an earlier part
            }

            if (! ref)
                return Result::fail (say ("「" + text + "」没说是哪一轨。请说“第二轨”或“轨道 2”（从上往下数）。",
                                          "\"" + text + "\" does not say which track. Say \"track 2\" (counting from the top)."));
            return Result::ok();
        }

        /** A value after `from`, skipping the track reference. */
        std::optional<FoundNumber> valueAfter (std::size_t from) const   { return findNumber (s, from); }

        struct InstrumentWord
        {
            std::string_view word;
            std::string_view id;
            std::string_view display;
            bool english = false;
        };

        std::optional<std::size_t> instrumentTargetStart() const
        {
            static constexpr std::string_view chineseChanges[] = {
                "换成", "换为", "改成", "改为", "设置为", "设为", "变成"
            };

            std::optional<std::size_t> latestChineseChange;
            std::size_t chineseChangeLength = 0;
            for (const auto change : chineseChanges)
                if (const auto pos = s.rfind (change); pos != std::string::npos
                    && (! latestChineseChange || pos > *latestChineseChange))
                {
                    latestChineseChange = pos;
                    chineseChangeLength = change.size();
                }

            if (latestChineseChange)
                return *latestChineseChange + chineseChangeLength;

            if (containsAnyWord (s, { "set", "change", "switch" }))
                if (const auto to = s.rfind (" to "); to != std::string::npos)
                    return to + 4;

            return std::nullopt;
        }

        std::optional<InstrumentWord> findInstrumentWord() const
        {
            // Longer aliases come first so "electric piano" is not read as "piano".
            static constexpr InstrumentWord words[] = {
                { "electric piano", "electric_piano", "Electric Piano", true },
                { "electric_piano", "electric_piano", "Electric Piano", true },
                { "epiano", "electric_piano", "Electric Piano", true },
                { "电钢琴", "electric_piano", "Electric Piano" },
                { "电钢", "electric_piano", "Electric Piano" },
                { "drum kit", "drum_kit", "Drum Kit", true },
                { "drum_kit", "drum_kit", "Drum Kit", true },
                { "drums", "drum_kit", "Drum Kit", true },
                { "鼓组", "drum_kit", "Drum Kit" },
                { "架子鼓", "drum_kit", "Drum Kit" },
                { "钢琴", "piano", "Piano" },
                { "piano", "piano", "Piano", true },
                { "贝斯", "bass", "Bass" },
                { "低音", "bass", "Bass" },
                { "bass", "bass", "Bass", true },
                { "铺底", "pad", "Pad" },
                { "弦垫", "pad", "Pad" },
                { "pad", "pad", "Pad", true },
                { "主音", "lead", "Lead" },
                { "lead", "lead", "Lead", true },
                { "拨弦", "pluck", "Pluck" },
                { "弹拨", "pluck", "Pluck" },
                { "pluck", "pluck", "Pluck", true },
                { "drum", "drum_kit", "Drum Kit", true },
                { "鼓", "drum_kit", "Drum Kit" }
            };

            const auto targetStart = instrumentTargetStart();
            if (! targetStart)
                return std::nullopt;

            const auto target = s.substr (*targetStart);
            for (const auto& word : words)
                if (word.english ? containsWord (target, word.word) : target.find (word.word) != std::string::npos)
                    return word;
            return std::nullopt;
        }

        bool isSetInstrument() const
        {
            return findInstrumentWord().has_value()
                && (containsAny (s, { "换成", "换为", "改成", "改为", "设置为", "设为", "变成" })
                    || (containsAnyWord (s, { "set", "change", "switch" }) && s.rfind (" to ") != std::string::npos));
        }

        Result setInstrument (std::vector<PlanStep>& steps) const
        {
            if (auto r = needsTool ("set_instrument", "更换乐器音色", "change the instrument"); r.failed())
                return r;

            std::optional<TrackReference> ref;
            if (auto r = needTrack (ref); r.failed())
                return r;

            const auto preset = *findInstrumentWord();
            Json args = ref->arguments;
            args["instrument"] = std::string (preset.id);
            steps.push_back ({ "set_instrument", args,
                               say ("把" + ref->zh + "换成" + std::string (preset.display),
                                    "Set " + ref->en + " to " + std::string (preset.display)) });
            return Result::ok();
        }

        enum class Direction { none, up, down };

        Direction direction (std::initializer_list<std::string_view> upZh, std::initializer_list<std::string_view> upEn,
                             std::initializer_list<std::string_view> downZh, std::initializer_list<std::string_view> downEn) const
        {
            if (containsAny (s, downZh) || containsAnyWord (s, downEn)) return Direction::down;
            if (containsAny (s, upZh)   || containsAnyWord (s, upEn))   return Direction::up;
            return Direction::none;
        }

        bool isMetronome() const
        {
            return s.find ("metronome") != std::string::npos || s.find ("節拍器") != std::string::npos
                || s.find ("节拍器") != std::string::npos;
        }

        Result metronome (std::vector<PlanStep>& steps) const
        {
            if (auto r = needsTool ("set_metronome", "開關節拍器", "toggle the metronome"); r.failed())
                return r;

            const bool off = containsAny (s, { "關掉", "关掉", "关闭", "關閉" })
                          || containsAnyWord (s, { "off", "disable", "stop" });
            const bool on = containsAny (s, { "打開", "打开", "開啟", "开启" })
                         || containsAnyWord (s, { "on", "enable", "start" });

            const bool levelRequest = s.find ("db") != std::string::npos
                                   || containsAny (s, { "音量", "响度", "音量設", "音量设" })
                                   || containsAnyWord (s, { "volume", "level" });
            if (levelRequest)
            {
                const auto level = findNumber (s);
                if (! level)
                    return Result::fail (say ("請說出節拍器音量的 dB 數值。", "Give a metronome level in dB."));

                Json args { { "gain_db", level->value } };
                if (off != on)
                    args["enabled"] = ! off;
                const auto value = std::to_string (level->value);
                steps.push_back ({ "set_metronome", std::move (args),
                                   say ("設定節拍器音量為 " + value + " dB", "Set metronome level to " + value + " dB") });
                return Result::ok();
            }

            if (off == on)
                return Result::fail (say ("請說打開或關掉節拍器。", "Say whether to turn the metronome on or off."));

            steps.push_back ({ "set_metronome", { { "enabled", on } },
                               say (on ? "打開節拍器" : "關掉節拍器", on ? "Turn the metronome on" : "Turn the metronome off") });
            return Result::ok();
        }

        bool isLoop() const
        {
            return s.find ("loop") != std::string::npos || s.find ("cycle") != std::string::npos
                || s.find ("循環") != std::string::npos || s.find ("循环") != std::string::npos;
        }

        Result loop (std::vector<PlanStep>& steps) const
        {
            if (auto r = needsTool ("set_loop", "設定循環", "set cycle playback"); r.failed())
                return r;

            std::vector<int> numbers;
            for (std::size_t i = 0; i < s.size();)
            {
                if (s[i] < '0' || s[i] > '9')
                {
                    ++i;
                    continue;
                }
                const auto begin = i;
                while (i < s.size() && s[i] >= '0' && s[i] <= '9')
                    ++i;
                if (i - begin > 6)
                    return Result::fail (say ("小節數字太大。", "The bar number is too large."));
                numbers.push_back (std::atoi (s.substr (begin, i - begin).c_str()));
            }

            const bool off = containsAny (s, { "關閉", "關掉", "关闭", "关掉" })
                          || containsAnyWord (s, { "off", "disable", "stop" });
            const bool on = containsAny (s, { "打開", "打开", "開啟", "开启" })
                         || containsAnyWord (s, { "on", "enable", "start" });
            if (numbers.size() >= 2)
            {
                const auto first = numbers[0], last = numbers[1];
                if (first < 1 || last < first)
                    return Result::fail (say ("循環小節必須是正數，且結束小節不可早於開始小節。",
                                              "Cycle bars must be positive and the end bar must not precede the start bar."));
                Json args { { "start_bar", first }, { "end_bar", last } };
                if (off != on)
                    args["enabled"] = ! off;
                steps.push_back ({ "set_loop", std::move (args),
                                   say ("循環第 " + std::to_string (first) + " 到 " + std::to_string (last) + " 小節",
                                        "Cycle bars " + std::to_string (first) + " to " + std::to_string (last)) });
                return Result::ok();
            }
            if (off != on)
            {
                steps.push_back ({ "set_loop", { { "enabled", ! off } },
                                   say (off ? "關閉循環" : "打開循環", off ? "Turn cycle off" : "Turn cycle on") });
                return Result::ok();
            }
            return Result::fail (say ("請指定循環小節範圍，或說打開／關閉循環。",
                                      "Give a bar range, or say whether to turn cycle on or off."));
        }

        bool saysAbsolute() const
        {
            return containsAny (s, { "到", "设为", "设成", "改为", "改成", "设置为", "设置成", "变成", "定为", "=" })
                || containsAnyWord (s, { "to", "at" });
        }

        //==============================================================================
        bool isRename() const
        {
            return (containsAny (s, { "项目", "工程", "专案", "作品" }) || containsAnyWord (s, { "project" }))
                && (containsAny (s, { "改名", "重命名", "命名", "名字", "名称", "取名" }) || containsAnyWord (s, { "rename", "name", "call" }));
        }

        Result rename (std::vector<PlanStep>& steps) const
        {
            if (auto r = needsTool ("rename_project", "改项目名字", "rename the project"); r.failed())
                return r;

            std::string name;

            if (auto quoted = findQuotedName (text))
            {
                name = quoted->arguments.at ("track_name").get<std::string>();
            }
            else
            {
                std::size_t best = std::string::npos, bestLen = 0;

                // The name is everything after the first marker ("改名为夏天" -> "夏天").
                for (auto marker : { "改成", "改为", "叫做", "叫", "命名为", "取名为", "取名", "成", "为", " to ", " as " })
                {
                    const auto pos = s.find (marker);
                    const auto len = std::string_view (marker).size();
                    if (pos != std::string::npos && (best == std::string::npos || pos < best || (pos == best && len > bestLen)))
                    {
                        best = pos;
                        bestLen = len;
                    }
                }

                if (best != std::string::npos)
                    name = trim (text.substr (best + bestLen));
            }

            if (name.empty())
                return Result::fail (say ("请说出新名字，例如：把项目改名为“夏天”。", "Say the new name, e.g. rename the project to \"Summer\"."));

            steps.push_back ({ "rename_project", { { "name", name } },
                               say ("把项目名字改成“" + name + "”", "Rename the project to \"" + name + "\"") });
            return Result::ok();
        }

        //==============================================================================
        bool isTimeSignature() const
        {
            int n = 0, d = 0;
            return containsAny (s, { "拍号", "拍子" }) || s.find ("time signature") != std::string::npos
                || (s.find ('/') != std::string::npos && containsAny (s, { "拍" }))
                || findChineseMeter (s, n, d);
        }

        Result timeSignature (std::vector<PlanStep>& steps) const
        {
            if (auto r = needsTool ("set_time_signature", "改拍号", "change the time signature"); r.failed())
                return r;

            int numerator = 0, denominator = 0;

            if (const auto slash = s.find ('/'); slash != std::string::npos)
            {
                // "3/4": the number right before and right after the slash.
                auto before = slash;
                while (before > 0 && s[before - 1] == ' ')
                    --before;
                auto start = before;
                while (start > 0 && s[start - 1] >= '0' && s[start - 1] <= '9')
                    --start;

                auto after = slash + 1;
                while (after < s.size() && s[after] == ' ')
                    ++after;

                if (start < before)
                    numerator = before - start > 6 ? -1   // far too long: invalid, never overflowed
                                                   : std::atoi (s.substr (start, before - start).c_str());
                if (auto d = findNumber (s, after); d && d->begin == after)
                    denominator = toBoundedInt (d->value);
            }
            else
            {
                findChineseMeter (s, numerator, denominator);   // "四三拍" = 3/4, "八六拍" = 6/8
            }

            if (numerator <= 0 || denominator <= 0)
                return Result::fail (say ("请说出拍号，例如：拍号改成 3/4。", "Say the time signature, e.g. set the time signature to 3/4."));

            steps.push_back ({ "set_time_signature", { { "numerator", numerator }, { "denominator", denominator } },
                               say ("把拍号改成 " + std::to_string (numerator) + "/" + std::to_string (denominator),
                                    "Set the time signature to " + std::to_string (numerator) + "/" + std::to_string (denominator)) });
            return Result::ok();
        }

        //==============================================================================
        bool isTempo() const
        {
            return containsAny (s, { "速度", "节奏快", "节奏慢" }) || containsAnyWord (s, { "tempo", "bpm", "faster", "slower" });
        }

        Result tempo (std::vector<PlanStep>& steps) const
        {
            if (auto r = needsTool ("set_tempo", "改速度", "change the tempo"); r.failed())
                return r;

            const auto number = findNumber (s);
            const auto dir = direction ({ "快", "提高", "加大", "增加", "提升" }, { "faster", "up", "increase", "raise", "speed" },
                                        { "慢", "降低", "减小", "减少", "放缓" }, { "slower", "down", "decrease", "lower", "slow" });

            if (number && (dir == Direction::none || saysAbsolute()))
            {
                steps.push_back ({ "set_tempo", { { "bpm", number->value } },
                                   say ("把速度设为 " + formatNumber (number->value) + " BPM", "Set the tempo to " + formatNumber (number->value) + " BPM") });
                return Result::ok();
            }

            if (dir == Direction::none)
                return Result::fail (say ("请说出速度，例如：把速度设为 120。", "Say the tempo, e.g. set the tempo to 120."));

            const auto amount = number ? std::abs (number->value) : 5.0;
            const auto change = dir == Direction::up ? amount : -amount;

            steps.push_back ({ "set_tempo", { { "change_bpm", change } },
                               say (std::string (change > 0 ? "速度加快 " : "速度放慢 ") + formatNumber (amount) + " BPM",
                                    std::string (change > 0 ? "Speed up by " : "Slow down by ") + formatNumber (amount) + " BPM") });
            return Result::ok();
        }

        //==============================================================================
        bool isMasterVolume() const
        {
            return containsAny (s, { "总音量", "主音量", "主输出", "总输出", "整体音量", "整首" }) || containsAnyWord (s, { "master" });
        }

        /** Shared by the master and the track volume: absolute dB or a change. */
        Result volumeArguments (std::size_t valueFrom, Json& args, std::string& zhWhat, std::string& enWhat) const
        {
            const auto number = valueAfter (valueFrom);
            const auto dir = direction ({ "大", "提高", "增加", "加大", "响" }, { "louder", "up", "raise", "increase", "boost" },
                                        { "小", "降低", "减", "轻", "低" }, { "quieter", "down", "lower", "decrease", "softer", "reduce" });

            if (number && (dir == Direction::none || saysAbsolute()))
            {
                args["db"] = number->value;
                zhWhat = "调到 " + formatNumber (number->value) + " dB";
                enWhat = "to " + formatNumber (number->value) + " dB";
                return Result::ok();
            }

            if (dir == Direction::none)
                return Result::fail (say ("请说调大还是调小，或者说出 dB，例如：调到 -6 dB。", "Say louder or quieter, or a level, e.g. to -6 dB."));

            const auto amount = number ? std::abs (number->value) : 3.0;
            const auto change = dir == Direction::up ? amount : -amount;
            args["change_db"] = change;
            zhWhat = std::string (change > 0 ? "调大 " : "调小 ") + formatNumber (amount) + " dB";
            enWhat = std::string (change > 0 ? "up by " : "down by ") + formatNumber (amount) + " dB";
            return Result::ok();
        }

        Result masterVolume (std::vector<PlanStep>& steps) const
        {
            if (auto r = needsTool ("set_master_volume", "改总音量", "change the master volume"); r.failed())
                return r;

            Json args = Json::object();
            std::string zhWhat, enWhat;

            if (auto r = volumeArguments (0, args, zhWhat, enWhat); r.failed())
                return r;

            steps.push_back ({ "set_master_volume", args, say ("总音量" + zhWhat, "Master volume " + enWhat) });
            return Result::ok();
        }

        //==============================================================================
        bool isTrackVolume() const
        {
            return containsAny (s, { "音量", "大声", "小声", "大点声", "小点声", "响一点", "轻一点" })
                || containsAnyWord (s, { "volume", "louder", "quieter", "softer" });
        }

        Result trackVolume (std::vector<PlanStep>& steps) const
        {
            if (auto r = needsTool ("set_track_volume", "调单条轨的音量", "change a track's volume"); r.failed())
                return r;

            std::optional<TrackReference> ref;
            if (auto r = needTrack (ref); r.failed())
                return r;

            Json args = ref->arguments;
            std::string zhWhat, enWhat;

            if (auto r = volumeArguments (ref->end, args, zhWhat, enWhat); r.failed())
                return r;

            steps.push_back ({ "set_track_volume", args, say ("把" + ref->zh + "的音量" + zhWhat, "Turn " + ref->en + " " + enWhat) });
            return Result::ok();
        }

        //==============================================================================
        struct EffectWord { std::string_view word; const char* kind; const char* zhName; const char* enName; };

        std::optional<EffectWord> findEffect() const
        {
            static const EffectWord words[] = {
                { "混响", "reverb", "混响", "reverb" },   { "残响", "reverb", "混响", "reverb" },   { "reverb", "reverb", "混响", "reverb" },
                { "延迟", "delay", "延迟", "delay" },     { "回声", "delay", "延迟", "delay" },     { "delay", "delay", "延迟", "delay" },
                { "压缩", "compressor", "压缩器", "compressor" }, { "compressor", "compressor", "压缩器", "compressor" },
                { "均衡", "eq", "均衡器", "EQ" },         { "eq", "eq", "均衡器", "EQ" } };

            for (const auto& w : words)
            {
                const bool ascii = static_cast<unsigned char> (w.word.front()) < 0x80;
                if (ascii ? containsWord (s, w.word) : s.find (w.word) != std::string::npos)
                    return w;
            }
            return std::nullopt;
        }

        bool saysRemove() const
        {
            return containsAny (s, { "删", "移除", "去掉", "拿掉", "关掉", "不要" }) || containsAnyWord (s, { "delete", "remove" });
        }

        bool isRemoveEffect() const   { return findEffect().has_value() && saysRemove(); }

        bool isEffect() const
        {
            return findEffect().has_value()
                && (containsAny (s, { "加", "添", "放", "上" }) || containsAnyWord (s, { "add", "put", "insert", "use" }));
        }

        Result effect (std::vector<PlanStep>& steps) const
        {
            const auto fx = *findEffect();

            if (auto r = needsTool ("add_effect", std::string ("加") + fx.zhName, std::string ("add a ") + fx.enName); r.failed())
                return r;

            std::optional<TrackReference> ref;
            if (auto r = needTrack (ref); r.failed())
                return r;

            Json args = ref->arguments;
            args["effect"] = fx.kind;

            steps.push_back ({ "add_effect", args, say ("给" + ref->zh + "加" + fx.zhName, "Add a " + std::string (fx.enName) + " to " + ref->en) });
            return Result::ok();
        }

        //==============================================================================
        bool isMute() const   { return containsAny (s, { "静音" }) || containsAnyWord (s, { "mute", "unmute" }); }
        bool isSolo() const   { return containsAny (s, { "独奏", "单独听", "只听" }) || containsAnyWord (s, { "solo", "unsolo" }); }

        bool isRepeatClip() const
        {
            return (containsAny (s, { "重复", "重複", "再来一遍" })
                    || containsAnyWord (s, { "repeat", "duplicate" }))
                && (containsAny (s, { "片段", "音频片段", "midi" })
                    || containsAnyWord (s, { "clip", "clips" }));
        }

        Result repeatClip (std::vector<PlanStep>& steps) const
        {
            if (auto r = needsTool ("duplicate_clip", "重复片段", "repeat a clip"); r.failed())
                return r;

            std::optional<TrackReference> ref;
            if (auto r = needTrack (ref); r.failed())
                return r;

            std::optional<FoundNumber> count = findNumber (s, ref->end);
            int times = 0;
            if (count && std::floor (count->value) == count->value)
            {
                times = toBoundedInt (count->value);
            }
            else
            {
                const auto remainder = s.substr (ref->end);
                static const std::pair<std::string_view, int> englishCounts[] = {
                    { "one", 1 }, { "two", 2 }, { "three", 3 }, { "four", 4 }, { "five", 5 }, { "six", 6 },
                    { "seven", 7 }, { "eight", 8 }, { "nine", 9 }, { "ten", 10 } };
                for (const auto& [word, value] : englishCounts)
                    if (containsWord (remainder, word))
                    {
                        times = value;
                        break;
                    }
            }

            if (times < 1 || times > 64)
                return Result::fail (say ("请说明重复次数，例如“把第二轨的片段重复 4 次”（最多 64 次）。",
                                          "Give a repeat count, e.g. \"repeat the clip on track 2 four times\" (up to 64)."));

            auto args = ref->arguments;
            args["times"] = times;
            steps.push_back ({ "duplicate_clip", args,
                               say ("把" + ref->zh + "的片段重复 " + std::to_string (times) + " 次",
                                    "Repeat the clip on " + ref->en + " " + std::to_string (times) + " times") });
            return Result::ok();
        }

        bool saysOff() const
        {
            return containsAny (s, { "取消", "解除", "关掉", "关闭", "不要", "别", "恢复" })
                || containsAnyWord (s, { "unmute", "unsolo", "off", "stop", "cancel" });
        }

        Result trackFlag (std::vector<PlanStep>& steps, bool mute) const
        {
            const auto tool = mute ? "set_track_mute" : "set_track_solo";

            if (auto r = needsTool (tool, mute ? "静音" : "独奏", mute ? "mute tracks" : "solo tracks"); r.failed())
                return r;

            std::optional<TrackReference> ref;
            if (auto r = needTrack (ref); r.failed())
                return r;

            const bool on = ! saysOff();
            Json args = ref->arguments;
            args[mute ? "muted" : "solo"] = on;

            const auto zhText = mute ? (on ? "把" + ref->zh + "静音" : "取消" + ref->zh + "的静音")
                                     : (on ? "独奏" + ref->zh : "取消" + ref->zh + "的独奏");
            const auto enText = mute ? (on ? "Mute " : "Unmute ") + ref->en
                                     : (on ? "Solo " : "Unsolo ") + ref->en;

            steps.push_back ({ tool, args, say (zhText, enText) });
            return Result::ok();
        }

        //==============================================================================
        bool mentionsTrack() const   { return containsAny (s, { "轨" }) || containsAnyWord (s, { "track", "tracks" }); }

        bool saysDeleteVerb() const
        {
            return containsAny (s, { "删", "移除", "去掉", "拿掉" }) || containsAnyWord (s, { "delete", "remove" });
        }

        bool isDelete() const   { return mentionsTrack() && saysDeleteVerb(); }

        /** Deleting a whole track (and its clips) is only done when the sentence
            says exactly that: a delete word, the track, and nothing else.
            "把第二轨上的人声去掉" (remove something ON the track) or "别删第二轨"
            (a negation) are refused, never read as deleting the track. */
        bool onlyDeletesTheTrack() const
        {
            if (containsAny (s, { "别", "不", "勿", "没", "先" }) || containsAnyWord (s, { "don't", "dont", "not", "never", "no" }))
                return false;

            auto rest = s;

            // A quoted track name may contain anything.
            for (auto [open, close] : { std::pair<std::string_view, std::string_view> { "\xE2\x80\x9C", "\xE2\x80\x9D" },
                                        { "\xE3\x80\x8C", "\xE3\x80\x8D" }, { "\xE3\x80\x8E", "\xE3\x80\x8F" },
                                        { "\"", "\"" }, { "'", "'" } })
            {
                const auto a = rest.find (open);
                const auto b = a == std::string::npos ? std::string::npos : rest.find (close, a + open.size());
                if (b != std::string::npos)
                    rest.erase (a, b + close.size() - a);
            }

            // Longest first, so "删除" goes before "删".
            static const char* const allowed[] = {
                "帮我", "帮忙", "麻烦", "这条", "那条", "整条", "一条", "轨道", "音轨", "删除", "删掉", "删去", "移除", "去掉", "拿掉",
                "please", "delete", "remove", "tracks", "track", "the", "this", "that",
                "请", "把", "将", "给", "条", "个", "轨", "第", "删", "掉", "吧", "了", "啊", "呢",
                "零", "一", "二", "两", "三", "四", "五", "六", "七", "八", "九", "十", "百",
                "，", "。", "！", "、", ",", ".", "!", "#", " ", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9" };

            for (const auto* token : allowed)
                replaceAll (rest, token, "");

            for (auto word : { "first", "second", "third", "fourth", "fifth", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten" })
                replaceAll (rest, word, "");

            return rest.empty();
        }

        Result deleteTrack (std::vector<PlanStep>& steps) const
        {
            if (! onlyDeletesTheTrack())
                return Result::fail (say ("为了安全，删除音轨要说得很明确，例如“删除第二轨”（会连同轨上的片段一起删除）。轨上的单个内容请在 Arrange 页面里删除。",
                                          "To be safe, deleting a track must be said plainly, e.g. \"delete track 2\" (its clips go with it). "
                                          "Remove single things on a track in the Arrange workspace."));

            if (auto r = needsTool ("delete_track", "删除音轨", "delete tracks"); r.failed())
                return r;

            std::optional<TrackReference> ref;
            if (auto r = needTrack (ref); r.failed())
                return r;

            steps.push_back ({ "delete_track", ref->arguments, say ("删除" + ref->zh + "（连同上面的片段）", "Delete " + ref->en + " (with its clips)") });
            return Result::ok();
        }

        //==============================================================================
        bool isAddTrack() const
        {
            return mentionsTrack()
                && (containsAny (s, { "加", "添", "新增", "新建", "增加", "建" }) || containsAnyWord (s, { "add", "create", "new", "make" }));
        }

        Result addTrack (std::vector<PlanStep>& steps) const
        {
            if (auto r = needsTool ("add_track", "加音轨", "add tracks"); r.failed())
                return r;

            const bool instrument = containsAny (s, { "乐器", "合成器", "midi" }) || containsAnyWord (s, { "instrument", "synth" });
            int count = 1;

            if (auto n = findNumber (s))
                count = toBoundedInt (n->value);
            else if (containsAnyWord (s, { "two" }))
                count = 2;
            else if (containsAnyWord (s, { "three" }))
                count = 3;

            constexpr int maxTracks = 16;
            if (count < 1 || count > maxTracks)
                return Result::fail (say ("一次最多加 16 条轨。", "At most 16 tracks at a time."));

            for (int i = 0; i < count; ++i)
                steps.push_back ({ "add_track", { { "kind", instrument ? "instrument" : "audio" } },
                                   say (instrument ? "在最下面加一条乐器轨" : "在最下面加一条音频轨",
                                        instrument ? "Add an instrument track at the bottom" : "Add an audio track at the bottom") });
            return Result::ok();
        }
    };
}

//==============================================================================
Result RuleBasedIntentParser::parse (const std::string& request, const ToolRegistry& registry, Plan& out) const
{
    bool notUnderstood = false;
    return parse (request, registry, out, notUnderstood);
}

Result RuleBasedIntentParser::parse (const std::string& request, const ToolRegistry& registry, Plan& out, bool& notUnderstood) const
{
    notUnderstood = false;

    const bool zh = hasChinese (request);
    const auto parts = splitIntoParts (request);

    if (parts.empty())
        return Result::fail (zh ? "请输入要 AURORA 做的事。" : "Type what AURORA should do.");

    Plan plan;
    plan.request = trim (request);
    std::optional<TrackReference> lastTrack;

    for (const auto& part : parts)
    {
        PartParser parser (part, zh, registry, lastTrack);

        if (auto r = parser.parse (plan.steps); r.failed())
        {
            notUnderstood = parser.didNotUnderstand;
            return r;
        }
    }

    if (plan.steps.size() == 1)
    {
        plan.summary = plan.steps.front().explanation;
    }
    else
    {
        // "Mute track 2; Set the tempo to 90" (repeated identical steps once, with a count).
        std::string summary;
        for (std::size_t i = 0; i < plan.steps.size();)
        {
            std::size_t same = 1;
            while (i + same < plan.steps.size() && plan.steps[i + same].explanation == plan.steps[i].explanation)
                ++same;

            summary += (summary.empty() ? "" : (zh ? "；" : "; ")) + plan.steps[i].explanation;
            if (same > 1)
                summary += " ×" + std::to_string (same);
            i += same;
        }
        plan.summary = summary;
    }

    out = std::move (plan);
    return Result::ok();
}

std::vector<std::string> RuleBasedIntentParser::examples (bool chinese)
{
    if (chinese)
        return { "把速度设为 120", "把第二轨静音，然后独奏第三轨", "加两条乐器轨", "总音量调小一点", "拍号改成 3/4",
                 "删除第一轨", "把第二轨的片段重复 4 次", "把项目改名为“夏天”" };

    return { "Set the tempo to 120", "Mute track 2 and solo track 3", "Add two instrument tracks",
             "Make the master quieter", "Set the time signature to 3/4", "Delete track 1",
             "Repeat the clip on track 2 four times", "Rename the project to \"Summer\"" };
}

} // namespace aurora::agent
