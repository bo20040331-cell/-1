// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <string>

namespace aurora::agent
{

/** What a typed line is when it is not about the project. */
enum class TalkKind { none, distress, sad, greeting, thanks, goodbye, whoAreYou, whatCanYouDo };

/** Answers to everyday talk that work without any model: hello, thanks, who are
    you, and above all a user who is not well. These lines are written down here,
    not made up by Aurora's brain, and each says so.
    Plain C++. Simplified and traditional Chinese, some Taiwanese and English. */
class SmallTalk
{
public:
    /** `distress` wins over everything else, also inside a request about music:
        words that suggest the user may hurt themselves. Rather once too often
        than once too few. The other kinds need the whole line to be talk, so
        "你好，加一轨钢琴" stays a request. */
    static TalkKind classify (const std::string& utf8Text);

    /** The fixed answer; empty for `none`. */
    static std::string answer (TalkKind);

    /** Whether the line has anything to do with music, the project or a change. */
    static bool isAboutWork (const std::string& utf8Text);

    /** The line asks about a change ("what happens if I delete it?"), says not to
        make it, or tells that somebody made it ("I deleted the piano yesterday").
        Names in quotes do not count. Such a line must never become a command. */
    static bool isNotAnOrder (const std::string& utf8Text);

    /** The answer to such a line. */
    static std::string didNothing();

    /** For a line that is neither work nor one of the kinds above, when no
        brain that can talk is there. */
    static std::string cannotChatYet();
};

} // namespace aurora::agent
