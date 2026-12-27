// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/BrainTalk.h"

#include "aurora/agent/AdapterAgent.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>

namespace aurora::agent::brain
{

using core::Result;

namespace
{
    template <std::size_t N>
    bool hasAny (const std::string& text, const std::array<const char*, N>& parts)
    {
        return std::any_of (parts.begin(), parts.end(), [&text] (const char* p) { return text.find (p) != std::string::npos; });
    }

    std::string text (const Json& object, const char* key)
    {
        const auto it = object.is_object() ? object.find (key) : object.end();
        return object.is_object() && it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
    }

    std::optional<double> number (const Json& object, const char* key)
    {
        if (! object.is_object() || ! object.contains (key) || ! object.at (key).is_number())
            return {};
        const auto v = object.at (key).get<double>();
        return std::isfinite (v) ? std::optional<double> (v) : std::nullopt;
    }

    std::string written (double v)
    {
        std::ostringstream s;
        s << std::round (v * 100.0) / 100.0;
        return s.str();
    }

    const Json& tracksOf (const Json& project)
    {
        static const Json none = Json::array();
        return project.is_object() && project.contains ("tracks") && project.at ("tracks").is_array() ? project.at ("tracks") : none;
    }

    /** Lower case, without spaces and the marks around a short line. */
    std::string bare (const std::string& said)
    {
        std::string out;
        for (const char c : said)
            if (c != ' ' && c != '\t' && c != '.' && c != '!' && c != ',' && c != '?' && c != '~')
                out += c >= 'A' && c <= 'Z' ? static_cast<char> (c - 'A' + 'a') : c;
        for (const std::string mark : { "。", "！", "，", "～", "、", "　", "吧", "啦", "喔", "哦", "一下", "請", "请", "幫我", "帮我" })
            for (auto at = out.find (mark); at != std::string::npos; at = out.find (mark))
                out.erase (at, mark.size());
        return out;
    }

    template <std::size_t N>
    bool isOneOf (const std::string& said, const std::array<const char*, N>& lines)
    {
        const auto s = bare (said);
        return std::any_of (lines.begin(), lines.end(), [&s] (const char* l) { return s == l; });
    }

    Reply say (std::string words)
    {
        Reply r;
        r.text = std::move (words);
        return r;
    }

    Reply change (const std::string& said, std::vector<PlanStep> steps)
    {
        Reply r;
        r.kind = Reply::Kind::change;
        r.plan.request = said;
        r.plan.summary = "Aurora：" + said;
        r.plan.steps = std::move (steps);
        return r;
    }

    /** "3/4", or two numbers under whatever names the model chose. */
    std::optional<std::pair<int, int>> timeSignature (const Json& params, const std::string& said)
    {
        const auto fits = [] (double top, double bottom) { return top >= 1 && top <= 32 && (bottom == 1 || bottom == 2 || bottom == 4 || bottom == 8 || bottom == 16 || bottom == 32); };
        const auto split = [&fits] (const std::string& s) -> std::optional<std::pair<int, int>>
        {
            const auto slash = s.find ('/');
            if (slash == std::string::npos) return {};
            auto from = slash;
            while (from > 0 && s[from - 1] >= '0' && s[from - 1] <= '9') --from;
            const auto top = std::atoi (s.substr (from, slash - from).c_str()), bottom = std::atoi (s.substr (slash + 1, 3).c_str());
            return fits (top, bottom) ? std::optional (std::pair (top, bottom)) : std::nullopt;
        };
        if (const auto s = split (said)) return s;
        for (const auto& [key, value] : params.items())
            if (value.is_string())
                if (const auto s = split (value.get<std::string>())) return s;
        const auto top = number (params, "numerator"), bottom = number (params, "denominator");
        if (top && bottom && fits (*top, *bottom))
            return std::pair (static_cast<int> (*top), static_cast<int> (*bottom));
        return {};
    }

