// SPDX-License-Identifier: AGPL-3.0-only
#include "ChildProgram.h"

#include "aurora/agent/BandRoster.h"

#if JUCE_WINDOWS
 #define WIN32_LEAN_AND_MEAN
 #define NOMINMAX
 #include <windows.h>
#endif

namespace aurora::desktop
{

namespace
{
    juce::String utf8 (const std::string& text) { return juce::String::fromUTF8 (text.c_str()); }
}

struct ChildProgram::Impl
{
   #if JUCE_WINDOWS
    HANDLE process = nullptr, job = nullptr;
   #else
    mutable juce::ChildProcess child;
   #endif
};

ChildProgram::ChildProgram() : impl (std::make_unique<Impl>()) {}

ChildProgram::~ChildProgram()
{
   #if JUCE_WINDOWS
    if (impl->process != nullptr) CloseHandle (impl->process);
    if (impl->job != nullptr) CloseHandle (impl->job);   // the last handle: ends all of it
   #else
    impl->child.kill();
   #endif
}

bool ChildProgram::isRunning() const
{
   #if JUCE_WINDOWS
    return WaitForSingleObject (impl->process, 0) == WAIT_TIMEOUT;
   #else
    return impl->child.isRunning();
   #endif
}

bool ChildProgram::failed() const
{
   #if JUCE_WINDOWS
    DWORD code = 0;
    return GetExitCodeProcess (impl->process, &code) && code != 0;
   #else
    return impl->child.getExitCode() != 0;
   #endif
}

std::unique_ptr<ChildProgram> ChildProgram::start (const juce::File& file, const std::vector<std::string>& arguments,
                                                   const juce::File& folder, const juce::File& log)
{
    std::unique_ptr<ChildProgram> p (new ChildProgram());
   #if JUCE_WINDOWS
    // Nothing to read, and all it prints goes to the log.
    SECURITY_ATTRIBUTES inherit { sizeof (SECURITY_ATTRIBUTES), nullptr, TRUE };
    const auto out = CreateFileW (log.getFullPathName().toWideCharPointer(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    const auto in = CreateFileW (L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
    const auto closeFiles = [&] { for (auto h : { out, in }) if (h != INVALID_HANDLE_VALUE) CloseHandle (h); };
    p->impl->job = CreateJobObjectW (nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (out == INVALID_HANDLE_VALUE || in == INVALID_HANDLE_VALUE || p->impl->job == nullptr
        || ! SetInformationJobObject (p->impl->job, JobObjectExtendedLimitInformation, &limits, sizeof (limits)))
    {
        closeFiles();
        return nullptr;
    }

    // It gets these two files and nothing else of AURORA's: a program that also
    // inherits AURORA's ports or open project files would keep them open.
    HANDLE files[] { in, out };
    SIZE_T listBytes = 0;
    InitializeProcThreadAttributeList (nullptr, 1, 0, &listBytes);
    std::vector<char> listMemory (listBytes);
    const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST> (listMemory.data());
    if (listBytes == 0 || ! InitializeProcThreadAttributeList (list, 1, 0, &listBytes))
    {
        closeFiles();
        return nullptr;
    }

    STARTUPINFOEXW info {};
    info.StartupInfo.cb = sizeof (info);
    info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    info.StartupInfo.hStdInput = in;
    info.StartupInfo.hStdOutput = info.StartupInfo.hStdError = out;
    info.lpAttributeList = list;
    PROCESS_INFORMATION started {};
    std::wstring line = utf8 (agent::windowsCommandLine (file.getFullPathName().toStdString(), arguments)).toWideCharPointer();
    // Suspended until it is in the job, so that nothing it starts can stay behind.
    const auto ok = UpdateProcThreadAttribute (list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, files, sizeof (files), nullptr, nullptr)
                 && CreateProcessW (file.getFullPathName().toWideCharPointer(), line.data(), nullptr, nullptr, TRUE,
                                    CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                                    folder.getFullPathName().toWideCharPointer(), &info.StartupInfo, &started);
    DeleteProcThreadAttributeList (list);
    closeFiles();
    if (! ok)
        return nullptr;
    p->impl->process = started.hProcess;
    const auto inJob = AssignProcessToJobObject (p->impl->job, started.hProcess);
    if (inJob) ResumeThread (started.hThread);
    else       TerminateProcess (started.hProcess, 1);
    CloseHandle (started.hThread);
    return inJob ? std::move (p) : nullptr;
   #else
    // Development builds only (Linux, macOS CI): no job, no log.
    juce::ignoreUnused (folder, log);
    juce::StringArray line { file.getFullPathName() };
    for (const auto& a : arguments) line.add (utf8 (a));
    return p->impl->child.start (line, 0) ? std::move (p) : nullptr;
   #endif
}

juce::File ChildProgram::find (const std::vector<std::string>& programs, const juce::File& folder)
{
   #if JUCE_WINDOWS
    const juce::String listSeparator (";"), suffix (".exe");
   #else
    const juce::String listSeparator (":"), suffix;
   #endif
    for (const auto& p : programs)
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

} // namespace aurora::desktop
