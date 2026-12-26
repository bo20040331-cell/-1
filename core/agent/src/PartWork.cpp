// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/PartWork.h"

#include "aurora/theory/SongChords.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <locale>
#include <regex>
#include <sstream>

namespace aurora::agent::parts
{

using theory::ChordQuality;

namespace
{
    std::string lower (std::string s)
    {
        for (auto& c : s)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char> (c - 'A' + 'a');
        return s;
    }

    template <typename List>
    bool hasAny (const std::string& s, const List& words)
    {
        return std::any_of (words.begin(), words.end(), [&] (const char* w) { return s.find (w) != std::string::npos; });
    }

    void replaceAll (std::string& s, const std::string& from, const std::string& to)
    {
        for (auto at = s.find (from); at != std::string::npos; at = s.find (from, at + to.size()))
            s.replace (at, from.size(), to);
    }

    int pitchClass (const std::string& name)
    {
        static constexpr std::array<int, 7> steps { 9, 11, 0, 2, 4, 5, 7 };   // A..G
        auto pc = steps[static_cast<std::size_t> (name[0] - 'A')];
        if (name.size() > 1 && name[1] == '#') ++pc;
        if (name.size() > 1 && name[1] == 'b') --pc;
        return (pc + 12) % 12;
    }

    const std::regex& oneChord()
    {
        static const std::regex r ("([A-G][#b]?)(maj7|M7|min7|m7|min|m(?!aj)|7)?");
        return r;
    }

    Chord toChord (const std::smatch& m)
    {
        const auto kind = m[2].str();
        const auto quality = kind == "maj7" || kind == "M7" ? ChordQuality::major7
                           : kind == "min7" || kind == "m7" ? ChordQuality::minor7
                           : kind == "min" || kind == "m"   ? ChordQuality::minor
                           : kind == "7"                    ? ChordQuality::dominant7
                                                            : ChordQuality::major;
        return { pitchClass (m[1].str()), quality };
    }

    std::vector<int> tones (const Chord& c)
    {
        switch (c.quality)
        {
            case ChordQuality::minor:     return { 0, 3, 7 };
            case ChordQuality::dominant7: return { 0, 4, 7, 10 };
            case ChordQuality::major7:    return { 0, 4, 7, 11 };
            case ChordQuality::minor7:    return { 0, 3, 7, 10 };
            case ChordQuality::major:     break;
        }
        return { 0, 4, 7 };
    }

    /** The chord on a degree of the key; nothing for the diminished one. */
    std::optional<Chord> onDegree (int degree, const theory::Key& key)
    {
        static constexpr std::array<int, 7> majorSteps { 0, 2, 4, 5, 7, 9, 11 }, minorSteps { 0, 2, 3, 5, 7, 8, 10 };
        static constexpr std::array<int, 7> majorKinds { 0, 1, 1, 0, 0, 1, -1 }, minorKinds { 1, -1, 0, 1, 1, 0, 0 };
        const auto i = static_cast<std::size_t> (degree - 1);
        const auto kind = key.isMinor() ? minorKinds[i] : majorKinds[i];
        if (kind < 0)
            return std::nullopt;
        return Chord { (key.tonic + (key.isMinor() ? minorSteps[i] : majorSteps[i])) % 12,
                       kind == 1 ? ChordQuality::minor : ChordQuality::major };
    }

    /** Takes "A小调" / "Eb major" out of the text and gives the key back. */
    std::optional<theory::Key> takeKey (std::string& text)
    {
        static const std::regex named ("([A-G][#b]?)\\s*(大调|大調|小调|小調|[Mm]ajor|[Mm]inor)");
        static const std::regex english ("\\bin ([A-G][#b]?)(?![A-Za-z0-9#])");
        std::smatch m;
        theory::Key key;
        if (std::regex_search (text, m, named))
        {
            const auto kind = lower (m[2].str());
            key.mode = kind == "minor" || kind == "小调" || kind == "小調" ? theory::Mode::naturalMinor : theory::Mode::major;
        }
        else if (! std::regex_search (text, m, english))
            return std::nullopt;
        key.tonic = pitchClass (m[1].str());
        text = m.prefix().str() + " " + m.suffix().str();
        return key;
    }