    /** The steps for a new track with a name, a sound, or both. */
    std::vector<PlanStep> addTrackSteps (const std::string& name, const Json& project)
    {
        const auto preset = adapter::instrumentPreset (name);
        // A singer or a guitar is recorded; everything else is played by the built-in sounds.
        const bool recorded = preset.empty() && hasAny (name, std::array { "唱", "人声", "人聲", "吉他", "录音", "錄音", "vocal", "Vocal", "guitar", "Guitar", "Audio", "audio" });
        const auto place = static_cast<int> (tracksOf (project).size()) + 1;
        std::vector<PlanStep> steps { { "add_track", { { "kind", recorded ? "audio" : "instrument" } }, "在最下面加一轨" } };
        if (! preset.empty() && preset != "piano")
            steps.push_back ({ "set_instrument", { { "track", place }, { "instrument", preset } }, "换成" + name + "的声音" });
        if (! name.empty())
            steps.push_back ({ "rename_track", { { "track", place }, { "name", name } }, "取名「" + name + "」" });
        return steps;
    }
}

//==============================================================================
Result parseSetup (const std::string& json, Setup& out)
{
    const auto j = Json::parse (json, nullptr, false);
    const auto strings = [&j] (const char* key)
    {
        std::vector<std::string> all;
        if (j.is_object() && j.contains (key))
        {
            if (j.at (key).is_string())
                all.push_back (j.at (key).get<std::string>());
            else if (j.at (key).is_array())
                for (const auto& s : j.at (key))
                    if (s.is_string()) all.push_back (s.get<std::string>());
        }
        return all;
    };
    Setup s { text (j, "name"), strings ("program"), strings ("arguments") };
    if (s.programs.empty())
        return Result::fail ("Aurora 新大脑的设定档读不懂。");
    out = std::move (s);
    return Result::ok();
}

bool parseHello (const std::string& json, Hello& out)
{
    const auto j = Json::parse (json, nullptr, false);
    if (! j.is_object())
        return false;
    Hello h;
    h.error = text (j, "error");
    h.token = text (j, "token");
    h.port = static_cast<int> (number (j, "port").value_or (0));
    if (h.error.empty() && (h.port < 1 || h.port > 65535 || h.token.empty()))
        return false;
    out = std::move (h);
    return true;
}

std::optional<Reply::Kind> buttonFor (const std::string& said)
{
    using Kind = Reply::Kind;
    if (isOneOf (said, std::array { "复原", "復原", "撤销", "撤銷", "还原", "還原", "undo", "上一步", "退回", "退回上一步", "回上一步", "退一步" })) return Kind::undo;
    if (isOneOf (said, std::array { "重做", "redo", "取消复原", "取消復原" })) return Kind::redo;
    if (isOneOf (said, std::array { "停", "停止", "暂停", "暫停", "停下来", "停下來", "别放了", "別放了", "stop", "pause" })) return Kind::stop;
    if (isOneOf (said, std::array { "播放", "播", "放来听", "放來聽", "放来听听", "放來聽聽", "放给我听", "放給我聽", "播来听", "播來聽", "play", "playit" })) return Kind::play;
    if (isOneOf (said, std::array { "存档", "存檔", "保存", "储存", "儲存", "存起来", "存起來", "存", "save", "saveit", "savetheproject" })) return Kind::save;
    return {};
}

void finishRulePlan (Plan& plan, const std::string& said, const Json& project)
{
    for (auto& step : plan.steps)
        if (const auto by = number (step.arguments, "change_db"); by && step.tool == "set_track_volume")
        {
            int place = 0;
            for (const auto& t : tracksOf (project))
                if (++place; number (step.arguments, "track") == place || (step.arguments.contains ("track_name") && step.arguments.at ("track_name") == t.value ("name", Json())))
                {
                    step.arguments.erase ("change_db");
                    step.arguments["db"] = std::clamp (number (t, "volume_db").value_or (0.0) + *by, -60.0, 6.0);
                    break;
                }
        }

    if (plan.steps.size() != 1 || plan.steps.front().tool != "add_track")
        return;

    std::string name;
    for (const std::string mark : { "名字叫做", "名字叫", "叫做", "叫", "取名", "named ", "called " })
        if (const auto at = said.find (mark); at != std::string::npos)
        {
            name = said.substr (at + mark.size());
            for (const std::string end : { "。", "，", "！", "吧", ".", ",", "!" })
                name = name.substr (0, name.find (end));
            for (const std::string quote : { "「", "」", "\"", "“", "”", " " })
                for (auto q = name.find (quote); q != std::string::npos; q = name.find (quote))
                    name.erase (q, quote.size());
            break;
        }
    if (name.empty())
        for (const char* word : { "电钢琴", "電鋼琴", "钢琴", "鋼琴", "贝斯", "貝斯", "鼓", "铺底", "鋪底", "主奏", "拨弦", "撥弦", "吉他", "主唱", "人声", "人聲",
                                  "electric piano", "piano", "bass", "drums", "drum", "pad", "lead", "pluck", "guitar", "vocal" })
            if (said.find (word) != std::string::npos)
            {
                name = word;
                break;
            }
    if (! name.empty() && name.size() <= 60)
        plan.steps = addTrackSteps (name, project);
}

bool mayAnswer (TalkKind kind)
{
    return kind == TalkKind::greeting || kind == TalkKind::thanks || kind == TalkKind::goodbye || kind == TalkKind::sad;
}

bool saysLeaveIt (const std::string& said)
{
    return isOneOf (said, std::array { "取消", "不要", "不要了", "算了", "算了不要", "先不要", "不用", "不用了", "先不用", "不", "no", "nope", "cancel", "nevermind" });
}

//==============================================================================
void Talk::add (const std::string& said, Json answer, bool onlyShown)
{
    turns.push_back ({ said, std::move (answer), onlyShown });
    if (turns.size() > longest)
        turns.erase (turns.begin());
}

void Talk::remember (const std::string& said, const std::string& reply)
{
    add (said, { { "action", "chat" }, { "reply", reply } });
}

void Talk::remember (const std::string& said, const Plan& plan, const Json& project)
{
    // Only one plain step has the same form as the brain's own answers.
    if (plan.steps.size() != 1)
        return remember (said, "好，照你说的准备了 " + std::to_string (plan.steps.size()) + " 步。");
    const auto& step = plan.steps.front();
    Json params = Json::object();
    for (const auto& [key, value] : step.arguments.items())
        if (key != "track" && key != "track_name")
            params[key == "muted" || key == "solo" ? "on" : key] = value;
    if (const auto track = number (step.arguments, "track"); track && *track >= 1 && *track <= static_cast<double> (tracksOf (project).size()))
    {
        params["track"] = text (tracksOf (project).at (static_cast<std::size_t> (*track) - 1), "name");
        params["track_number"] = static_cast<int> (*track);
    }

    // "A bit louder" says by how much; the next line needs to know where that ends up.
    const auto ends = [&] (const char* key, const char* by, double now)
    {
        if (! params.contains (key))
            params[key] = now + number (params, by).value_or (0.0);
        params.erase (by);
    };
    if (step.tool == "set_tempo")
        ends ("bpm", "change_bpm", number (project, "tempo_bpm").value_or (120.0));
    if (step.tool == "set_master_volume")
        ends ("db", "change_db", number (project, "master_volume_db").value_or (0.0));
    add (said, { { "action", step.tool }, { "params", std::move (params) } }, true);
}

void Talk::rememberQuestion (const std::string& said, const std::string& question)
{
    add (said, { { "action", "ask" }, { "question", question } });
}

void Talk::lastWasDone()
{
    if (! turns.empty())
        turns.back().onlyShown = false;
}

void Talk::lastWasNotDone()
{
    if (! turns.empty() && turns.back().onlyShown)
        turns.back() = { turns.back().said, { { "action", "chat" }, { "reply", "好，那先不改。" } } };
}

std::string Talk::request (const std::string& token, const std::string& said, const Json& project, int selectedTrack) const
{
    const auto& all = tracksOf (project);
    Json tracks = Json::array();
    for (const auto& t : all)
    {
        Json one = Json::object();
        for (const char* key : { "name", "kind", "instrument", "muted", "solo", "volume_db", "pan" })
            if (t.contains (key)) one[key] = t.at (key);
        tracks.push_back (std::move (one));
    }
    Json now { { "tracks", tracks } };
    for (const char* key : { "name", "tempo_bpm", "time_signature", "key", "master_volume_db", "playing" })
        if (project.is_object() && project.contains (key)) now[key] = project.at (key);
    if (selectedTrack >= 1 && selectedTrack <= static_cast<int> (all.size()))
        now["selected_track"] = selectedTrack;

    // "Two dB less" starts from what the project says now, not from what was
    // answered then: the user may have moved the fader or undone the change.
    Json history = Json::array();
    for (const auto& turn : turns)
    {
        auto answer = turn.answer;
        if (turn.onlyShown && &turn != &turns.back())
            answer = { { "action", "chat" }, { "reply", "这个最后没有套用。" } };
        else if (! turn.onlyShown && answer.contains ("params") && answer.at ("params").is_object())
        {
            auto& params = answer["params"];
            const auto action = text (answer, "action");
            if (action == "set_tempo" && now.contains ("tempo_bpm")) params["bpm"] = now.at ("tempo_bpm");
            if (action == "set_master_volume" && now.contains ("master_volume_db")) params["db"] = now.at ("master_volume_db");
            if (action == "set_track_volume")
            {
                const auto name = text (params, "track");
                const auto place = static_cast<std::size_t> (number (params, "track_number").value_or (0));
                const Json* found = nullptr;
                for (std::size_t i = 0; i < all.size(); ++i)
                    if (text (all[i], "name") == name && (found == nullptr || i + 1 == place)) found = &all[i];
                if (found != nullptr && found->contains ("volume_db")) params["db"] = found->at ("volume_db");
            }
        }
        history.push_back ({ { "said", turn.said }, { "answer", std::move (answer) } });
    }

    const Json line { { "token", token }, { "said", said }, { "history", std::move (history) }, { "project", std::move (now) } };
    return line.dump (-1, ' ', false, Json::error_handler_t::replace);   // one line: dump writes no line breaks
}

Reply Talk::read (const std::string& answerLine, const std::string& said, const ToolRegistry& tools, const Json& project)
{
    const auto j = Json::parse (answerLine, nullptr, false);
    const auto action = text (j, "action");
    const auto params = j.is_object() && j.contains ("params") && j.at ("params").is_object() ? j.at ("params") : Json::object();
    const bool answersQuestion = ! turns.empty() && text (turns.back().answer, "action") == "ask";
    const auto before = answersQuestion ? turns.back().said : std::string();

    const auto ask = [&] (const std::string& question)
    {
        add (said, { { "action", "ask" }, { "question", question } });
        return say (question);
    };
    const auto answerWith = [&] (const std::string& words)
    {
        remember (said, words);
        return say (words);
    };

    if (action.empty())
        return ask ("这句我没听懂，换个说法试试？");
    if (action == "chat")
        return answerWith (text (j, "reply").empty() ? "嗯，我在听。" : text (j, "reply"));
    if (action == "ask")
        return ask (text (j, "question").empty() ? "你说的是哪一个？" : text (j, "question"));
    if (action == "refuse")
        return answerWith (text (j, "reason").empty() ? "这个我还不会。" : text (j, "reason"));

    // From here on something would happen.
    if (SmallTalk::isNotAnOrder (said))
        return answerWith (SmallTalk::didNothing());

    using Kind = Reply::Kind;
    for (const auto& [name, kind] : { std::pair { "undo", Kind::undo }, std::pair { "redo", Kind::redo }, std::pair { "stop", Kind::stop },
                                      std::pair { "play", Kind::play }, std::pair { "save_project", Kind::save } })
        if (action == name)
        {
            add (said, { { "action", action }, { "params", Json::object() } });
            Reply r;
            r.kind = kind;
            return r;
        }

    if (action == "get_project")
        return answerWith ("现在速度 " + written (number (project, "tempo_bpm").value_or (120.0)) + "，一共 " + std::to_string (tracksOf (project).size()) + " 轨。");
    if (action == "export_wav")
        return answerWith ("要汇出的话，按左上角 File 里的 Export WAV，选好放哪里就行。");

    const auto& known = tools.list();
    const auto spec = std::find_if (known.begin(), known.end(), [&action] (const ToolSpec* s) { return s->name == action && s->modifiesProject; });
    static constexpr std::array handled { "set_tempo", "set_time_signature", "rename_project", "add_track", "delete_track", "set_instrument", "set_track_volume",
                                          "set_track_pan", "set_track_mute", "set_track_solo", "set_master_volume" };
    if (spec == known.end() || std::find (handled.begin(), handled.end(), action) == handled.end())
        return answerWith ("这个我还不能用说的帮你做，先在画面上点它来改。");

    // Which track(s)? The user's own words win over the model.
    std::vector<int> places;
    const auto& all = tracksOf (project);
    if (action.find ("_track_") != std::string::npos || action == "delete_track" || action == "set_instrument")
    {
        const auto wanted = params.contains ("track") ? params.at ("track") : Json();
        for (const auto& one : wanted.is_array() ? wanted : Json::array ({ wanted }))
            if (one.is_number_integer())
                if (const auto n = one.get<long long>(); n >= 1 && n <= static_cast<long long> (all.size())
                                                         && std::find (places.begin(), places.end(), static_cast<int> (n)) == places.end())
                    places.push_back (static_cast<int> (n));
        const auto named = adapter::namedTracks (said, project);
        const bool contradicts = ! named.empty() && std::none_of (places.begin(), places.end(), [&named] (int p) { return std::find (named.begin(), named.end(), p) != named.end(); });
        // set_instrument names a sound, and that sound may also be a track's name.
        if (places.empty() || (contradicts && action != "set_instrument"))
            return ask (all.empty() ? "现在还没有音轨，要先加一轨吗？" : "你说的是哪一轨？");
        if (named.size() > 1 && places.size() == 1 && action != "set_instrument")
            return ask ("有好几轨都像你说的，你要第几轨？");
        if (places.size() > 1 && (action == "delete_track" || action == "set_instrument"))
            return ask ("一次先处理一轨，你要先弄哪一轨？");
    }
    if (action == "delete_track" && ! adapter::saysDelete (said) && ! adapter::saysDelete (before))
        return ask ("你是要删掉东西吗？要的话，请说「删掉」和要删哪一个。");

    std::vector<PlanStep> steps;
    const auto onEach = [&] (const char* key, const Json& value, const std::string& words)
    {
        for (const int place : places)
            steps.push_back ({ action, { { "track", place }, { key, value } },
                               "第 " + std::to_string (place) + " 轨 " + text (all.at (static_cast<std::size_t> (place) - 1), "name") + "，" + words });
    };

    if (action == "set_tempo")
    {
        const auto bpm = number (params, "bpm");
        if (! bpm) return ask ("要改成多快？说个数字。");
        steps.push_back ({ action, { { "bpm", *bpm } }, "速度 " + written (*bpm) });
    }
    else if (action == "set_master_volume" || action == "set_track_volume")
    {
        const auto db = number (params, "db");
        if (! db) return ask ("要调到多大声？说个 dB 数字，或者说大一点、小一点。");
        if (action == "set_master_volume")
            steps.push_back ({ action, { { "db", *db } }, "总音量 " + written (*db) + " dB" });
        else
            onEach ("db", *db, "音量 " + written (*db) + " dB");
    }
    else if (action == "set_track_mute" || action == "set_track_solo")
    {
        const bool mute = action == "set_track_mute";
        if (! params.contains ("on") || ! params.at ("on").is_boolean())
            return ask (mute ? "要静音，还是要打开？" : "要单独听它，还是恢复？");
        const auto on = params.at ("on").get<bool>();
        onEach (mute ? "muted" : "solo", on, std::string (on ? "" : "取消") + (mute ? "静音" : "独奏"));
    }
    else if (action == "set_track_pan")
    {
        std::optional<double> pan;
        for (const auto& [key, value] : params.items())
            if (key != "track" && value.is_number()) pan = value.get<double>();
        const bool left = hasAny (said, std::array { "左", "left" }), right = hasAny (said, std::array { "右", "right" });
        if (hasAny (said, std::array { "中间", "中間", "正中", "置中", "center", "centre" }))
            pan = 0.0;
        else if (left != right)
        {
            auto far = std::abs (pan.value_or (0.0));
            if (far > 1.0) far /= 100.0;
            if (hasAny (said, std::array { "最", "全", "all the way", "hard" })) far = 1.0;
            pan = std::clamp (far < 0.01 ? 0.3 : far, 0.0, 1.0) * (left ? -1.0 : 1.0);
        }
        else
            pan.reset();
        if (! pan) return ask ("要往左还是往右？");
        onEach ("pan", *pan, "左右 " + written (*pan));
    }
    else if (action == "set_instrument")
    {
        const auto preset = adapter::instrumentPreset (text (params, "instrument"));
        if (preset.empty()) return ask ("内建的声音有：钢琴、电钢琴、贝斯、铺底、主奏、拨弦、鼓。要换成哪个？");
        onEach ("instrument", preset, "换成" + text (params, "instrument"));
    }
    else if (action == "delete_track")
    {
        steps.push_back ({ action, { { "track", places.front() } }, "第 " + std::to_string (places.front()) + " 轨 " + text (all.at (static_cast<std::size_t> (places.front()) - 1), "name") });
    }
    else if (action == "rename_project")
    {
        if (text (params, "name").empty()) return ask ("歌名要叫什么？");
        steps.push_back ({ action, { { "name", text (params, "name") } }, "歌名「" + text (params, "name") + "」" });
    }
    else if (action == "set_time_signature")
    {
        const auto beats = timeSignature (params, said);
        if (! beats) return ask ("要几拍？例如 3/4 或 6/8。");
        steps.push_back ({ action, { { "numerator", beats->first }, { "denominator", beats->second } },
                           "拍号 " + std::to_string (beats->first) + "/" + std::to_string (beats->second) });
    }
    else   // add_track
        steps = addTrackSteps (text (params, "name"), project);

    // Remembered with the track's name: numbers move when a track goes.
    auto kept = params;
    if (! places.empty())
    {
        kept["track"] = text (all.at (static_cast<std::size_t> (places.front()) - 1), "name");
        kept["track_number"] = places.front();
    }
    add (said, { { "action", action }, { "params", std::move (kept) } }, true);
    return change (said, std::move (steps));
}

} // namespace aurora::agent::brain
