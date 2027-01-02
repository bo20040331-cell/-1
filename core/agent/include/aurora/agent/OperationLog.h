// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/Agent.h"
#include "aurora/agent/ToolRegistry.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>

namespace aurora::agent
{

/** Writes down everything an AI (or AURORA's own rules) was asked to do in the
    project, one line of JSON each: what worked, what failed, what was not wanted,
    and what was taken back (docs/AI_AGENT.md, "操作記錄").

        {"v": 1, "id", "time", "app", "brain", "kind": "command" | "button" | "listen" | "chat" | "error"
                                                        | "undo" | "redo",
         "by", "trace", "heard", "said", "answer", "check", "ok", "error", "before", "after", "ref"}

    Talk is only counted, never written: a "chat" or "error" line has no words in it.
    The lines stay on this computer. Plain C++; message thread only. */
class OperationLog
{
public:
    using Writer = std::function<void (const std::string& line)>;
    using Clock = std::function<std::string()>;

    /** @param idPrefix different for every start of AURORA, so that no id comes twice */
    void open (Writer, Clock, std::string idPrefix, std::string app);
    bool isOpen() const noexcept                 { return writer != nullptr; }
    /** Which brain answers: its files' checksum. */
    void setBrain (std::string b)                { brain = std::move (b); }

    /** What the next lines belong to: the brain's own note about its answer, if any. */
    void setTurn (std::string by, std::string said, Json answer = nullptr);
    /** The next plan is not this turn's. */
    void endTurn()                               { turn = {}; }

    /** AURORA let the brain hear something. `heard` may be empty: nothing it was sure of. */
    void listened (const std::string& source, double seconds, const core::Result&, const std::string& heard);
    /** Only that there was talk. */
    void talked();
    /** No answer, or one nobody can read. */
    void broke (const std::string& why);
    /** Play, stop, save, and undo or redo with nothing there. */
    void pressed (const std::string& button, const core::Result&);

    /** A plan that did not pass the check, or that the brain itself declined. */
    void refused (const Json& plan, const std::string& why);
    /** A plan passed the check and waits for the user. One that still waits is left. */
    void proposed (const Json& plan);
    /** It was not carried out. Nothing happens when none waits. */
    void left (const std::string& why);
    /** It ran. `before` and `after` are readings of the project (see reading()). */
    void ran (const ExecutionReport&, const Json& before, const Json& after,
              commands::CommandBus::HistoryPosition positionBefore, commands::CommandBus::HistoryPosition positionAfter);

    /** Call after every change of the history: finds out whether something written here was
        undone or redone, whoever did it. `read` is asked only then. */
    void historyMoved (const commands::CommandBus&, const std::function<Json()>& read);

    /** A reading of the project for comparing: without what changes by itself (playhead,
        unsaved mark) and without the clips' internal numbers. */
    static Json reading (Json project, Json notes);

    /** What differs, {"tracks/1/volume_db": value}, from both sides. Long lists count as one value. */
    struct Difference { Json before = Json::object(), after = Json::object(); };
    static Difference compare (const Json& before, const Json& after);

private:
    struct Turn { std::string by, said; Json answer, trace; std::string heard; };
    struct Done { std::string id, stateBefore, stateAfter; };
    std::string write (const char* kind, bool ok, const std::string& error, Json more = Json::object(), const Turn* = nullptr);

    Writer writer;
    Clock clock;
    std::string prefix, app, brain;
    std::uint64_t count = 0;
    Turn turn;
    struct Waiting { Turn turn; Json plan; };
    std::optional<Waiting> waiting;
    std::map<commands::CommandBus::HistoryPosition, Done> done;
    commands::CommandBus::HistoryPosition lastPosition = 0;
    std::size_t lastRedoSteps = 0;
};

} // namespace aurora::agent
