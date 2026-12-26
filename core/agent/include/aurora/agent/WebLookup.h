// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/CloudModel.h"

#include <string>

namespace aurora::agent
{

/** Looks something up on Wikipedia when the user asks for it, and only then.
    What goes out is the words to look up, nothing else: no song, no recording,
    no conversation, no file name. What comes back is shown as it is, with its
    source; no model reads it, so nothing written on a page can become a command.
    Plain C++; the request itself is sent by cloud::getText. */
class WebLookup
{
public:
    /** The user asks to look something up ("上网查蓝调音阶", "look up John Coltrane").
        "查一下第二轨的音量" is about the project and stays here. */
    static bool isAskedFor (const std::string& utf8Text);

    /** The words to look up, without "please look up"; empty when nothing is left.
        At most `maxQueryCharacters`. */
    static std::string queryFrom (const std::string& utf8Text);
    static constexpr int maxQueryCharacters = 80;

    /** One GET to zh.wikipedia.org, or en.wikipedia.org for a query without Chinese.
        `site` replaces the address (tests). */
    static cloud::HttpRequest request (const std::string& query, const std::string& site = {});

    struct Found
    {
        std::string text;     ///< what to show, always filled
        std::string source;   ///< the page's address, for the user to open; empty when nothing was found
    };

    /** The server's answer; status 0 means there was no connection. */
    static Found answer (const std::string& query, int httpStatus, const std::string& body);

    /** Fixed lines. */
    static std::string switchedOff();
    /** A whole sentence finds pages that have nothing to do with it. */
    static bool isTooLong (const std::string& query);
    static std::string tooLong();
    static std::string whatToLookUp();
    /** The typed command that looks `question` up, offered as a button; empty when it does not fit. */
    static std::string commandFor (const std::string& question);
};

} // namespace aurora::agent
