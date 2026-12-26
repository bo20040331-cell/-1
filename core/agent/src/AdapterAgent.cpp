// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/AdapterAgent.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <sstream>
#include <vector>

namespace aurora::agent::adapter
{

using core::Result;

namespace
{
    std::string lower (std::string s)
    {
        for (auto& c : s)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char> (c - 'A' + 'a');
        return s;
    }

    bool has (const std::string& text, const char* part) { return text.find (part) != std::string::npos; }

    template <std::size_t N>
    bool hasAny (const std::string& text, const std::array<const char*, N>& parts)
    {
        return std::any_of (parts.begin(), parts.end(), [&text] (const char* p) { return has (text, p); });
    }

    /** Words for the same instrument, in the user's languages. */
    const std::vector<std::vector<const char*>>& instrumentWords()
    {
        static const std::vector<std::vector<const char*>> words {
            { "bass", "贝斯", "貝斯", "低音" }, { "drum", "鼓" }, { "electric piano", "电钢琴", "電鋼琴" },
            { "piano", "钢琴", "鋼琴" }, { "guitar", "吉他" }, { "vocal", "人声", "人聲", "主唱" },
            { "pad", "铺底", "鋪底" }, { "lead", "主旋律", "主奏" }, { "string", "弦乐", "弦樂" } };
        return words;
    }

    std::string trackName (const Json& t) { return t.is_object() ? t.value ("name", std::string()) : std::string(); }

    const Json* trackList (const Json& project)
    {
        return project.is_object() && project.contains ("tracks") && project.at ("tracks").is_array() ? &project.at ("tracks") : nullptr;
    }

    /** "第3轨", "第三軌", "track 3", "3号轨": the number, or nothing. */
    std::optional<int> spokenTrackNumber (const std::string& text)
    {
        static const std::array<const char*, 11> digits { "零", "一", "二", "三", "四", "五", "六", "七", "八", "九", "十" };
        for (const char* mark : { "track", "第" })
            for (auto at = text.find (mark); at != std::string::npos; at = text.find (mark, at + 1))
            {
                auto i = at + std::string (mark).size();
                while (i < text.size() && text[i] == ' ') ++i;

                int n = -1;
                auto end = i;
                while (end < text.size() && text[end] >= '0' && text[end] <= '9' && end - i < 3) ++end;
                if (end > i)
                    n = std::stoi (text.substr (i, end - i));
                else
                    for (std::size_t d = 1; d < digits.size(); ++d)
                        if (text.compare (i, 3, digits[d]) == 0) { n = static_cast<int> (d); end = i + 3; }

                if (n < 0) continue;
                while (end < text.size() && text[end] == ' ') ++end;
                const auto rest = text.substr (end, 6);
                if (std::string (mark) == "track" || rest.starts_with ("轨") || rest.starts_with ("軌")
                    || rest.starts_with ("条") || rest.starts_with ("條") || rest.starts_with ("个轨") || rest.starts_with ("個軌"))
                    return n;
            }
        return {};
    }

    /** The tracks (numbers from 1) the request talks about. */
    std::vector<int> namedTracks (const std::string& request, const Json& project)
    {
        const auto text = lower (request);
        if (auto n = spokenTrackNumber (text))
            return { *n };

        const auto* tracks = trackList (project);
        if (tracks == nullptr)
            return {};

        // The full name first ("GPT bass"), then the kind of instrument.
        std::vector<int> found;
        std::size_t longest = 0;
        int number = 0;
        for (const auto& t : *tracks)
        {
            ++number;
            const auto name = lower (trackName (t));
            if (name.empty() || ! has (text, name.c_str()) || name.size() < longest)
                continue;
            if (name.size() > longest) found.clear();
            longest = name.size();
            found.push_back (number);
        }
        if (! found.empty())
            return found;

        for (const auto& words : instrumentWords())
        {
            if (std::none_of (words.begin(), words.end(), [&text] (const char* w) { return has (text, w); }))
                continue;
            number = 0;
            for (const auto& t : *tracks)
            {
                ++number;
                const auto what = lower (trackName (t) + " " + (t.contains ("instrument") && t.at ("instrument").is_string()
                                                                    ? t.at ("instrument").get<std::string>() : std::string()));
                if (std::any_of (words.begin(), words.end(), [&what] (const char* w) { return has (what, w); }))
                    found.push_back (number);
            }
            break;   // "electric piano" must not also mean "piano"
        }
        return found;
    }

