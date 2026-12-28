// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/Conductor.h"

#include <algorithm>
#include <initializer_list>

namespace aurora::jam
{
namespace
{
    bool has (const std::string& words, std::initializer_list<const char*> any)
    {
        return std::any_of (any.begin(), any.end(), [&words] (const char* w) { return words.find (w) != std::string::npos; });
    }
    std::size_t letters (const std::string& words)
    {
        return (std::size_t) std::count_if (words.begin(), words.end(), [] (char c) { return ((unsigned char) c & 0xc0) != 0x80; });
    }
}

BandOrder orderIn (const std::string& given)
{
    auto words = given;
    for (auto& c : words)
        if (c >= 'A' && c <= 'Z') c = (char) (c - 'A' + 'a');

    BandOrder order;
    if (has (words, { "吗", "嗎", "?", "？", "怎么", "怎麼", "为什么", "為什麼", "什么是", "什麼是", "是不是", "有没有", "有沒有", "刚才", "剛才", "刚刚", "剛剛", "昨天", "之前",
                      "要是", "如果", "不想", "how ", "why ", "what ", "did ", "yesterday" }))
        return order;

    const bool dont = has (words, { "别", "別", "不要", "先不", "don't", "do not" });
    const bool leaves = has (words, { "停", "离开", "離開", "出去", "走开", "走開", "先走", "休息", "退场", "退場", "下去", "stop", "leave", "go away" });
    const bool comes = has (words, { "进来", "進來", "请", "請", "加入", "叫", "过来", "過來", "一起弹", "一起彈", "上场", "上場", "找", "invite", "come in", "join", "bring" });
    const bool everybody = has (words, { "大家", "所有人", "全部人", "全体", "全體", "everybody", "everyone" });
    const bool named = has (words, { "乐手", "樂手", "史丹佛", "斯坦福", "史丹福", "stanford", "magenta", "ai player", "musicians" });
    if (named || everybody)
    {
        if (leaves || (dont && comes))   order.guests = false;
        else if (comes && ! dont)        order.guests = true;
    }

    const bool accompaniment = has (words, { "伴奏", "accompaniment", "backing" });
    if (accompaniment || (everybody && leaves))
    {
        if (leaves || dont || has (words, { "关", "關", "turn off" }))                                                       order.band = false;
        else if (has (words, { "开始", "開始", "打开", "打開", "开伴奏", "開伴奏", "开个伴奏", "開個伴奏", "来伴奏", "來伴奏", "来个", "來個", "来点", "來點", "start", "turn on" })) order.band = true;
    }

    // Music to be written into the project is not for the players: bars, tracks and places are for the brain.
    const bool writes = has (words, { "写", "寫", "小节", "小節", "第", "轨", "軌", "拍", "和弦", "write", "track", "bars", "chord" });
    if (! dont && ! leaves && ! writes)
        order.style = styleIn (words);
    order.isWhole = ! order.empty() && ! writes && letters (given) <= 22
                 && ! has (words, { "大调", "大調", "小调", "小調", "快一", "慢一", "速度", "大声", "大聲", "小声", "小聲", "钢琴", "鋼琴", "鼓", "贝斯", "貝斯", "弦乐", "弦樂", "bpm" });
    return order;
}
} // namespace aurora::jam
