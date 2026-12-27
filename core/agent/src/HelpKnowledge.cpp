// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/HelpKnowledge.h"

#include <array>
#include <algorithm>
#include <cctype>

namespace aurora::agent
{
namespace
{
struct Topic { const char* name; const char* keys; const char* answer; const char* command; };
constexpr std::array<Topic, 10> help {{
    {"录音", "录音 录制 麦克风", "先在音频设置选择输入设备，再按工具列的录音键开始；再次按下停止，录音会作为音频片段加入新轨道。", ""},
    {"导入音频", "导入 音频 wav 文件", "把音频文件拖到编曲区的轨道上即可导入；拖到空白处会为每个文件新建轨道。", ""},
    {"MIDI", "midi 钢琴卷帘 音符 乐器", "在 Compose 工作区新增乐器轨，再打开 MIDI 片段进入钢琴卷帘；点击网格可添加音符。", ""},
    {"混音", "混音 音量 大声 小声 音轨", "在 Mix 工作区调整各轨道推子。也可以按「帮我做」让助手把总音量调小一点；助手会先显示步骤供你确认。", "总音量调小一点"},
    {"效果器", "效果器 插件 effect", "在 Mix 工作区选中轨道并添加效果器；插件扫描完成后可从可用插件列表选择。", ""},
    {"导出", "导出 wav 渲染 bounce", "使用 File > Export WAV，选择目标位置即可导出当前工程的混音。", ""},
    {"存档与复原", "存档 保存 复原 恢复 自动保存", "使用 File > Save 保存 .aurora 工程。AURORA 会定期写入自动恢复资料；重新启动时可选择恢复未保存的工作。", ""},
    {"MCP", "mcp 外部 ai 客户端", "在助手面板启用 Allow AI apps (MCP)，再按 Copy setup 将配置贴到兼容客户端。客户端提出的修改仍须在 AURORA 按 Apply。", ""},
    {"Aurora 的小助手", "本机 本地 模型 下载 离线 小助手", "Aurora 用它听懂随口说的指令，在这台电脑上运行，不用网络。没有的时候，View 菜单里会有「下载 Aurora 的小助手」；没下载也听得懂内建的说法。", ""},
    {"云端模型", "云端 cloud api 月上限", "在助手面板启用 Cloud model，输入自己的 API key 并设置每月请求上限。云端请求只发送文字和工程摘要，不会发送音讯。", ""}
}};
bool contains (const std::string& text, const std::string& token) { return !token.empty() && text.find(token) != std::string::npos; }

/** An English word counts only as a whole word: "ai" is not in "again". */
bool containsWord (const std::string& text, const std::string& token)
{
    const auto letter = [] (char c) { return std::isalnum (static_cast<unsigned char> (c)) != 0; };
    if (token.empty() || ! letter (token.front()))
        return contains (text, token);
    for (auto at = text.find (token); at != std::string::npos; at = text.find (token, at + 1))
        if ((at == 0 || ! letter (text[at - 1])) && (at + token.size() == text.size() || ! letter (text[at + token.size()])))
            return true;
    return false;
}

/** Lower case, and the traditional characters of the words below as simplified ones. */
std::string plain (std::string s)
{
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char> (c - 'A' + 'a');
    for (const auto& [from, to] : { std::pair { "錄", "录" }, std::pair { "製", "制" }, std::pair { "麥", "麦" }, std::pair { "風", "风" }, std::pair { "導", "导" },
                                    std::pair { "頻", "频" }, std::pair { "捲", "卷" }, std::pair { "簾", "帘" }, std::pair { "鋼", "钢" }, std::pair { "樂", "乐" },
                                    std::pair { "軌", "轨" }, std::pair { "聲", "声" }, std::pair { "復", "复" }, std::pair { "檔", "档" }, std::pair { "動", "动" },
                                    std::pair { "麼", "么" }, std::pair { "裡", "里" }, std::pair { "裏", "里" }, std::pair { "哪裡", "哪里" }, std::pair { "為", "为" },
                                    std::pair { "雲", "云" }, std::pair { "離", "离" }, std::pair { "線", "线" }, std::pair { "載", "载" }, std::pair { "機", "机" }, std::pair { "幫", "帮" } })
        for (auto at = s.find (from); at != std::string::npos; at = s.find (from, at))
            s.replace (at, std::char_traits<char>::length (from), to);
    return s;
}
}

AssistantIntent HelpKnowledge::classify (const std::string& utf8Text)
{
    const auto s = plain (utf8Text);
    if (contains (s, "能不能帮我把") || contains (s, "can you please set") || contains (s, "please set "))
        return AssistantIntent::command;
    if (s.find('?') != std::string::npos || s.find ("\xEF\xBC\x9F") != std::string::npos) return AssistantIntent::question;
    for (const auto* marker : {"怎么", "如何", "为什么", "哪里", "什么", "能不能", "what ", "how ", "why "})
        if (contains (s, marker)) return AssistantIntent::question;
    return s.empty() ? AssistantIntent::uncertain : AssistantIntent::command;
}

bool HelpKnowledge::asksHow (const std::string& utf8Text)
{
    const auto s = plain (utf8Text);
    for (const auto* marker : { "怎么", "如何", "哪里", "在哪", "how do i", "how to", "how can i", "where " })
        if (contains (s, marker)) return true;
    return false;
}

bool HelpKnowledge::answer (const std::string& utf8Question, HelpAnswer& out)
{
    const auto text = plain (utf8Question);
    for (const auto& item : help)
        for (const auto* start = item.keys; *start; )
        {
            auto end = std::find (start, item.keys + std::char_traits<char>::length(item.keys), ' ');
            if (containsWord (text, std::string (start, end)))
            { out = {item.name, item.answer, item.command}; return true; }
            start = end == item.keys + std::char_traits<char>::length(item.keys) ? end : end + 1;
        }
    return false;
}

std::vector<std::string> HelpKnowledge::topics()
{
    std::vector<std::string> result;
    for (const auto& item : help) result.emplace_back (item.name);
    return result;
}
} // namespace aurora::agent
