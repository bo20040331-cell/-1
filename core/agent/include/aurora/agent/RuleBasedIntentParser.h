// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/Plan.h"
#include "aurora/agent/ToolRegistry.h"

#include <string>

namespace aurora::agent
{

/** Turns one sentence (Chinese or English) into a Plan without any AI model,
    so the assistant works offline. It knows a fixed set of phrasings for the
    tools in the registry; anything else is refused with examples of what it
    understands. A model-based parser (cloud or local LLM, or an MCP client
    such as Claude Desktop) can produce the same Plan later.

    Understood (one or more parts, split by "，", "然后", "and", "then", ...):
    - 速度/BPM/tempo + number, 快一点/慢一点 -> set_tempo
    - 拍号/time signature + "3/4" (or 三四拍) -> set_time_signature
    - 加/新增/add + 轨/track (乐器/instrument/MIDI), with a count -> add_track
    - 删除/delete + track reference -> delete_track
    - 静音/mute, 取消静音/unmute + track reference -> set_track_mute
    - 独奏/solo, 取消独奏/unsolo + track reference -> set_track_solo
    - 总音量/主音量/master + dB number, or 调大/调小/louder/quieter -> set_master_volume
    - 项目/project + 改名/rename + 成/为/to <name> -> rename_project

    A track reference is "第二轨", "第2条轨", "轨道 2", "track 2" (1 = top track)
    or a quoted name ("Vocal" 轨, track "Vocal"). Chinese numbers 一..九十九 work.

    Explanations are written in Chinese if the request contains Chinese,
    otherwise in English. */
class RuleBasedIntentParser
{
public:
    /** Builds a plan from the text. Fails (with a message in the user's language)
        if a part is not understood or needs a tool the registry does not have. */
    core::Result parse (const std::string& utf8Request, const ToolRegistry&, Plan& out) const;

    /** Same; `notUnderstood` is set to true when it failed because a part
        matched none of the phrasings (a language model may still help), and
        false for every other failure (no track named, tool missing, ...). */
    core::Result parse (const std::string& utf8Request, const ToolRegistry&, Plan& out, bool& notUnderstood) const;

    /** Example sentences, for the UI's help text. */
    static std::vector<std::string> examples (bool chinese);
};

} // namespace aurora::agent
