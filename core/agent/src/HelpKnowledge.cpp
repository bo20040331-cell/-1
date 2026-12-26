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
    {"存档与复原", "存档 保存 復原 恢复 自动保存", "使用 File > Save 保存 .aurora 工程。AURORA 会定期写入自动恢复资料；重新启动时可选择恢复未保存的工作。", ""},
    {"MCP", "mcp 外部 ai 客户端", "在助手面板启用 Allow AI apps (MCP)，再按 Copy setup 将配置贴到兼容客户端。客户端提出的修改仍须在 AURORA 按 Apply。", ""},
    {"Aurora 的小助手", "本机 本地 模型 下载 离线 小助手", "Aurora 用它听懂随口说的指令，在这台电脑上运行，不用网络。没有的时候，View 菜单里会有「下载 Aurora 的小助手」；没下载也听得懂内建的说法。", ""},
    {"云端模型", "云端 cloud api key 月上限", "在助手面板启用 Cloud model，输入自己的 API key 并设置每月请求上限。云端请求只发送文字和工程摘要，不会发送音讯。", ""}
}};
bool contains (const std::string& text, const std::string& token) { return !token.empty() && text.find(token) != std::string::npos; }
}

AssistantIntent HelpKnowledge::classify (const std::string& s)
{
    if (contains (s, "能不能帮我把") || contains (s, "can you please set") || contains (s, "please set "))
        return AssistantIntent::command;
    if (s.find('?') != std::string::npos || s.find ("\xEF\xBC\x9F") != std::string::npos) return AssistantIntent::question;
    for (const auto* marker : {"怎么", "如何", "为什么", "哪里", "什么", "能不能", "what ", "how ", "why "})
        if (contains (s, marker)) return AssistantIntent::question;
    return s.empty() ? AssistantIntent::uncertain : AssistantIntent::command;
}

bool HelpKnowledge::answer (const std::string& text, HelpAnswer& out)
{
    for (const auto& item : help)
        for (const auto* start = item.keys; *start; )
        {
            auto end = std::find (start, item.keys + std::char_traits<char>::length(item.keys), ' ');
            if (contains (text, std::string (start, end)))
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
