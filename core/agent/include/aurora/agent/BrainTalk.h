// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/Plan.h"
#include "aurora/agent/SmallTalk.h"
#include "aurora/agent/ToolRegistry.h"

#include <optional>
#include <string>
#include <vector>

/** Aurora's brain that can also talk: a program of its own on this computer.

    AURORA knows only the few lines below, not which model answers nor what it
    is told. The program and its model are the user's; they are not part of this
    repository and nothing here downloads or uploads them.

    One request is one line of JSON, and so is the answer (docs/AI_AGENT.md):

        {"token", "said", "history": [{"said", "answer"}], "project": {...}}
        {"action": "chat", "reply"} | {"action": "ask", "question"}
        | {"action": "refuse", "reason"} | {"action": "<what to do>", "params": {...}}

    The answer changes nothing: it becomes a Plan (preview, then Apply) or one of
    the few buttons in `Kind`. Plain C++, tested without a model. */
namespace aurora::agent::brain
{

/** How the program is started: aurora-brain.json
    {"name", "program": [first one that exists], "arguments": []}. */
struct Setup
{
    std::string name;
    std::vector<std::string> programs, arguments;
};
core::Result parseSetup (const std::string& json, Setup& out);

/** What the program writes into its hello file once it can answer: {"port", "token"},
    or {"error"} when it cannot start (e.g. too little free memory). */
struct Hello
{
    int port = 0;
    std::string token, error;
};
/** False while the file is not complete yet. */
bool parseHello (const std::string& json, Hello& out);

/** What one answer means for AURORA. */
struct Reply
{
    enum class Kind { say, change, undo, redo, play, stop, save };
    Kind kind = Kind::say;
    std::string text;   ///< for `say`
    Plan plan;          ///< for `change`
};

/** One conversation: what was said, and what each answer was. */
class Talk
{
public:
    /** The line to send. `project` is get_project's answer, `selectedTrack` from 1 (0: none). */
    std::string request (const std::string& token, const std::string& said, const Json& project, int selectedTrack) const;

    /** Reads the answer and remembers it. Whatever the model says, a line that is
        no order (SmallTalk::isNotAnOrder) changes nothing, deleting needs the
        user's own word for it, and a track the user names is the one that is meant. */
    Reply read (const std::string& answerLine, const std::string& said, const ToolRegistry&, const Json& project);

    /** AURORA answered by itself (rules, written parts), so that the next line can refer to it. */
    void remember (const std::string& said, const Plan&, const Json& project);
    void remember (const std::string& said, const std::string& reply);

    /** AURORA asked by itself (the rules lack a number, say). */
    void rememberQuestion (const std::string& said, const std::string& question);

    /** A change is only shown at first. While it is, "two less" means two less than
        what is shown; once applied, less than what the project says. One that was
        neither applied nor followed up is never told as done. */
    void lastWasDone();
    void lastWasNotDone();

    bool isEmpty() const noexcept { return turns.empty(); }
    void clear() { turns.clear(); }

private:
    struct Turn { std::string said; Json answer; bool onlyShown = false; };
    void add (const std::string& said, Json answer, bool onlyShown = false);
    std::vector<Turn> turns;
    static constexpr std::size_t longest = 40;
};

/** What the rules cannot do without seeing the project. "加一轨钢琴", "加一轨叫夏天": they
    only add an empty track; this gives it the sound and the name. "把第二轨调小声": they
    say by how much; this turns it into the level the tool takes. */
void finishRulePlan (Plan&, const std::string& said, const Json& project);

/** Everyday talk the brain may answer itself. Not: a user in distress (that goes to
    no model), and who Aurora is and what she can do (only written lines are true there). */
bool mayAnswer (TalkKind);

/** The few whole lines that mean a button and need no model: "undo", "停", "存檔", "播放". */
std::optional<Reply::Kind> buttonFor (const std::string& said);

/** "Leave it" to something that is only shown so far ("取消", "不要", "算了", "no"). */
bool saysLeaveIt (const std::string& said);

} // namespace aurora::agent::brain
