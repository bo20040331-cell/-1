// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/OperationLog.h"
#include "aurora/agent/Sha256.h"

#include <cmath>
#include <string_view>
#include <utility>

namespace aurora::agent
{
namespace
{
    constexpr std::size_t longestText = 2000, longestValue = 4000;

    std::string shorter (std::string s)
    {
        if (s.size() <= longestText)
            return s;
        auto end = longestText;
        while (end > 0 && (static_cast<unsigned char> (s[end]) & 0xC0) == 0x80)
            --end;   // not in the middle of a character
        return s.substr (0, end) + "...";
    }

    std::string asText (const Json& j)   { return j.dump (-1, ' ', false, Json::error_handler_t::replace); }

    std::string fingerprint (const Json& reading)   { return Sha256::ofText (asText (reading)).substr (0, 16); }

    void compareInto (const Json& a, const Json& b, const std::string& path, OperationLog::Difference& out)
    {
        if (a == b)
            return;
        if (a.is_object() && b.is_object())
        {
            for (const auto& [key, value] : a.items())
                compareInto (value, b.contains (key) ? b.at (key) : Json(), path.empty() ? key : path + "/" + key, out);
            for (const auto& [key, value] : b.items())
                if (! a.contains (key))
                    compareInto (Json(), value, path.empty() ? key : path + "/" + key, out);
            return;
        }
        // Lists of things (tracks, clips), counted from 1 as the user does.
        if (a.is_array() && b.is_array() && a.size() == b.size() && ! a.empty() && a.front().is_object())
        {
            for (std::size_t i = 0; i < a.size(); ++i)
                compareInto (a[i], b[i], path + "/" + std::to_string (i + 1), out);
            return;
        }
        const auto kept = [] (const Json& v)
        {
            if (asText (v).size() <= longestValue)
                return v;
            return Json { { "size", v.size() }, { "sha256", fingerprint (v) } };
        };
        out.before[path] = kept (a);
        out.after[path] = kept (b);
    }
}

void OperationLog::open (Writer w, Clock c, std::string idPrefix, std::string a, std::string c2)
{
    writer = std::move (w);
    clock = std::move (c);
    prefix = std::move (idPrefix);
    app = std::move (a);
    commit = std::move (c2);
    begun.reset();
    turn = {};
    waiting.reset();
}

void OperationLog::setTurn (std::string by, std::string said, Json answer)
{
    auto heard = by == "brain" ? std::exchange (turn.heard, {}) : std::string();   // nobody else heard it
    turn = { std::move (by), shorter (std::move (said)), nullptr, nullptr, std::move (heard) };
    if (! answer.is_object())
        return;
    if (answer.contains ("trace"))
    {
        turn.trace = answer["trace"];
        if (turn.trace.is_object() && turn.trace.contains ("heard") && turn.trace["heard"].is_string())
            turn.heard = turn.trace["heard"].get<std::string>();
        answer.erase ("trace");
    }
    turn.answer = std::move (answer);
}

std::string OperationLog::write (const char* kind, bool ok, const std::string& error, const char* failureType, Json more, const Turn* from)
{
    if (! writer)
        return {};
    const auto& t = from != nullptr ? *from : turn;
    const auto id = prefix + "-" + std::to_string (++count);
    Json line;
    for (const char* name : { "test_id", "parent_run_id", "agent", "model_version", "commit", "test_material_id", "segment", "task", "expected_result",
                              "parameters", "elapsed_ms", "error", "artifact_refs", "scores", "metrics", "reviewer", "failure_type",
                              "fix_suggestion", "retest_run_id", "review_status" })
        line[name] = nullptr;
    line["schema_version"] = 2;
    line["log_type"] = kind;
    line["run_id"] = id;
    line["timestamp"] = clock ? clock() : std::string();
    line["DAW_version"] = app;
    line["action"] = kind;
    line["success"] = ok;
    // Other AI apps come in by MCP; everybody else speaks inside AURORA.
    line["interface"] = t.by.empty() || t.by == "brain" || t.by == "GPT" || t.by == "aurora" ? "AURORA" : "MCP";
    if (! commit.empty())
        line["commit"] = commit;
    if (! ok)
        line["failure_type"] = failureType;
    if (! brain.empty() && (t.by == "brain" || t.by == "GPT" || std::string_view (kind) == "listen"))
        line["model_version"] = brain;
    if (! error.empty())        line["error"] = shorter (error);
    if (! t.by.empty())         line["agent"] = t.by;
    if (! t.trace.is_null() && asText (t.trace).size() <= longestValue)
        line["trace"] = t.trace;
    line.update (more);
    writer (asText (line));
    return id;
}

void OperationLog::listened (const std::string& source, double seconds, const core::Result& r, const std::string& heard, std::optional<double> elapsedMs)
{
    turn.heard = r.wasOk() ? heard : std::string();
    Json more { { "parameters", { { "source", source }, { "seconds", seconds } } } };
    if (elapsedMs)
        more["elapsed_ms"] = std::round (*elapsedMs);
    if (r.wasOk())
        more["heard"] = heard;
    const Turn nobody;
    (void) write ("listen", r.wasOk(), r.getError(), elapsedMs ? "not_heard" : "too_short", std::move (more), &nobody);
}

void OperationLog::talked()                        { (void) write ("chat", true, {}, ""); }
void OperationLog::broke (const std::string& why)  { (void) write ("error", false, why, "no_answer"); }

void OperationLog::pressed (const std::string& button, const core::Result& r)
{
    (void) write ("button", r.wasOk(), r.getError(), "nothing_to_do", { { "said", turn.said }, { "action", button } });
}

void OperationLog::jammed (const std::string& input, double seconds, float peak, std::uint32_t notes, std::optional<double> bpm)
{
    const auto round = [] (double v, double by) { return std::round (v * by) / by; };
    const bool sound = peak > 0.005f;
    const Turn nobody;
    (void) write ("jam", notes > 0, notes > 0 ? "" : sound ? "Sound came in, but no note was recognised" : "No sound came in", sound ? "no_note_recognised" : "no_sound",
                  { { "action", "guitar" }, { "parameters", { { "input", input }, { "seconds", round (seconds, 10.0) } } },
                    { "metrics", { { "peak", round (peak, 10000.0) }, { "notes", notes }, { "players_bpm", bpm ? Json (round (*bpm, 10.0)) : Json() } } } }, &nobody);
}

namespace
{
    Json about (const std::string& said, const Json& answer, const std::string& heard, const Json& plan)
    {
        Json more { { "said", said }, { "parameters", asText (plan).size() <= 65536 ? plan : Json ("too long") } };
        // What it does, by the tools' names.
        std::string tools;
        if (plan.is_object() && plan.contains ("steps") && plan["steps"].is_array())
            for (const auto& s : plan["steps"])
                if (s.is_object() && s.contains ("tool") && s["tool"].is_string())
                    tools += (tools.empty() ? "" : "+") + s["tool"].get<std::string>();
        if (! tools.empty())
            more["action"] = shorter (tools);
        if (! answer.is_null() && asText (answer).size() <= 65536)
            more["answer"] = answer;
        if (! heard.empty())
            more["heard"] = heard;
        return more;
    }
}

void OperationLog::refused (const Json& plan, const std::string& why)
{
    auto more = about (turn.said, turn.answer, turn.heard, plan);
    more["check"] = "failed";
    (void) write ("command", false, why, plan.is_null() ? "declined" : "check_failed", std::move (more));
}

void OperationLog::proposed (const Json& plan)
{
    if (! writer)
        return;
    left ("Another request came first");
    waiting = Waiting { turn, plan };
}

void OperationLog::left (const std::string& why)
{
    if (! waiting)
        return;
    const auto w = std::exchange (waiting, std::nullopt);
    auto more = about (w->turn.said, w->turn.answer, w->turn.heard, w->plan);
    more["check"] = "passed";
    more["applied"] = false;
    (void) write ("command", false, why, "not_carried_out", std::move (more), &w->turn);
}

void OperationLog::ran (const ExecutionReport& report, const Json& before, const Json& after,
                        commands::CommandBus::HistoryPosition positionBefore, commands::CommandBus::HistoryPosition positionAfter)
{
    const auto w = std::exchange (waiting, std::nullopt).value_or (Waiting { turn, nullptr });
    auto more = about (w.turn.said, w.turn.answer, w.turn.heard, w.plan);
    more["check"] = "passed";
    more["applied"] = report.succeeded;
    more["steps"] = report.stepsApplied;
    if (const auto b = std::exchange (begun, std::nullopt))
        more["elapsed_ms"] = std::round (std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - *b).count());
    if (report.failedStep >= 0)
        more["failed_step"] = report.failedStep + 1;
    auto difference = compare (before, after);
    more["before"] = std::move (difference.before);
    more["after"] = std::move (difference.after);
    const auto was = fingerprint (before), is = fingerprint (after);
    more["state_before"] = was;
    more["state_after"] = is;
    more["undoable"] = positionAfter != positionBefore;
    const auto id = write ("command", report.succeeded, report.error, "execution_failed", std::move (more), &w.turn);
    if (report.succeeded && positionAfter != positionBefore && ! id.empty())
        done[positionAfter] = { id, was, is };
}

