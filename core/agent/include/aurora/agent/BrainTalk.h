// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/Plan.h"
#include "aurora/agent/SmallTalk.h"
#include "aurora/agent/ToolRegistry.h"

#include <optional>
#include <span>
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

    A brain that asks for "tools" in its setup also gets them with every request, and
    may answer with several steps at once (a part, note by note, from any beat):

        {"action": "plan", "reply", "steps": [{"tool", "arguments"}], "play": <bool>}

    The answer changes nothing: it becomes a Plan (preview, then Apply) or one of
    the few buttons in `Kind`. Plain C++, tested without a model. */
namespace aurora::agent::brain
{

/** How the program is started: aurora-brain.json
    {"name", "program": [first one that exists], "arguments": [], "tools", "online"}. */
struct Setup
{
    std::string name;
    std::vector<std::string> programs, arguments;
    bool tools = false;    ///< gets the tools and may answer with a whole plan
    bool online = false;   ///< what is typed leaves this computer: the screen says so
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
    std::string text;   ///< for `say`; for a whole plan its one sentence about it
    struct Source { std::string title, url; };
    std::vector<Source> sources;   ///< for `say`: the pages it rests on (http or https only), when it was looked up
    std::string lookedUp;          ///< the words that were searched for
    bool isWorthKeeping = false;   ///< it will still be true in some months
    int timesHelped = 0;           ///< how often Aurora asked the helper for this answer
    Plan plan;          ///< for `change`
    bool playAfter = false;   ///< for a whole plan: let the user hear it once it is applied
};

/** The tools a brain that asks for them may use: what changes the project and can be
    undone, and the improvisation studio. Never files, reads or other actions. */
Json toolsFor (const ToolRegistry&, bool leadsThePlayers = true);

/** What one step does, in the user's language, from the very values that run.
    `trackNames` is brought up to date, so that later steps name the right track. */
std::string inWords (const PlanStep&, std::vector<std::string>& trackNames, double beatsPerBar = 4.0);

/** One question Aurora asked a larger model in the cloud, and what it said. */
struct Helped
{
    std::string question, answer;
    std::vector<Reply::Source> sources;
    bool isWorthKeeping = false;   ///< it will still be true in some months
};

/** What Aurora wants to ask somebody who knows more: her own question
    ({"action": "ask_helper", "question"}), or the user's when she only says that she does not
    know. Nothing for orders she cannot do, for a user in distress, or after `mostHelp` questions. */
std::optional<std::string> wantsHelp (const std::string& answerLine, const std::string& said, const std::vector<Helped>& soFar);
inline constexpr std::size_t mostHelp = 3;

/** Lets a brain that can hear listen to what was played: {"token", "op": "listen", "wav"}, the
    sound as a 16-bit mono WAV in base64. Only for a brain on this computer, never for a stand-in. */
std::string listenRequest (const std::string& token, std::span<const float> mono, double sampleRate);
/** Its answer {"heard": "..."}; empty words: nothing it is sure of. Fails for {"error"}, and
    for a brain that does not know how to listen. */
core::Result readHeard (const std::string& answerLine, std::string& heard);
/** So much is needed before it says anything, and no more than this is sent. */
inline constexpr double shortestListen = 16.0, longestListen = 17.0;

/** A question whose answer changes from day to day (weather, news, prices): no model on this
    computer can know it, and it may not notice, so somebody who is online is asked at once. */
bool needsToday (const std::string& said);

/** The line to the helper: this question and the ones before it about the same thing.
    Nothing about the project, the conversation or the user goes along. */
std::string helperRequest (const std::string& token, const std::string& question, const std::vector<Helped>& soFar, bool web);
core::Result readHelper (const std::string& answerLine, const std::string& question, Helped& out);

/** A request with what else Aurora can go by: whether she may ask ("helper"), what the helper
    said so far ("helped": she answers in her own words), and what was looked up before ("notebook"). */
std::string withHelp (const std::string& requestLine, const std::vector<Helped>&, bool mayAsk, const Json& notebook = Json::array());

/** One conversation: what was said, and what each answer was. */
class Talk
{
public:
    /** The line to send. `project` is get_project's answer, `selectedTrack` from 1 (0: none). */
    std::string request (const std::string& token, const std::string& said, const Json& project, int selectedTrack) const;

    /** The same for a brain with tools: also what is written where, the tools, and who
        the user is talking to (`to`: a planet's name). `web`: it may look things up online.
        `notebook`: what was looked up before and fits, [{"asked", "text", "date"}]. `notes` is get_notes' answer. */
    std::string request (const std::string& token, const std::string& said, const Json& project, int selectedTrack,
                         const Json& notes, const Json& tools, const std::string& to, bool web = false, const Json& notebook = Json::array()) const;

    /** Reads the answer and remembers it. Whatever the model says, a line that is
        no order (SmallTalk::isNotAnOrder) changes nothing, deleting needs the
        user's own word for it, and a track the user names is the one that is meant. */
    Reply read (const std::string& answerLine, const std::string& said, const ToolRegistry&, const Json& project);

    /** The same once the helper was asked: only talk, whatever anybody says. If Aurora still
        does not know, the helper's own words are told as such. */
    Reply readHelped (const std::string& answerLine, const std::string& said, const std::vector<Helped>&);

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
    Json lineFor (const std::string& token, const std::string& said, const Json& project, int selectedTrack) const;
    Reply readPlan (const Json& answer, const std::string& said, const std::string& before, const ToolRegistry&, const Json& project);
    std::vector<Turn> turns;
    static constexpr std::size_t longest = 40;
};

/** What the rules cannot do without seeing the project. "加一轨钢琴", "加一轨叫夏天": they
    only add an empty track; this gives it the sound and the name. "把第二轨调小声": they
    say by how much; this turns it into the level the tool takes. */
void finishRulePlan (Plan&, const std::string& said, const Json& project);

/** One step that a short line says completely (a tempo, a level, mute): the rules may
    do it at once even while a brain that plans is there. */
bool isPlain (const Plan&);

/** Everyday talk the brain may answer itself. Not: a user in distress (that goes to
    no model), and who Aurora is and what she can do (only written lines are true there). */
bool mayAnswer (TalkKind);

/** The few whole lines that mean a button and need no model: "undo", "停", "存檔", "播放". */
std::optional<Reply::Kind> buttonFor (const std::string& said);

/** "Leave it" to something that is only shown so far ("取消", "不要", "算了", "no"). */
bool saysLeaveIt (const std::string& said);

/** "Do it" to something that is shown ("好", "套用", "可以", "ok"): by voice there is no button. */
bool saysDoIt (const std::string& said);

} // namespace aurora::agent::brain