    /** "4", "四", "十六"; 0 when it is no number. */
    int number (const std::string& s)
    {
        if (! s.empty() && std::all_of (s.begin(), s.end(), [] (char c) { return c >= '0' && c <= '9'; }))
            return s.size() > 4 ? 9999 : std::atoi (s.c_str());
        static const std::array<const char*, 11> digits { "零", "一", "二", "三", "四", "五", "六", "七", "八", "九", "十" };
        int value = 0;
        for (std::size_t at = 0; at + 3 <= s.size(); at += 3)
        {
            const auto one = s.substr (at, 3);
            if (one == "两" || one == "兩") { value += 2; continue; }
            const auto it = std::find_if (digits.begin(), digits.end(), [&] (const char* d) { return one == d; });
            if (it == digits.end()) return 0;
            const auto digit = static_cast<int> (it - digits.begin());
            value = digit == 10 ? std::max (value, 1) * 10 : value + digit;
        }
        return value;
    }

    std::string nameOf (const Chord& c, const theory::Key& key)     { return theory::chordName (c.root, c.quality, key); }

    std::string namesOf (const std::vector<Chord>& chords, const theory::Key& key)
    {
        std::string text;
        for (const auto& c : chords)
            text += (text.empty() ? "" : "、") + nameOf (c, key);
        return text;
    }

    //==============================================================================
    struct Hit { int pitch; double start, length; int velocity; };

    std::string toText (const std::vector<Hit>& hits)
    {
        std::ostringstream out;
        out.imbue (std::locale::classic());
        for (const auto& h : hits)
            out << (out.tellp() > 0 ? " " : "") << h.pitch << ':' << h.start << ':' << h.length << ':' << h.velocity;
        return out.str();
    }

    std::vector<Hit> writeChords (const Goal& goal, int attempt)
    {
        std::vector<Hit> hits;
        const auto slot = goal.beatsPerBar / goal.chordsPerBar;
        double middle = 62.0;   // where the hand is
        for (int i = 0; i < goal.bars * goal.chordsPerBar; ++i)
        {
            const auto& chord = goal.chords[static_cast<std::size_t> (i) % goal.chords.size()];
            const auto shape = tones (chord);
            std::vector<int> best;
            double nearest = 1000.0;
            for (std::size_t turn = 0; turn < (attempt == 0 ? shape.size() : 1); ++turn)
                for (const int octave : { 48, 60 })
                {
                    std::vector<int> hand;
                    double sum = 0.0;
                    for (std::size_t t = 0; t < shape.size(); ++t)
                    {
                        hand.push_back (octave + chord.root + shape[t] + (t < turn ? 12 : 0));
                        sum += hand.back();
                    }
                    const auto away = std::abs (sum / static_cast<double> (hand.size()) - middle);
                    if (away < nearest) { nearest = away; best = hand; }
                }
            // Drawn back to the middle, so that a long part does not wander off.
            double sum = 0.0;
            for (const auto p : best) sum += p;
            middle = 0.5 * (sum / static_cast<double> (best.size())) + 31.0;

            const auto start = i * slot;
            hits.push_back ({ 36 + chord.root, start, slot, 78 });
            for (const auto p : best)
                hits.push_back ({ p, start, slot, 84 });
        }
        return hits;
    }

    constexpr int kick = 36, snare = 38, hat = 42;