void OperationLog::historyMoved (const commands::CommandBus& bus, const std::function<Json()>& read)
{
    const auto position = bus.getHistoryPosition();
    const auto redoSteps = bus.getNumRedoSteps();
    const auto from = std::exchange (lastPosition, position);
    const bool undone = redoSteps > std::exchange (lastRedoSteps, redoSteps);
    if (! writer || from == position)
        return;
    // A step's number never comes twice: one that was seen before and is on top again was redone.
    const auto found = done.find (undone ? from : position);
    if (found == done.end())
        return;
    const auto& d = found->second;
    const auto now = fingerprint (read());
    const bool restored = now == (undone ? d.stateBefore : d.stateAfter);
    const Turn nobody;
    (void) write (undone ? "undo" : "redo", restored, restored ? "" : "The project is not as it was", "not_restored",
                  { { "parent_run_id", d.id }, { "restored", restored }, { "state_after", now } }, &nobody);
}

Json OperationLog::reading (Json project, Json notes)
{
    if (project.is_object())
    {
        for (const char* k : { "unsaved_changes", "saved_before", "playing", "playhead_beat" })
            project.erase (k);
        for (const char* clips : { "midi_clips", "audio_clips" })
            if (project.contains (clips) && project[clips].is_array())
                for (auto& c : project[clips])
                    if (c.is_object())
                        c.erase ("clip_id");
    }
    if (notes.is_object() && notes.contains ("tracks"))
        project["notes"] = std::move (notes["tracks"]);
    return project;
}

OperationLog::Difference OperationLog::compare (const Json& before, const Json& after)
{
    Difference d;
    compareInto (before, after, {}, d);
    return d;
}

} // namespace aurora::agent