    std::string listTracks (const Json& project, const std::vector<int>& only = {})
    {
        std::string out;
        int number = 0;
        if (const auto* tracks = trackList (project))
            for (const auto& t : *tracks)
            {
                ++number;
                if (! only.empty() && std::find (only.begin(), only.end(), number) == only.end())
                    continue;
                if (number > 12) break;   // the prompt and the question stay short
                out += (out.empty() ? "" : "、") + std::to_string (number) + " " + trackName (t);
            }
        return out;
    }

    void replaceAll (std::string& text, const std::string& from, const std::string& to)
    {
        for (auto at = text.find (from); at != std::string::npos; at = text.find (from, at + to.size()))
            text.replace (at, from.size(), to);
    }

    std::string number (double v)
    {
        std::ostringstream s;
        s << std::round (v * 100.0) / 100.0;
        return s.str();
    }

    /** "volume_db", "db" or "volume": whichever the model wrote. */
    std::optional<double> numberParam (const Json& params, std::initializer_list<const char*> names)
    {
        for (const char* n : names)
            if (params.contains (n) && params.at (n).is_number())
                return params.at (n).get<double>();
        return {};
    }

    bool saysHowMuch (const std::string& request)
    {
        return std::any_of (request.begin(), request.end(), [] (char c) { return c >= '0' && c <= '9'; })
            || hasAny (request, std::array { "最", "中间", "中間", "正中", "置中", "半" });
    }

    bool saysDelete (const std::string& request)
    {
        return hasAny (lower (request), std::array { "删", "刪", "去掉", "拿掉", "移除", "丢掉", "丟掉", "不要", "清掉", "清空", "delete", "remove" });
    }

    /** Whether the user typed this number themselves. */
    bool saysNumber (const std::string& request, double wanted)
    {
        const auto isDigit = [] (char c) { return c >= '0' && c <= '9'; };
        for (std::size_t i = 0; i < request.size();)
        {
            auto end = i;
            while (end < request.size() && isDigit (request[end])) ++end;
            if (end > i && end - i < 10 && std::abs (std::stod (request.substr (i, end - i)) - wanted) < 0.5)
                return true;
            i = std::max (end, i + 1);
        }
        return false;
    }

    std::string instrumentPreset (const std::string& said)
    {
        const auto s = lower (said);
        if (hasAny (s, std::array { "electric", "电钢", "電鋼" }))   return "electric_piano";
        if (hasAny (s, std::array { "piano", "钢琴", "鋼琴" }))       return "piano";
        if (hasAny (s, std::array { "bass", "贝斯", "貝斯" }))        return "bass";
        if (hasAny (s, std::array { "drum", "鼓" }))                  return "drum_kit";
        if (hasAny (s, std::array { "pad", "铺底", "鋪底" }))         return "pad";
        if (hasAny (s, std::array { "lead", "主奏", "主音" }))        return "lead";
        if (hasAny (s, std::array { "pluck", "拨", "撥" }))           return "pluck";
        return {};
    }

