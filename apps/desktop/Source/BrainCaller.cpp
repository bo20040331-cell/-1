// SPDX-License-Identifier: AGPL-3.0-only
#include "BrainCaller.h"

#include <utility>

namespace aurora::desktop
{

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
