// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"

#include <string>
#include <vector>

/** Who AURORA can call into the studio, and how each one is started.

    Other AI apps connect to AURORA; AURORA cannot wake them through that
    connection. But most have a command line version, and the players that run
    on this computer are programs too. The user's list (a JSON file) says which
    program that is. Only what the USER types in the studio calls somebody:
    AI messages never start a program, and no AI tool can change the list.
    Plain C++; the desktop app starts the programs. */
namespace aurora::agent
{

struct BandMember
{
    std::string name;                     ///< shown to the user
    std::vector<std::string> calls;       ///< what the user may call it ("GPT", "Codex")
    std::string client;                   ///< its name when it is connected (McpServer)
    std::vector<std::string> programs;    ///< the first one that exists is started
    std::vector<std::string> arguments;   ///< {prompt} becomes what it is told
    std::vector<std::string> quietArguments;   ///< used instead when it starts with AURORA: come in, wait
    std::string folder;                   ///< working folder; relative to the list
    bool stays = false;                   ///< a player that keeps running; others answer, then leave
    bool withAurora = false;              ///< started together with AURORA
    bool brain = false;                   ///< Aurora's own brain (body connection, not MCP)
};

/** {"members": [{"name", "call": [], "client", "program": [], "arguments": [],
    "folder", "stays", "with_aurora", "with_aurora_arguments", "brain"}]} */
core::Result parseBandRoster (const std::string& json, std::vector<BandMember>& out);

/** Whom the user's words call: a name first ("GPT, a bass line please"), or a
    name with a word like 來/叫/come. "大家"/"everybody" calls all. Talking about
    somebody calls nobody. Indexes into the list. */
std::vector<std::size_t> whoIsCalled (const std::string& words, const std::vector<BandMember>&);

/** What a called AI is told. */
std::string bandPrompt (const BandMember&, const std::string& words);

/** The member's arguments with {prompt} filled in; no words: its quiet ones. */
std::vector<std::string> bandArguments (const BandMember&, const std::string& words);

/** One Windows command line for CreateProcess: every argument arrives as it is.
    No shell is involved, so nothing in the user's words can be a command. */
std::string windowsCommandLine (const std::string& program, const std::vector<std::string>& arguments);

} // namespace aurora::agent