    Json currentTrack (const Json& project, int track)
    {
        const auto* tracks = trackList (project);
        return tracks != nullptr && track >= 1 && track <= static_cast<int> (tracks->size())
                 ? tracks->at (static_cast<std::size_t> (track) - 1) : Json::object();
    }
}

std::string fillSystemPrompt (std::string text, const Json& project)
{
    replaceAll (text, "{tempo}", number (project.is_object() ? project.value ("tempo_bpm", 120.0) : 120.0));
    const auto tracks = listTracks (project);
    replaceAll (text, "{tracks}", tracks.empty() ? "没有音轨" : tracks);
    return text;
}

std::string buildGrammar()
{
    return "root ::= \"{\\\"action\\\": \\\"\" ( refuse | ask | act ) \"}\"\n"
           "refuse ::= \"refuse\\\", \\\"reason\\\": \" string\n"
           "ask ::= \"ask\\\", \\\"question\\\": \" string\n"
           "act ::= [a-z] [a-z_]{2,30} \"\\\", \\\"params\\\": {\" ( pair ( \", \" pair ){0,5} )? \"}\"\n"
           "pair ::= \"\\\"\" [a-z] [a-z_]{1,30} \"\\\": \" ( string | number | \"true\" | \"false\" )\n"
           "string ::= \"\\\"\" [^\"\\\\\\x7F\\x00-\\x1F]{0,80} \"\\\"\"\n"
           "number ::= \"-\"? [0-9]{1,6} ( \".\" [0-9]{1,3} )?\n";
}

Result toPlan (const std::string& answer, const std::string& request, const ToolRegistry& tools, const Json& project, Plan& out)
{
    const auto j = Json::parse (answer, nullptr, false);
    if (! j.is_object() || ! j.contains ("action") || ! j.at ("action").is_string())
        return Result::fail ("这句我没听懂，换个说法试试？");

    const auto action = j.at ("action").get<std::string>();
    const auto text = [&j] (const char* key, const char* otherwise)
    {
        return j.contains (key) && j.at (key).is_string() && ! j.at (key).get<std::string>().empty()
                 ? j.at (key).get<std::string>() : std::string (otherwise);
    };
    if (action == "ask")    return Result::fail (text ("question", "你说的是哪一个？"));
    if (action == "refuse") return Result::fail (text ("reason", "这个我还不会。想知道我会什么，可以问「你会什么」。"));
    if (action == "undo" || action == "redo" || action == "stop" || action == "export_wav")
        return Result::fail ("这个直接按上面的按钮最快，我只负责改谱和音轨。");

    const auto* spec = [&]() -> const ToolSpec*
    {
        for (const auto* s : tools.list())
            if (s->name == action && s->modifiesProject)
                return s;
        return nullptr;
    }();
    if (spec == nullptr)
        return Result::fail ("这个我还不会。想知道我会什么，可以问「你会什么」。");

    auto params = j.contains ("params") && j.at ("params").is_object() ? j.at ("params") : Json::object();
    PlanStep step;
    step.tool = action;
    auto& args = step.arguments;
    const auto takes = [spec] (const char* name)
    {
        return std::any_of (spec->parameters.begin(), spec->parameters.end(), [name] (const auto& p) { return p.name == name; });
    };

    // The model rarely asks when it is unsure, so what cannot be guessed is asked
    // here: deleting needs the user's own word for it, and a clip its number
    // (the model is not shown the clips, so any number it gives is made up).
    if ((action.starts_with ("delete_") || action.starts_with ("remove_")) && ! saysDelete (request))
        return Result::fail ("你是要删掉东西吗？要的话，请说「删掉」和要删哪一个。");
    for (const auto& p : spec->parameters)
        if (p.name == "clip" || p.name == "clip_id")
            if (const auto clip = numberParam (params, { p.name.c_str() }); ! clip || ! saysNumber (request, *clip))
            {
                if (p.required)
                    return Result::fail ("你说的是哪个片段？我分不出来，请直接在画面上点它来改。");
                params.erase (p.name);   // the track the user named decides
            }

    // Which track? The user's words decide, not the model's guess.
    int track = 0;
    std::string corrected;
    if (takes ("track") && action != "move_clip")
    {
        const auto named = namedTracks (request, project);
        if (named.empty())
            return Result::fail ("你说的是哪一轨？现在有：" + listTracks (project));
        if (named.size() > 1)
            return Result::fail ("有好几轨都像你说的：" + listTracks (project, named) + "。你要哪一轨？");
        track = named.front();
        args["track"] = track;
        if (const auto guessed = numberParam (params, { "track" }); guessed && static_cast<int> (*guessed) != track)
            corrected = "，照你说的名字";
    }

    const bool exact = saysHowMuch (request);

    if (action == "set_track_volume" || action == "set_master_volume")
    {
        const auto db = numberParam (params, { "volume_db", "db", "volume" });
        if (! db) return Result::fail ("要调到多大声？说个 dB 数字，或者说大一点、小一点。");
        if (action == "set_master_volume")
            args[exact ? "db" : "change_db"] = *db;
        else if (exact)
            args["db"] = *db;
        else
            args["db"] = std::clamp (currentTrack (project, track).value ("volume_db", 0.0) + *db, -60.0, 6.0);
    }
    else if (action == "set_track_pan")
    {
        const auto pan = numberParam (params, { "pan" });
        if (! pan) return Result::fail ("要往左还是往右？");
        auto wanted = *pan / 100.0;   // the model speaks -100..100
        if (has (request, "最") && wanted != 0.0)   // "all the way": it sometimes says only a bit
            wanted = wanted < 0.0 ? -1.0 : 1.0;
        args["pan"] = std::clamp (exact ? wanted : currentTrack (project, track).value ("pan", 0.0) + wanted, -1.0, 1.0);
    }
    else if (action == "set_track_mute" || action == "set_track_solo")
    {
        const char* key = action == "set_track_mute" ? "muted" : "solo";
        args[key] = params.contains (key) && params.at (key).is_boolean() ? params.at (key).get<bool>() : true;
    }
    else if (action == "set_instrument")
    {
        const auto preset = params.contains ("instrument") && params.at ("instrument").is_string()
                              ? instrumentPreset (params.at ("instrument").get<std::string>()) : std::string();
        if (preset.empty()) return Result::fail ("内建的声音有：钢琴、电钢琴、贝斯、铺底、主奏、拨弦、鼓。要换成哪个？");
        args["instrument"] = preset;
    }
    else if (action == "set_tempo")
    {
        const auto bpm = numberParam (params, { "bpm", "tempo" });
        const auto now = project.is_object() ? project.value ("tempo_bpm", 120.0) : 120.0;
        if (! bpm) return Result::fail ("要改成多快？说个数字。");
        if (exact)
            args["bpm"] = *bpm;
        else if (has (request, "快"))
            args["change_bpm"] = 5;
        else if (has (request, "慢"))
            args["change_bpm"] = -5;
        else if (std::abs (*bpm - now) < 0.01)
            return Result::fail ("要改成多快？说个数字。");
        else
            args["bpm"] = *bpm;
    }
    else if (action != "add_track")   // its "track" is only where the model thinks it lands
    {
        for (const auto& [key, value] : params.items())
            if (key != "track" && takes (key.c_str()))
                args[key] = value;
    }

    for (const auto& p : spec->parameters)
        if (p.required && ! args.contains (p.name))
            return Result::fail ("这句还少了东西，我做不了。说得再清楚一点？");

    // The preview says which track and what value, so a mistake can be seen before Apply.
    if (track > 0)
        step.explanation = "第 " + std::to_string (track) + " 轨 " + trackName (currentTrack (project, track)) + corrected;
    for (const auto& [key, value] : args.items())
        if (key != "track")
        {
            const auto text = value.is_string() ? value.get<std::string>() : value.is_number() ? number (value.get<double>()) : value.dump();
            step.explanation += (step.explanation.empty() ? "" : "，") + key + " " + text;
        }

    Plan plan;
    plan.request = request;
    plan.summary = "Aurora：" + request;
    plan.steps.push_back (std::move (step));
    out = std::move (plan);
    return Result::ok();
}

Result lookBack (const PlanStep& step, const Json& project, std::string& found)
{
    found.clear();
    struct Check { const char* tool; const char* argument; const char* field; const char* words; };
    static constexpr std::array<Check, 6> checks { {
        { "set_track_volume", "db", "volume_db", "音量 dB" }, { "set_track_pan", "pan", "pan", "声像" },
        { "set_track_mute", "muted", "muted", "静音" },       { "set_track_solo", "solo", "solo", "独奏" },
        { "set_master_volume", "db", "master_volume_db", "总音量 dB" }, { "set_tempo", "bpm", "tempo_bpm", "速度" } } };

    const auto check = std::find_if (checks.begin(), checks.end(), [&step] (const Check& c) { return step.tool == c.tool; });
    if (check == checks.end() || ! project.is_object() || ! step.arguments.contains (check->argument))
        return Result::ok();   // nothing to compare ("a bit louder" has no one right value)

    const auto trackNumber = step.arguments.contains ("track") && step.arguments.at ("track").is_number_integer()
                               ? step.arguments.at ("track").get<int>() : 0;
    const auto place = trackNumber > 0 ? currentTrack (project, trackNumber) : project;
    const auto name = trackNumber > 0 ? "第 " + std::to_string (trackNumber) + " 轨 " + trackName (place) + "：" : std::string();
    if (! place.contains (check->field))
        return trackNumber > 0 ? Result::fail (name + "看不到这一轨了") : Result::ok();

    const auto& wanted = step.arguments.at (check->argument);
    const auto& now = place.at (check->field);
    const auto write = [] (const Json& v) { return v.is_boolean() ? std::string (v.get<bool>() ? "开" : "关") : v.is_number() ? number (v.get<double>()) : v.dump(); };
    const bool same = wanted.is_number() && now.is_number() ? std::abs (wanted.get<double>() - now.get<double>()) < 0.011 : wanted == now;
    if (! same)
        return Result::fail (name + check->words + " 现在是 " + write (now) + "，不是 " + write (wanted));
    found = name + check->words + " " + write (now);
    return Result::ok();
}

} // namespace aurora::agent::adapter
