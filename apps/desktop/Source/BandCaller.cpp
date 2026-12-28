// SPDX-License-Identifier: AGPL-3.0-only
#include "BandCaller.h"

#include <algorithm>
#include <string>

namespace aurora::desktop
{

namespace
{
    juce::String zh (const char* text) { return juce::String::fromUTF8 (text); }
    juce::String utf8 (const std::string& text) { return juce::String::fromUTF8 (text.c_str()); }
    double secondsNow() { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

    constexpr double playerPatience = 60.0, brainPatience = 120.0;   ///< seconds from start to connected
}

//==============================================================================
BandCaller::BandCaller (IsHere connected) : isHere (std::move (connected)) {}
BandCaller::~BandCaller() = default;

juce::File BandCaller::findList()
{
    const auto own = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("AURORA/band.json");
    return own.existsAsFile() ? own
                              : juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory()
                                    .getSiblingFile (zh ("樂手名單.json"));
}

core::Result BandCaller::load (const juce::File& list)
{
    members.clear();
    kept.clear();
    if (! list.existsAsFile())
        return core::Result::ok();
    folder = list.getParentDirectory();
    const auto r = agent::parseBandRoster (list.loadFileAsString().toStdString(), members);
    startIsDue = r.wasOk();
    return r;
}

bool BandCaller::isPlayer (const std::string& client) const
{
    return std::any_of (members.begin(), members.end(), [&] (const agent::BandMember& m) { return m.stays && ! m.brain && m.client == client; });
}

bool BandCaller::isRunning (std::size_t member) const
{
    return std::any_of (running.begin(), running.end(), [member] (const Running& r) { return r.member == member && r.program->isRunning(); });
}

bool BandCaller::isBrainWaking() const
{
    if (startIsDue && std::any_of (members.begin(), members.end(), [] (const agent::BandMember& m) { return m.brain && m.withAurora; }))
        return true;
    return std::any_of (running.begin(), running.end(), [this] (const Running& r)
    {
        return members[r.member].brain && r.program->isRunning()
            && juce::Time::getMillisecondCounter() - r.startedMs < longestWakingMs;
    });
}

void BandCaller::userSaid (const std::string& words)
{
    for (const auto i : agent::whoIsCalled (words, members))
        start (i, words);
}

void BandCaller::keepThoseWithAurora (std::function<bool()> allowed)
{
    startIsDue = false;
    playersAllowed = std::move (allowed);
    kept.clear();
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (! members[i].withAurora)
            continue;
        if (members[i].stays || members[i].brain)
            kept.push_back ({ i, agent::StayConnected (members[i].brain ? brainPatience : playerPatience), {}, false, false });
        else if (playersAllowed())
            start (i, {});   // comes, answers, leaves: nothing to keep
    }
    keepConnected();
    if (! kept.empty())
        startTimer (1000);
}

void BandCaller::keepConnected()
{
    using State = agent::StayConnected::State;
    const auto now = secondsNow();
    for (auto& k : kept)
    {
        const auto& m = members[k.member];
        const auto name = m.brain ? juce::String ("Aurora") : utf8 (m.name);
        if (! m.brain && ! playersAllowed())
        {
            k.keeper.switchOff();   // the brain has a connection of its own
            k.reason = zh ("AI 连线关着");
            k.wasHere = k.told = false;
            continue;
        }

        const auto before = k.keeper.getState();
        const bool runs = isRunning (k.member);
        const bool begin = k.keeper.update (now, isHere (m), runs);
        const auto state = k.keeper.getState();
        const auto tell = [this] (const juce::String& news) { if (onNews) onNews (news); };

        if (before == State::off)
            k.reason.clear();
        if (state == State::here)
        {
            k.reason.clear();
            if (before != State::here && k.told)
                tell (name + zh (" 接回来了"));
            k.told = false;
            k.wasHere = true;
        }
        else if (before == State::here && k.wasHere)
        {
            k.told = true;
            tell (name + zh (" 断了，它会自己接回来"));
        }

        if (begin)
        {
            if (runs)
                k.reason = zh ("程式开着，但一直没接进来");
            if (const auto why = launch (k.member, {}); why.isNotEmpty())
                k.reason = why;
        }
        if (state == State::failing && before != State::failing && before != State::off)
        {
            k.told = true;
            tell (name + zh (" 连不上") + (k.reason.isEmpty() ? juce::String() : zh ("：") + k.reason) + zh ("。会继续试，也可以按「重新连接」"));
        }
    }
}

void BandCaller::connectNow()
{
    for (auto& k : kept)
        k.keeper.connectNow (secondsNow());
    keepConnected();
}

std::vector<agent::BandState> BandCaller::getStates() const
{
    std::vector<agent::BandState> states;
    if (startIsDue)
        for (const auto& m : members)
            if (m.withAurora && (m.stays || m.brain))
                states.push_back ({ m.brain ? "Aurora" : m.name, agent::StayConnected::State::connecting, {} });
    for (const auto& k : kept)
        states.push_back ({ members[k.member].brain ? "Aurora" : members[k.member].name, k.keeper.getState(), k.reason.toStdString() });
    return states;
}

void BandCaller::start (std::size_t index, const std::string& words)
{
    const auto& m = members[index];
    if (isHere (m))
        return;   // it hears the user by itself
    if (const auto k = std::find_if (kept.begin(), kept.end(), [index] (const Kept& one) { return one.member == index; });
        k != kept.end() && k->keeper.getState() != agent::StayConnected::State::off)
    {
        // It is on its way or hangs: calling it is the same as pressing "connect".
        k->keeper.connectNow (secondsNow());
        k->told = true;
        if (onNews)
            onNews (zh ("正在把 ") + utf8 (m.name) + zh (" 接上，等它一下"));
        keepConnected();
        return;
    }
    if (isRunning (index))
        return;

    const auto why = launch (index, words);
    if (onNews && why.isNotEmpty())
        onNews (utf8 (m.name) + zh (" 叫不到：") + why);
    else if (onNews && ! words.empty())
        onNews (zh ("去叫 ") + utf8 (m.name) + zh (" 了，等它一下"));
}

juce::String BandCaller::launch (std::size_t index, const std::string& words)
{
    const auto& m = members[index];
    const auto name = utf8 (m.name);
    const auto program = ChildProgram::find (m.programs, folder);
    if (program == juce::File())
        return zh ("这台电脑上找不到它的程式");

    const auto workFolder = m.folder.empty() ? folder : folder.getChildFile (utf8 (m.folder));
    const auto logFolder = folder.getChildFile (zh ("樂手紀錄"));
    if (! workFolder.isDirectory() || logFolder.createDirectory().failed())
        return zh ("它的资料夹不见了");

    const auto log = logFolder.getChildFile (juce::File::createLegalFileName (name) + ".txt");
    std::erase_if (running, [index] (const Running& r) { return r.member == index; });   // closes its old log first
    auto started = ChildProgram::start (program, agent::bandArguments (m, words), workFolder, log);
    if (started == nullptr)
        return zh ("它的程式开不起来");

    running.push_back ({ index, std::move (started), log, juce::Time::getMillisecondCounter() });
    startTimer (1000);
    return {};
}

void BandCaller::timerCallback()
{
    std::vector<juce::String> news;
    std::erase_if (running, [&] (const Running& r)
    {
        if (r.program->isRunning())
            return false;
        juce::StringArray lines;
        lines.addLines (r.log.loadFileAsString());
        lines.removeEmptyStrings();
        const auto last = lines.isEmpty() ? zh ("（没留话）") : lines[lines.size() - 1].trim().substring (0, 200);
        if (const auto k = std::find_if (kept.begin(), kept.end(), [&r] (const Kept& one) { return one.member == r.member; }); k != kept.end())
            k->reason = zh ("程式自己结束了，它最后一句是「") + last + zh ("」");   // it is started again; the user hears of it if that does not help
        else if (r.program->failed())
            news.push_back (utf8 (members[r.member].name) + zh (" 离开了，它说：") + last);
        return true;
    });
    keepConnected();
    if (running.empty() && kept.empty())
        stopTimer();
    for (const auto& n : news)
        if (onNews) onNews (n);
}

} // namespace aurora::desktop