    std::vector<Hit> writeDrums (const Goal& goal, int attempt)
    {
        std::vector<Hit> hits;
        const bool compound = goal.beatUnit == 8 && std::abs (std::fmod (goal.beatsPerBar, 1.5)) < 1.0e-9;   // 6/8, 9/8, 12/8
        const auto pulse = compound ? 1.5 : 1.0;
        for (int bar = 0; bar < goal.bars; ++bar)
        {
            const auto from = bar * goal.beatsPerBar;
            for (int i = 0; i * pulse < goal.beatsPerBar - 1.0e-9; ++i)
            {
                const auto at = from + i * pulse;
                const bool strong = i == 0 || (goal.beatsPerBar >= 4.0 && ! compound && i % 2 == 0) || (compound && i % 2 == 0);
                if (goal.groove == Groove::fourOnTheFloor || (goal.groove == Groove::slow ? i == 0 : strong))
                    hits.push_back ({ kick, at, 0.25, i == 0 ? 112 : 100 });
                if (goal.groove == Groove::slow ? i == std::max (1, static_cast<int> (goal.beatsPerBar / pulse) / 2) : ! strong)
                    hits.push_back ({ snare, at, 0.25, 104 });
            }
            const auto step = attempt == 2 ? pulse : 0.5;   // the last attempt keeps it as simple as can be
            for (double at = 0.0; at < goal.beatsPerBar - 1.0e-9; at += step)
                hits.push_back ({ hat, from + at, 0.25, std::abs (std::remainder (at, pulse)) < 1.0e-9 ? 84 : 64 });
        }
        return hits;
    }

    int countTracks (const Json& project)
    {
        return project.contains ("tracks") && project.at ("tracks").is_array() ? static_cast<int> (project.at ("tracks").size()) : 0;
    }

