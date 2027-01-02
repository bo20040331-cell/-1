// SPDX-License-Identifier: AGPL-3.0-only
#include "BrainCaller.h"

#include "aurora/agent/Sha256.h"

#include <utility>

namespace aurora::desktop
{

namespace
{
    /** "service.py 86280b91, core.py a566219f": the script it is started with, and those beside it. */
    juce::String printOf (const std::vector<std::string>& arguments, const juce::File& folder)
    {
        for (const auto& a : arguments)
        {
            const auto name = juce::String::fromUTF8 (a.c_str());
            if (! name.endsWithIgnoreCase (".py"))
                continue;
            const auto script = folder.getChildFile (name);
            auto files = script.getParentDirectory().findChildFiles (juce::File::findFiles, false, "*.py");
            files.sort();
            juce::StringArray all;
            for (const auto& f : files)
                if (all.size() < 20 && f.getSize() < 1 << 20)
                    if (juce::MemoryBlock data; f.loadFileAsData (data))
                        all.add (f.getFileName() + " " + juce::String (agent::Sha256::ofText ({ static_cast<const char*> (data.getData()), data.getSize() }).substr (0, 8)));
            return all.joinIntoString (", ");
        }
        return {};
    }
}

juce::File BrainCaller::findSetup() const
{
    const auto own = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("AURORA").getChildFile (fileName);
    return own.existsAsFile() ? own
                              : juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory()
                                    .getSiblingFile (juce::String::fromUTF8 ("Aurora新大腦")).getChildFile (fileName);
}

core::Result BrainCaller::load (const juce::File& file)
{
    sleep();
    setup = {};
    if (! file.existsAsFile())
        return core::Result::ok();
    folder = file.getParentDirectory();
    return agent::brain::parseSetup (file.loadFileAsString().toStdString(), setup);
}

bool BrainCaller::isAwake() const
{
    return hello.port > 0 && program != nullptr && program->isRunning();
}

void BrainCaller::wake()
{
    if (! isThere() || isAwake() || isTimerRunning())
        return;

    program = nullptr;
    hello = {};
    const auto file = ChildProgram::find (setup.programs, folder);
    helloFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("aurora-brain-" + juce::Uuid().toString() + ".json");
    if (file != juce::File())
    {
        auto arguments = setup.arguments;
        arguments.insert (arguments.end(), { "--hello", helloFile.getFullPathName().toStdString() });
        print = printOf (setup.arguments, folder);
        program = ChildProgram::start (file, arguments, folder, folder.getChildFile (fileName.upToLastOccurrenceOf (".", false, false) + juce::String::fromUTF8 ("-紀錄.txt")));
    }
    startedMs = juce::Time::getMillisecondCounter();
    startTimer (200);   // also when it did not start: whoever asks next hears why
}

void BrainCaller::sleep()
{
    program = nullptr;
    hello = {};
    if (isTimerRunning())
        fail ("关着");
}

void BrainCaller::whenAwake (std::function<void (const agent::brain::Hello&)> then)
{
    if (isAwake())
        return then (hello);
    if (! isThere())
    {
        agent::brain::Hello none;
        none.error = (juce::String::fromUTF8 ("这台电脑上没有") + name).toStdString();
        return then (none);
    }
    waiting.push_back (std::move (then));
    wake();
}

void BrainCaller::timerCallback()
{
    if (program == nullptr)
        return fail ("的程式开不起来");

    const bool running = program->isRunning();   // before the file: it may write why, then end
    agent::brain::Hello said;
    if (helloFile.existsAsFile() && agent::brain::parseHello (helloFile.loadFileAsString().toStdString(), said))
        return finish (said);
    if (! running)
        return fail ("的程式自己结束了");
    if (juce::Time::getMillisecondCounter() - startedMs > static_cast<juce::uint32> (patienceMs))
        return fail ("太久没醒来");
}

void BrainCaller::fail (const char* why)
{
    agent::brain::Hello none;
    none.error = (name + juce::String::fromUTF8 (why)).toStdString();
    finish (none);
}

void BrainCaller::finish (const agent::brain::Hello& said)
{
    stopTimer();
    if (helloFile != juce::File())
        (void) helloFile.deleteFile();   // it holds the key
    if (said.error.empty())
        hello = said;
    else
        program = nullptr;
    for (const auto& tell : std::exchange (waiting, {}))
        tell (said);
}

} // namespace aurora::desktop
