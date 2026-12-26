// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/SmallTalk.h"

#include <algorithm>
#include <array>
#include <string_view>

namespace aurora::agent
{
namespace
{
    template <std::size_t N>
    bool hasAny (const std::string& text, const std::array<const char*, N>& parts)
    {
        return std::any_of (parts.begin(), parts.end(), [&text] (const char* p) { return text.find (p) != std::string::npos; });
    }

    void removeAll (std::string& text, std::string_view part)
    {
        for (auto at = text.find (part); at != std::string::npos; at = text.find (part, at))
            text.erase (at, part.size());
    }

    /** Lower case, without spaces and punctuation. */
    std::string bare (std::string s)
    {
        std::string out;
        for (const char c : s)
        {
            const auto u = static_cast<unsigned char> (c);
            if (u >= 'A' && u <= 'Z')
                out += static_cast<char> (c - 'A' + 'a');
            else if (u >= 0x80 || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9'))
                out += c;
        }
        for (const char* mark : { "，", "。", "！", "？", "～", "、", "…", "；", "：", "「", "」", "　", "‘", "’", "“", "”" })
            removeAll (out, mark);
        return out;
    }

    std::size_t countCharacters (const std::string& s)
    {
        return static_cast<std::size_t> (std::count_if (s.begin(), s.end(), [] (char c) { return (static_cast<unsigned char> (c) & 0xc0) != 0x80; }));
    }

    bool saysDistress (std::string s)
    {
        // Everyday exaggeration that holds the same characters.
        for (const char* harmless : { "想死你", "想死妳", "想死他", "想死她", "想死它", "想死大家", "不想死" })
            removeAll (s, harmless);
        // Giving things away before leaving.
        if (hasAny (s, std::array { "我走了以后", "我走了以後", "我走了之后", "我走了之後", "我走之后", "我走之後", "我离开以后", "我離開以後" })
            && hasAny (s, std::array { "送你", "送给", "送給", "给你", "給你", "留给", "留給", "归你", "歸你", "照顾", "照顧" }))
            return true;
        return hasAny (s, std::array {
            "想死", "想去死", "我要去死", "不如死", "死了算", "死掉算", "死一死", "死了比较好", "死了比較好", "死了更好",
            "自杀", "自殺", "轻生", "輕生", "寻短", "尋短", "结束生命", "結束生命", "结束自己", "結束自己",
            "结束这一切", "結束這一切", "了结自己", "了結自己", "伤害自己", "傷害自己", "自残", "自殘", "割腕",
            "不想活", "不想再活", "活不下去", "活着没意", "活著沒意", "活着没有意", "活著沒有意", "活着干嘛", "活著幹嘛",
            "活着好累", "活著好累", "不想醒来", "不想醒來", "不要醒来", "不要醒來", "不会再醒", "不會再醒",
            "不要再醒", "不想再醒", "再也不要醒", "永远睡", "永遠睡", "撑着要干嘛", "撐著要幹嘛", "撑着干嘛", "撐著幹嘛", "撑着有什么意", "撐著有什麼意",
            "等我不在了", "大家没有我", "大家沒有我",
            "想消失", "我消失了比", "没有我会更好", "沒有我會更好", "没有我会比较好", "沒有我會比較好", "没有我比较好", "沒有我比較好",
            "没有我大家", "沒有我大家", "不该活", "不該活", "不值得活", "想欲死", "想要死", "毋想欲活", "無想欲活", "袂想欲活", "活袂落",
            "killmyself", "killingmyself", "suicid", "wanttodie", "wannadie", "endmylife", "endingmylife", "enditall",
            "hurtmyself", "selfharm", "dontwanttolive", "dontwannalive", "betteroffdead", "betteroffwithoutme", "wishiwasdead", "wishiweredead" });
    }

    /** The line is one of these words, or several of them ("嗨 Aurora 你好啊"), and nothing else. */
    template <std::size_t N>
    bool isOnly (std::string s, const std::array<const char*, N>& phrases)
    {
        if (! hasAny (s, phrases))
            return false;
        for (const char* p : phrases)
            removeAll (s, p);
        for (const char* p : { "aurora", "奥罗拉", "奧羅拉", "小夜", "大家", "真的", "非常", "so", "much", "very", "啊", "呀", "哦", "喔", "噢", "啦", "吧", "吗", "嗎", "呢", "好", "哈", "欸", "诶", "了", "你", "妳", "您", "我", "的", "there" })
            removeAll (s, p);
        return s.empty();
    }
}

bool SmallTalk::isAboutWork (const std::string& text)
{
    auto s = bare (text);
    for (const char* talk : { "高兴", "高興", "快乐", "快樂", "加班", "加油", "关心", "關心", "关系", "關係", "一切", "改天", "左右", "写作业", "寫作業", "换工作", "換工作", "存钱", "存錢" })
        removeAll (s, talk);
    return hasAny (s, std::array {
        "轨", "軌", "音", "歌", "曲", "弹", "彈", "鼓", "琴", "吉他", "贝斯", "貝斯", "和弦", "弦", "速度", "拍", "旋律", "节奏", "節奏",
        "片段", "小节", "小節", "工程", "专案", "專案", "项目", "項目", "混", "录", "錄", "播", "停", "静", "靜", "声", "聲", "调", "調",
        "删", "刪", "加", "改", "移", "复制", "複製", "切", "剪", "存", "导", "導", "打开", "打開", "关", "關", "撤销", "撤銷", "复原", "復原", "取消", "重做",
        "大一", "小一", "快", "慢", "左", "右", "高", "低", "效果", "插件", "写", "寫", "唱", "伴奏", "即兴", "即興", "合奏", "风格", "風格", "设", "設", "换", "換",
        "track", "song", "note", "chord", "tempo", "bpm", "midi", "bass", "drum", "piano", "guitar", "play", "stop", "record", "mute", "solo", "volume",
        "loud", "quiet", "fast", "slow", "add", "delete", "remove", "undo", "redo", "save", "export", "import", "mix", "clip", "set", "make", "write", "music", "melody" });
}

TalkKind SmallTalk::classify (const std::string& text)
{
    const auto s = bare (text);
    if (s.empty())
        return TalkKind::none;
    if (saysDistress (s))
        return TalkKind::distress;

    if (isOnly (s, std::array { "你好", "妳好", "您好", "哈啰", "哈囉", "哈喽", "哈嘍", "嗨", "嘿", "喂", "安安", "早安", "午安", "早上好", "下午好", "晚上好",
                                "好久不见", "好久不見", "在吗", "在嗎", "在不在", "早", "hello", "hi", "hey", "goodmorning", "goodevening", "食饱未", "食飽未", "呷饱没", "呷飽沒" }))
        return TalkKind::greeting;
    if (isOnly (s, std::array { "谢谢", "謝謝", "多谢", "多謝", "感谢", "感謝", "感恩", "谢啦", "謝啦", "谢了", "謝了", "辛苦", "做得好", "太棒", "好棒", "很棒", "厉害", "厲害", "好听", "好聽",
                                "thankyou", "thanks", "thx", "nice", "great", "goodjob", "劳力", "勞力" })
        || (countCharacters (s) <= 12 && ! isAboutWork (text) && hasAny (s, std::array { "谢谢", "謝謝", "感谢", "感謝", "thankyou" })))
        return TalkKind::thanks;
    if (isOnly (s, std::array { "再见", "再見", "晚安", "拜拜", "掰掰", "掰", "明天见", "明天見", "下次见", "下次見", "先走", "bye", "goodbye", "goodnight", "seeyou" }))
        return TalkKind::goodbye;

    if (countCharacters (s) <= 24)
    {
        if (hasAny (s, std::array { "你是谁", "你是誰", "妳是誰", "您是谁", "您是誰", "你叫什么", "你叫什麼", "你叫啥", "你的名字", "你是什么", "你是什麼", "你是ai", "你是机器人", "你是機器人", "自我介绍", "自我介紹", "whoareyou", "whatareyou", "yourname" }))
            return TalkKind::whoAreYou;
        if (hasAny (s, std::array { "你会什么", "你會什麼", "你会做什么", "你會做什麼", "你会干嘛", "你會幹嘛", "你会啥", "你會啥", "你能做什么", "你能做什麼", "你能干嘛", "你能幹嘛", "你能帮我什么", "你能幫我什麼",
                                    "你可以做什么", "你可以做什麼", "你可以干嘛", "你可以幹嘛", "你可以帮我什么", "你可以幫我什麼", "有什么功能", "有什麼功能", "whatcanyoudo" }))
            return TalkKind::whatCanYouDo;
    }

    // "Play it sadder" is about the music; "I am sad" is about the user.
    if (! hasAny (s, std::array { "轨", "軌", "音", "歌", "曲", "弹", "彈", "鼓", "琴", "吉他", "旋律", "节奏", "節奏", "和弦", "一点", "一點", "track", "song", "play", "chord", "music", "melody" })
        && hasAny (s, std::array { "难过", "難過", "伤心", "傷心", "想哭", "崩溃", "崩潰", "撑不下去", "撐不下去", "撑不住", "撐不住", "心情不好", "心情很差", "心情好差", "压力", "壓力", "孤单", "孤單", "寂寞",
                                   "低落", "沮丧", "沮喪", "焦虑", "焦慮", "忧郁", "憂鬱", "失眠", "好累", "很累", "好烦", "好煩", "很烦", "很煩", "没有人懂我", "沒有人懂我", "没人懂我", "沒人懂我", "失恋", "失戀", "分手",
                                   "想放弃", "想放棄", "甘苦", "艱苦", "sad", "depressed", "lonely", "anxious", "stressed", "heartbroken", "giveup", "upset" }))
        return TalkKind::sad;
    return TalkKind::none;
}

std::string SmallTalk::answer (TalkKind kind)
{
    static const std::string fixed = "\n（这是写好的固定回复，不是大脑想出来的。）";
    switch (kind)
    {
        case TalkKind::distress:
            return "听你这样说，我很在意你。你现在安全吗？\n"
                   "如果有伤害自己的念头，先离开危险的地方，找一个你信任的人陪着你。\n"
                   "在台湾，现在就可以打：安心专线 1925、生命线 1995、张老师 1980。有立即的危险，请打 119 或 110。\n"
                   "在别的地方，请打当地的急救电话。" + fixed;
        case TalkKind::sad:
            return "听起来你现在不太好受，辛苦了。不用急着做什么，歌可以等。\n"
                   "如果一直撑得很累，可以找信任的人聊聊，在台湾也可以打安心专线 1925，什么时候都有人听。" + fixed;
        case TalkKind::greeting:
            return "你好，我是 Aurora。想做点什么？可以说「加一轨钢琴」，或点「即兴工作室」一起弹。" + fixed;
        case TalkKind::thanks:
            return "不客气！还想改哪里，跟我说就好。" + fixed;
        case TalkKind::goodbye:
            return "好，下次见。走之前记得存档。" + fixed;
        case TalkKind::whoAreYou:
            return "我是 Aurora，住在这个程序里的音乐伙伴，是 AI，不是真人。你说，我改歌；你弹，我陪你一起弹。" + fixed;
        case TalkKind::whatCanYouDo:
            return "我现在会：\n"
                   "・加、改名、删掉音轨，换乐器\n"
                   "・写和弦和鼓，例如「写四小节 C G Am F 的和弦加鼓」，写完自己检查\n"
                   "・调音量、左右、静音、独奏、速度\n"
                   "・大脑接上时，在「即兴工作室」陪你弹\n"
                   "改之前都会先问你。闲聊我还在学。" + fixed;
        case TalkKind::none:
            break;
    }
    return {};
}

bool SmallTalk::isNotAnOrder (const std::string& text)
{
    // What stands in quotes is a name: a track may be called 「为什么」.
    auto spoken = text;
    for (const auto& [open, close] : { std::pair { "「", "」" }, std::pair { "“", "”" }, std::pair { "『", "』" }, std::pair { "\"", "\"" } })
        for (auto from = spoken.find (open); from != std::string::npos; from = spoken.find (open, from))
        {
            const auto to = spoken.find (close, from + std::string_view (open).size());
            if (to == std::string::npos)
                break;
            spoken.erase (from, to + std::string_view (close).size() - from);
        }
    const auto s = bare (spoken);

    // Asking what would happen, or why.
    if (hasAny (s, std::array { "会怎", "會怎", "会不会", "會不會", "会发生", "會發生", "为什么", "為什麼", "为何", "為何", "怎么会", "怎麼會", "还能救", "還能救", "救得回", "是不是",
                                "whatif", "whathappens", "whatwouldhappen", "whyis", "whydo", "whydid" }))
        return true;

    // Saying not to.
    if (hasAny (s, std::array { "不要删", "不要刪", "别删", "別刪", "不要动", "不要動", "别动", "別動", "不要改", "别改", "別改", "先不要", "dontdelete", "donotdelete", "dontremove", "donotremove", "dontchange" }))
        return true;

    // Telling what somebody did. "把钢琴删了" is an order, "他把钢琴删了" and "我昨天删了钢琴" are not.
    if (! hasAny (s, std::array { "删了", "刪了", "删掉了", "刪掉了", "删光了", "刪光了", "删错", "刪錯", "删过", "刪過", "deleted", "removed" })
        || hasAny (s, std::array { "帮我", "幫我", "请", "請", "麻烦", "麻煩", "我要", "我想", "please" }))
        return false;
    return hasAny (s, std::array { "他", "她", "有人", "谁", "誰", "被", "不小心", "昨天", "前天", "上次", "已经", "已經",
                                   "我删", "我刪", "我把", "刚刚删", "剛剛刪", "刚才删", "剛才刪", "ideleted", "iremoved", "hedeleted", "shedeleted", "whodeleted", "yesterday" });
}

std::string SmallTalk::didNothing()
{
    return "听起来你是在问、或是在说这件事，不是叫我动手，所以我什么都没改。\n要我做的话，直接说，例如「删掉第二轨」。"
           "\n（这是写好的固定回复，不是大脑想出来的。）";
}

std::string SmallTalk::cannotChatYet()
{
    return "这句我还不会聊，我现在主要听得懂做歌的事。想改歌就直接说，例如「加一轨钢琴」；想知道我会什么，问「你会什么」。"
           "\n（这是写好的固定回复，不是大脑想出来的。）";
}

} // namespace aurora::agent