    /** The new tracks in order: what each is for. */
    std::vector<bool> tracksOf (const Goal& goal)   // true = drums
    {
        std::vector<bool> kinds;
        if (goal.chordsWanted) kinds.push_back (false);
        if (goal.drumsWanted)  kinds.push_back (true);
        return kinds;
    }
}

//==============================================================================
Reading read (const std::string& request, const Json& project)
{
    auto text = request;
    replaceAll (text, "♯", "#");
    replaceAll (text, "♭", "b");
    for (const char* n : { "A", "B", "C", "D", "E", "F", "G" })
    {
        replaceAll (text, std::string ("降") + n, std::string (n) + "b");
        replaceAll (text, std::string ("升") + n, std::string (n) + "#");
    }
    const auto s = lower (text);

    static constexpr std::array please { "帮我", "幫我", "给我", "給我", "请你", "請你", "请写", "請寫", "麻烦", "麻煩", "please", "can you", "could you" };
    static constexpr std::array verbs { "写", "寫", "编一", "編一", "编个", "編個", "编段", "編段", "做一段", "做个", "做個", "做一个", "做一個", "来一段", "來一段", "来个", "來個",
                                        "来点", "來點", "生成", "弄一段", "弄个", "弄個", "加一段", "加段", "给我一段", "給我一段", "write", "make ", "create ", "compose", "generate", "give me" };
    if (! hasAny (s, verbs))
        return {};
    // Something else is meant: another kind of part, or work on what is there.
    if (hasAny (s, std::array { "旋律", "贝斯", "貝斯", "歌词", "歌詞", "一首", "主旋", "solo", "独奏", "獨奏", "melody", "bass", "lyrics", "a song", "轨", "軌", "track", "删", "刪", "静音", "靜音",
                                "音量", "大声", "大聲", "小声", "小聲", "换成", "換成", "改成", "鼓励", "鼓勵", "delete", "remove", "mute", "replace", "change" }))
        return {};
    // A question, a story, or "don't".
    if (hasAny (s, std::array { "怎么", "怎麼", "如何", "为什么", "為什麼", "是什么", "是什麼", "是不是", "how ", "what ", "why ", "不要写", "不要寫", "别写", "別寫", "不用写", "不用寫",
                                "不想写", "不想寫", "先不", "don't", "do not", "昨天", "刚刚写", "剛剛寫", "刚才写", "剛才寫", "写过", "寫過", "写错", "寫錯", "写完", "寫完", "写好了", "寫好了" }))
        return {};
    if (hasAny (s, std::array { "吗", "嗎", "?", "？", "能不能", "会不会", "會不會", "写了", "寫了" }) && ! hasAny (s, please))
        return {};

    Goal goal;
    goal.request = request;
    goal.drumsWanted = hasAny (s, std::array { "鼓", "drum" });
    const bool saysChords = hasAny (s, std::array { "和弦", "chord" });
    const bool accompaniment = hasAny (s, std::array { "伴奏", "accompaniment", "backing" });
    goal.drumsWanted = goal.drumsWanted || accompaniment;

    // The song's key is only for what the user leaves open.
    std::string projectKey = project.value ("key", std::string());
    const auto named = takeKey (text);
    const auto fromSong = takeKey (projectKey);
    const bool sad = hasAny (s, std::array { "悲伤", "悲傷", "难过", "難過", "伤感", "傷感", "忧郁", "憂鬱", "sad" });
    goal.key = named ? *named : fromSong ? *fromSong : theory::Key { sad ? 9 : 0, sad ? theory::Mode::naturalMinor : theory::Mode::major };

    // Speed and length, taken out of the text so that their digits are not read as degrees.
    std::smatch m;
    static const std::regex speed ("(\\d{2,3})\\s*[Bb][Pp][Mm]|(?:速度|[Bb][Pp][Mm]|[Tt]empo)[^0-9]{0,6}(\\d{2,3})");
    if (std::regex_search (text, m, speed))
    {
        goal.tempo = std::atof ((m[1].matched ? m[1] : m[2]).str().c_str());
        text = m.prefix().str() + " " + m.suffix().str();
        if (*goal.tempo < 20.0)
            return { std::nullopt, "速度要在 20 到 999 之间。" };
    }
    std::optional<int> bars;
    static const std::regex length ("(\\d+|(?:一|二|两|兩|三|四|五|六|七|八|九|十)+)\\s*(?:个|個)?\\s*(?:小节|小節|[Bb]ars?|[Mm]easures?)");
    if (std::regex_search (text, m, length))
    {
        bars = number (m[1].str());
        text = m.prefix().str() + " " + m.suffix().str();
    }

    // The chords by name...
    static const std::regex word ("[A-Za-z0-9#/+]+(?:°|ø)?");
    static const std::regex cannot ("[A-G][#b]?(?:m|maj|min|M)?(?:dim|aug|sus|add|°|ø|\\+|/|[0-9]).*");
    for (std::sregex_iterator it (text.begin(), text.end(), word), end; it != end; ++it)
    {
        const auto w = it->str();
        std::smatch c;
        if (std::regex_match (w, c, oneChord()))
        {
            const auto rest = it->suffix().str();
            if (w == "A" && rest.size() > 1 && rest[0] == ' ' && rest[1] >= 'a' && rest[1] <= 'z')
                continue;   // "A drum beat"
            goal.chords.push_back (toChord (c));
        }
        else if (std::regex_match (w, cannot))
            return { std::nullopt, "「" + w + "」这种和弦我还不会写。我现在会大三、小三、7、maj7 和 m7，例如 C、Am、G7、Fmaj7、Dm7。" };
        else if (saysChords && w.size() >= 3)
        {
            static const std::regex glued ("(?:[A-G][#b]?(?:maj7|M7|min7|m7|min|m(?!aj)|7)?){2,}");
            if (std::regex_match (w, glued))
                for (std::sregex_iterator g (w.begin(), w.end(), oneChord()); g != end; ++g)
                    goal.chords.push_back (toChord (*g));
        }
    }
    const bool byName = ! goal.chords.empty();

    // ... or by number: 1645.
    static const std::regex degrees ("(^|[^0-9.])([1-7]{3,8})(?![0-9.])");
    if (! byName && (saysChords || accompaniment || named || hasAny (s, std::array { "进行", "進行", "progression" })) && std::regex_search (text, m, degrees))
        for (const char d : m[2].str())
        {
            const auto chord = onDegree (d - '0', goal.key);
            if (! chord)
                return { std::nullopt, std::string ("第 ") + d + " 级在" + (goal.key.isMinor() ? "小调" : "大调") + "里是减和弦，我还不会写。换一个级数再试。" };
            goal.chords.push_back (*chord);
        }

    goal.chordsWanted = saysChords || accompaniment || ! goal.chords.empty();
    if (! goal.chordsWanted && ! goal.drumsWanted)
        return {};
    if (goal.chords.size() == 1 && ! saysChords)
        return {};   // one capital letter is not yet a wish for a chord

    if (goal.chordsWanted && goal.chords.empty())
    {
        goal.chordsChosenHere = true;
        const auto tonic = goal.key.tonic;
        if (! goal.key.isMinor() && hasAny (s, std::array { "爵士", "jazz" }))
            goal.chords = { { (tonic + 2) % 12, ChordQuality::minor7 }, { (tonic + 7) % 12, ChordQuality::dominant7 },
                            { tonic, ChordQuality::major7 }, { tonic, ChordQuality::major7 } };
        else
            for (const int d : goal.key.isMinor() ? std::array { 1, 6, 3, 7 } : std::array { 1, 5, 6, 4 })
                goal.chords.push_back (*onDegree (d, goal.key));
    }
    // Named chords tell their own key: it decides between Bb and A#.
    if (byName && ! named)
    {
        std::vector<theory::Note> notes;
        for (std::size_t i = 0; i < goal.chords.size(); ++i)
            for (const auto t : tones (goal.chords[i]))
                notes.push_back ({ 60 + goal.chords[i].root + t, static_cast<double> (i), 1.0, 100 });
        if (const auto heard = theory::detectKey (notes))
            goal.key = heard->key;
    }

    if (goal.chordsWanted && hasAny (s, std::array { "吉他", "弦乐", "弦樂", "小提琴", "管风琴", "管風琴", "guitar", "strings", "violin", "organ" }))
        return { std::nullopt, "内建还没有这个乐器的声音。我有钢琴、电钢琴、铺底、主奏、拨弦，你要哪个？" };
    static constexpr std::array<std::pair<const char*, const char*>, 16> sounds { {
        { "电钢琴", "electric_piano" }, { "電鋼琴", "electric_piano" }, { "electric piano", "electric_piano" }, { "钢琴", "piano" }, { "鋼琴", "piano" }, { "piano", "piano" },
        { "铺底", "pad" }, { "鋪底", "pad" }, { " pad", "pad" }, { "主奏", "lead" }, { " lead", "lead" }, { "拨弦", "pluck" }, { "撥弦", "pluck" }, { "pluck", "pluck" },
        { "合成器", "pad" }, { "synth", "pad" } } };
    for (const auto& [name, preset] : sounds)
        if (s.find (name) != std::string::npos)
        {
            goal.instrument = preset;
            goal.instrumentNamed = true;
            break;
        }

    if (goal.drumsWanted)
    {
        if (hasAny (s, std::array { "爵士", "摇摆", "搖擺", "拉丁", "雷鬼", "放克", "嘻哈", "jazz", "swing", "latin", "bossa", "reggae", "funk", "hip hop", "hiphop", "trap" }))
            return { std::nullopt, "这种鼓的打法我还不会，只会摇滚、舞曲（四四拍到底）和慢歌三种。要哪一种？" };
        if (hasAny (s, std::array { "舞曲", "电子", "電子", "house", "techno", "edm", "dance" }))  goal.groove = Groove::fourOnTheFloor;
        else if (hasAny (s, std::array { "慢", "抒情", "ballad", "slow" }))                        goal.groove = Groove::slow;
    }

    const auto signature = project.value ("time_signature", std::string ("4/4"));
    if (std::regex_match (signature, m, std::regex ("(\\d+)/(\\d+)")))
    {
        goal.beatUnit = std::max (1, std::atoi (m[2].str().c_str()));
        goal.beatsPerBar = std::max (1, std::atoi (m[1].str().c_str())) * 4.0 / goal.beatUnit;
    }

    const auto count = static_cast<int> (goal.chords.size());
    if (bars && (*bars < 1 || *bars > 32))
        return { std::nullopt, "一次我最多写 32 小节。要几小节？" };
    goal.bars = bars ? *bars : count >= 3 ? count : 4;
    if (goal.bars > 32)
        return { std::nullopt, "一次我最多写 32 小节，和弦太多了，分两次说。" };
    if (goal.chordsWanted && count > goal.bars)
    {
        // Two in a bar, when that comes out even and there is a half to a bar.
        if (count > goal.bars * 2 || std::abs (std::fmod (goal.beatsPerBar, 2.0)) > 1.0e-9)
            return { std::nullopt, std::to_string (count) + " 个和弦放不进 " + std::to_string (goal.bars) + " 小节。要写几小节？" };
        if (count == goal.bars * 2)
            goal.chordsPerBar = 2;
        else
            return { std::nullopt, std::to_string (count) + " 个和弦分不匀 " + std::to_string (goal.bars) + " 小节。要写几小节？" };
    }
    return { goal, {} };
}

//==============================================================================
std::string describe (const Goal& goal)
{
    // Short: the popup shows about five lines without scrolling.
    const auto bars = "，" + std::to_string (goal.bars) + " 小节\n";
    std::string text;
    if (goal.chordsWanted)
        text += (goal.chordsChosenHere ? "和弦（我选的）：" : "和弦：") + namesOf (goal.chords, goal.key) + bars;
    if (goal.drumsWanted)
        text += std::string ("鼓：") + (goal.groove == Groove::fourOnTheFloor ? "舞曲" : goal.groove == Groove::slow ? "慢歌" : "摇滚") + bars;
    if (goal.tempo)
        text += "整首歌速度改成 " + std::to_string (static_cast<int> (std::lround (*goal.tempo))) + "\n";
    return text + "写在新轨。写完我自己检查，不对就重写，最多 3 次。";
}

Plan plan (const Goal& goal, const Json& project, int attempt)
{
    Plan p;
    p.request = goal.request;
    const auto bars = std::to_string (goal.bars) + " 小节";
    p.summary = (goal.chordsWanted && goal.drumsWanted ? "写和弦和鼓，" : goal.chordsWanted ? "写和弦，" : "写鼓，") + bars;

    if (goal.tempo)
        p.steps.push_back ({ "set_tempo", { { "bpm", *goal.tempo } }, "整首歌的速度改成你说的" });

    auto track = countTracks (project);
    for (const bool drums : tracksOf (goal))
    {
        ++track;
        static constexpr std::array others { "piano", "electric_piano", "pad" };
        const std::string sound = drums ? "drum_kit"
                                : attempt == 0 || goal.instrumentNamed ? goal.instrument : others[static_cast<std::size_t> (attempt)];
        const std::string name = drums ? "Aurora 鼓" : "Aurora 和弦";
        p.steps.push_back ({ "add_track", { { "kind", "instrument" } }, "开一个新轨，不动你原来的东西" });
        p.steps.push_back ({ "rename_track", { { "track", track }, { "name", name } }, "" });
        p.steps.push_back ({ "set_instrument", { { "track", track }, { "instrument", sound } }, "" });
        // At 0 dB four piano notes or a kit alone already pass full scale (measured: chords up to
        // 1.8, drums up to 1.25). These leave room for both together.
        p.steps.push_back ({ "set_track_volume", { { "track", track }, { "db", (drums ? -7.0 : -14.0) - 3.0 * attempt } }, "" });
        p.steps.push_back ({ "write_midi_clip",
                             { { "track", track }, { "start_beat", 0.0 }, { "length_beats", goal.lengthBeats() }, { "name", name },
                               { "notes", toText (drums ? writeDrums (goal, attempt) : writeChords (goal, attempt)) } },
                             drums ? "从头写 " + bars + "的鼓"
                                   : (goal.chordsChosenHere ? "你没说和弦，我先用 " : "从头写 " + bars + "：") + namesOf (goal.chords, goal.key)
                                         + (goal.chordsPerBar == 2 ? "，一小节两个" : "，一小节一个") });
    }
    return p;
}

//==============================================================================
std::vector<Finding> check (const Goal& goal, const Agent& agent, int firstTrack, const Listen& listen)
{
    std::vector<Finding> findings;
    Json project;
    if (const auto r = agent.read ("get_project", Json::object(), project); r.failed())
        return { { false, "读不到工程：" + r.getError() } };

    if (goal.tempo)
    {
        const bool right = std::abs (project.value ("tempo_bpm", 0.0) - *goal.tempo) < 0.01;
        findings.push_back ({ right, right ? "速度对" : "速度不是你说的那个" });
    }

    auto number = firstTrack - 1;
    double together = 0.0;
    for (const bool drums : tracksOf (goal))
    {
        ++number;
        const std::string who = drums ? "鼓" : "和弦";
        Json answer;
        if (const auto r = agent.read ("get_notes", { { "from_beat", 0.0 }, { "to_beat", goal.lengthBeats() + goal.beatsPerBar }, { "track", number } }, answer); r.failed())
        {
            findings.push_back ({ false, who + "读不回来：" + r.getError() });
            continue;
        }
        std::vector<theory::Note> notes;
        if (answer.contains ("tracks"))
            for (const auto& t : answer.at ("tracks"))
                for (const auto& n : t.at ("notes"))
                    notes.push_back ({ n.at (0).get<int>(), n.at (1).get<double>(), n.at (2).get<double>(), n.at (3).get<int>() });
        if (notes.empty())
        {
            findings.push_back ({ false, who + "没有写进去" });
            continue;
        }

        // In time: on the eighth-note grid, and nothing past the end.
        const bool inTime = std::all_of (notes.begin(), notes.end(), [&] (const theory::Note& n)
        {
            return std::abs (std::remainder (n.startBeat, 0.5)) < 0.01 && n.startBeat + n.durationBeats <= goal.lengthBeats() + 0.01;
        });
        const auto isThere = [&] (int pitch, double beat)
        {
            return std::any_of (notes.begin(), notes.end(), [&] (const theory::Note& n) { return n.pitch == pitch && std::abs (n.startBeat - beat) < 0.01; });
        };

        if (drums)
        {
            bool everyBar = true, backbeat = true;
            for (int bar = 0; bar < goal.bars; ++bar)
            {
                const auto from = bar * goal.beatsPerBar;
                everyBar = everyBar && isThere (kick, from);
                backbeat = backbeat && (goal.beatsPerBar < 2.0 || std::any_of (notes.begin(), notes.end(), [&] (const theory::Note& n)
                    { return n.pitch == snare && n.startBeat > from + 0.01 && n.startBeat < from + goal.beatsPerBar - 0.01; }));
            }
            const bool good = everyBar && backbeat && inTime;
            findings.push_back ({ good, good ? "鼓：" + std::to_string (goal.bars) + " 小节，都在拍子上"
                                             : ! inTime ? "鼓有音不在拍子上" : ! everyBar ? "有的小节第一拍没有大鼓" : "有的小节没有小鼓" });
        }
        else
        {
            // Named from the notes alone, by the same ears that name the user's own chords.
            const auto song = theory::findSongChords (notes, goal.beatsPerBar);
            const auto slot = goal.beatsPerBar / goal.chordsPerBar;
            std::string wrong;
            for (int i = 0; i < goal.bars * goal.chordsPerBar && wrong.empty(); ++i)
            {
                const auto& wanted = goal.chords[static_cast<std::size_t> (i) % goal.chords.size()];
                for (const auto beat : { i * slot + 0.05, (i + 1) * slot - 0.05 })
                {
                    const auto it = std::find_if (song.chords.begin(), song.chords.end(), [&] (const theory::SongChord& c) { return beat >= c.startBeat && beat < c.endBeat; });
                    if (it == song.chords.end() || it->root != wanted.root || it->quality != wanted.quality)
                    {
                        wrong = "第 " + std::to_string (i / goal.chordsPerBar + 1) + " 小节该是 " + nameOf (wanted, goal.key)
                              + "，写出来却是 " + (it == song.chords.end() ? std::string ("听不出的和弦") : theory::chordName (it->root, it->quality, goal.key));
                        break;
                    }
                }
            }
            const bool good = wrong.empty() && inTime;
            findings.push_back ({ good, good ? "和弦：" + namesOf (goal.chords, goal.key) + "，" + "都对，都在拍子上"
                                             : ! wrong.empty() ? wrong : "和弦有音不在拍子上" });
        }

        // One bar is enough, and the last one also shows that it goes on to the end.
        // More would freeze the window: every listening costs about half a second.
        const auto end = goal.lengthBeats();
        const auto peak = listen ? listen (number, end - goal.beatsPerBar, end) : -1.0;
        together += std::max (0.0, peak);
        if (peak >= 0.0 && peak < 0.001)
            findings.push_back ({ false, who + "没有声音" });
        else
            findings.back().text += ! findings.back().good ? "" : peak < 0.0 ? "；正在播放，我没打断去量声音" : "，有声音";
    }

    if (together > 1.0)
        findings.push_back ({ false, "写的东西太大声，会破音" });

    // Each new track was heard by itself: somebody else's solo would still hide it.
    const auto& tracks = project.at ("tracks");
    if (std::any_of (tracks.begin(), tracks.end(), [&] (const Json& t) { return t.value ("solo", false) && t.value ("track", 0) < firstTrack; }))
        findings.push_back ({ true, "你有别的轨开着独奏，所以播放时听不到新写的；关掉独奏就有" });
    if (project.value ("master_volume_db", 0.0) <= -50.0)
        findings.push_back ({ true, "总音量现在关得很小，播放时可能听不到" });
    return findings;
}

//==============================================================================
Outcome workUntilRight (Agent& agent, const Goal& goal, PendingChange&& approved, const Listen& listen)
{
    Outcome outcome;
    auto change = std::move (approved);
    std::vector<std::string> wrongs;

    while (outcome.attempts < maxAttempts)
    {
        Json before;
        if (const auto r = agent.read ("get_project", Json::object(), before); r.failed())
        {
            wrongs.push_back (r.getError());
            break;
        }
        if (outcome.attempts > 0)
            if (const auto r = agent.prepare (plan (goal, before, outcome.attempts), change); r.failed())
            {
                wrongs.push_back (r.getError());
                break;
            }
        if (! agent.isCurrent (change))   // the user changed something: his preview no longer holds
        {
            wrongs.push_back ("工程在预览之后变过了，请再说一次");
            break;
        }

        ++outcome.attempts;
        const auto report = agent.approve (std::move (change));
        change = {};
        if (! report.succeeded)
        {
            wrongs.push_back (report.error);   // rolled back by approve()
            continue;
        }

        const auto findings = check (goal, agent, countTracks (before) + 1, listen);
        const auto bad = std::find_if (findings.begin(), findings.end(), [] (const Finding& f) { return ! f.good; });
        if (bad == findings.end())
        {
            outcome.good = outcome.changed = true;
            outcome.text = outcome.attempts == 1 ? "写好了，我检查过："
                                                 : "写好了。前面 " + std::to_string (outcome.attempts - 1) + " 次不对（" + wrongs.back()
                                                       + "），我撤掉重写，这次检查过：";
            for (const auto& f : findings)
                outcome.text += "\n・" + f.text;
            outcome.text += "\n好不好听要你听。不喜欢就按撤销。";
            return outcome;
        }

        wrongs.push_back (bad->text);
        if (const auto r = agent.undoLastChange(); r.failed())
        {
            outcome.changed = true;
            outcome.text = "写了，但检查不对：" + bad->text + "。我想撤掉却没成功（" + r.getError() + "），请按 Ctrl+Z。";
            return outcome;
        }
    }

    outcome.text = (outcome.attempts > 1 ? "我试了 " + std::to_string (outcome.attempts) + " 次都不对，" : std::string ("没做成，"))
                 + "已经全部撤回，工程和原来一样。\n卡在：" + (wrongs.empty() ? std::string ("不知道原因") : wrongs.back());
    return outcome;
}

} // namespace aurora::agent::parts
