// SPDX-License-Identifier: AGPL-3.0-only
#include "BandCaller.h"

#include <algorithm>
#include <string>

#if JUCE_WINDOWS
 #define WIN32_LEAN_AND_MEAN
 #define NOMINMAX
 #include <windows.h>
#endif

namespace aurora::desktop
{

namespace
{
    juce::String zh (const char* text) { return juce::String::fromUTF8 (text); }
    juce::String utf8 (const std::string& text) { return juce::String::fromUTF8 (text.c_str()); }
}

//==============================================================================
/** One running program. It and everything it starts end when this is deleted. */
class BandCaller::Program
{
public:
    static std::unique_ptr<Program> start (const juce::File& file, const std::vector<std::string>& arguments,
                                           const juce::File& folder, const juce::File& log)
    {
        std::unique_ptr<Program> p (new Program());
       #if JUCE_WINDOWS
        // Nothing to read, and all it prints goes to the log.
        SECURITY_ATTRIBUTES inherit { sizeof (SECURITY_ATTRIBUTES), nullptr, TRUE };
        const auto out = CreateFileW (log.getFullPathName().toWideCharPointer(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        const auto in = CreateFileW (L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
        const auto closeFiles = [&] { for (auto h : { out, in }) if (h != INVALID_HANDLE_VALUE) CloseHandle (h); };
        p->job = CreateJobObjectW (nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (out == INVALID_HANDLE_VALUE || in == INVALID_HANDLE_VALUE || p->job == nullptr
            || ! SetInformationJobObject (p->job, JobObjectExtendedLimitInformation, &limits, sizeof (limits)))
        {
            closeFiles();
            return nullptr;
        }

        STARTUPINFOW info {};
        info.cb = sizeof (info);
        info.dwFlags = STARTF_USESTDHANDLES;
        info.hStdInput = in;
        info.hStdOutput = info.hStdError = out;
        PROCESS_INFORMATION started {};
        std::wstring line = utf8 (agent::windowsCommandLine (file.getFullPathName().toStdString(), arguments)).toWideCharPointer();
        // Suspended until it is in the job, so that nothing it starts can stay behind.
        const auto ok = CreateProcessW (file.getFullPathName().toWideCharPointer(), line.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
                                        folder.getFullPathName().toWideCharPointer(), &info, &started);
        closeFiles();
        if (! ok)
            return nullptr;
        p->process = started.hProcess;
        const auto inJob = AssignProcessToJobObject (p->job, started.hProcess);
        if (inJob) ResumeThread (started.hThread);
        else       TerminateProcess (started.hProcess, 1);
        CloseHandle (started.hThread);
        return inJob ? std::move (p) : nullptr;
       #else
        // Development builds only (Linux, macOS CI): no job, no log.
        juce::ignoreUnused (folder, log);
        juce::StringArray line { file.getFullPathName() };
        for (const auto& a : arguments) line.add (utf8 (a));
        return p->child.start (line, 0) ? std::move (p) : nullptr;
       #endif
    }

    ~Program()
    {
       #if JUCE_WINDOWS
        if (process != nullptr) CloseHandle (process);
        if (job != nullptr) CloseHandle (job);   // the last handle: ends all of it
       #else
        child.kill();
       #endif
    }

    bool isRunning() const
    {
       #if JUCE_WINDOWS
        return WaitForSingleObject (process, 0) == WAIT_TIMEOUT;
       #else
        return child.isRunning();
       #endif
    }

    bool failed() const
    {
       #if JUCE_WINDOWS
        DWORD code = 0;
        return GetExitCodeProcess (process, &code) && code != 0;
       #else
        return child.getExitCode() != 0;
       #endif
    }

private:
    Program() = default;
   #if JUCE_WINDOWS
    HANDLE process = nullptr, job = nullptr;
   #else
    mutable juce::ChildProcess child;
   #endif
};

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
    if (! list.existsAsFile())
        return core::Result::ok();
    folder = list.getParentDirectory();
    const auto r = agent::parseBandRoster (list.loadFileAsString().toStdString(), members);
    startIsDue = r.wasOk();
    return r;
}

juce::File BandCaller::findProgram (const agent::BandMember& member) const
{
   #if JUCE_WINDOWS
    const juce::String listSeparator (";"), suffix (".exe");
   #else
    const juce::String listSeparator (":"), suffix;
   #endif
    for (const auto& p : member.programs)
    {
        auto path = utf8 (p);
        for (const char* name : { "LOCALAPPDATA", "APPDATA", "USERPROFILE", "ProgramFiles" })
            path = path.replace ("%" + juce::String (name) + "%", juce::SystemStats::getEnvironmentVariable (name, {}));

        if (! path.containsAnyOf ("/\\"))
        {
            // A bare name: somewhere on the PATH.
            const auto fileName = path.endsWithIgnoreCase (suffix) ? path : path + suffix;
            for (const auto& dir : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}), listSeparator, "\""))
                if (const auto clean = dir.unquoted().trim(); juce::File::isAbsolutePath (clean))
                    if (const auto f = juce::File (clean).getChildFile (fileName); f.exists())
                        return f;
            continue;
        }

        // One folder on the way may be "*" (a version number): the newest counts.
        const auto star = path.indexOfChar ('*');
        juce::File file;
        if (star < 0)
            file = folder.getChildFile (path);
        else
        {
            juce::Time newest;
            const auto rest = path.substring (star + 1).trimCharactersAtStart ("/\\");
            for (const auto& dir : folder.getChildFile (path.substring (0, star)).findChildFiles (juce::File::findDirectories, false))
                if (const auto f = dir.getChildFile (rest); f.existsAsFile() && f.getLastModificationTime() > newest)
                {
                    newest = f.getLastModificationTime();
                    file = f;
                }
        }
        // Programs only: a script (.cmd, .bat) would hand the user's words to a shell.
        if (file.existsAsFile() && (suffix.isEmpty() || file.hasFileExtension (suffix)))
            return file;
    }
    return {};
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

void BandCaller::startThoseWithAurora (bool allowed)
{
    startIsDue = false;
    if (! allowed)
        return;
    for (std::size_t i = 0; i < members.size(); ++i)
        if (members[i].withAurora)
            start (i, {});
}

void BandCaller::start (std::size_t index, const std::string& words)
{
    const auto& m = members[index];
    if (isRunning (index) || isHere (m))
        return;   // it hears the user by itself

    const auto name = utf8 (m.name);
    const auto tell = [this] (const juce::String& news) { if (onNews) onNews (news); };
    const auto program = findProgram (m);
    if (program == juce::File())
        return tell (name + zh (" 叫不到：这台电脑上找不到它的程式"));

    const auto workFolder = m.folder.empty() ? folder : folder.getChildFile (utf8 (m.folder));
    const auto logFolder = folder.getChildFile (zh ("樂手紀錄"));
    if (! workFolder.isDirectory() || logFolder.createDirectory().failed())
        return tell (name + zh (" 叫不到：它的资料夹不见了"));

    const auto log = logFolder.getChildFile (juce::File::createLegalFileName (name) + ".txt");
    std::erase_if (running, [index] (const Running& r) { return r.member == index; });   // closes its old log first
    auto started = Program::start (program, agent::bandArguments (m, words), workFolder, log);
    if (started == nullptr)
        return tell (name + zh (" 叫不到：它的程式开不起来"));

    running.push_back ({ index, std::move (started), log, juce::Time::getMillisecondCounter() });
    startTimer (1000);
    if (! words.empty())
        tell (zh ("去叫 ") + name + zh (" 了，等它一下"));
}

void BandCaller::timerCallback()
{
    std::vector<juce::String> news;
    std::erase_if (running, [&] (const Running& r)
    {
        if (r.program->isRunning())
            return false;
        if (r.program->failed())
        {
            juce::StringArray lines;
            lines.addLines (r.log.loadFileAsString());
            lines.removeEmptyStrings();
            news.push_back (utf8 (members[r.member].name) + zh (" 离开了，它说：")
                              + (lines.isEmpty() ? zh ("（没留话）") : lines[lines.size() - 1].trim().substring (0, 200)));
        }
        return true;
    });
    if (running.empty())
        stopTimer();
    for (const auto& n : news)
        if (onNews) onNews (n);
}

} // namespace aurora::desktop
