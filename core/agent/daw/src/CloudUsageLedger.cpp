// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/agent/CloudUsageLedger.h"

#include <mutex>

namespace aurora::agent::cloud
{

using core::Result;

namespace
{
    /** One lock for every AURORA process of this user. */
    juce::InterProcessLock& usageLock()
    {
        static juce::InterProcessLock lock ("AURORA-CloudUsage");
        return lock;
    }

    /** Threads of this process (InterProcessLock only keeps other processes out). */
    std::mutex& threadLock()
    {
        static std::mutex lock;
        return lock;
    }

    /** Waits up to 5 s for another AURORA; the message thread is never held longer. */
    struct Locked
    {
        std::lock_guard<std::mutex> threads { threadLock() };
        bool ok = false;
        Locked()
        {
            for (int i = 0; i < 50 && ! ok; ++i)
                ok = usageLock().enter (100);
        }
        ~Locked() { if (ok) usageLock().exit(); }
    };
}

juce::File CloudUsageLedger::defaultFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("AURORA")
               .getChildFile ("CloudUsage.json");
}

CloudUsageLedger::CloudUsageLedger (juce::File f) : file (std::move (f)) {}

CloudUsage CloudUsageLedger::load (const std::string& month) const
{
    if (file == juce::File())
        return memory.forMonth (month);

    if (! file.exists())
        return CloudUsage().forMonth (month);   // never used

    CloudUsage stored;
    try
    {
        if (CloudUsage::fromJson (Json::parse (file.loadFileAsString().toStdString()), stored))
            return stored.forMonth (month);
    }
    catch (const Json::exception&) {}

    // Damaged (or unreadable): counts as used up for the month, not as zero.
    return CloudUsage::usedUpFor (month);
}

bool CloudUsageLedger::save (const CloudUsage& usage)
{
    if (file == juce::File())
    {
        memory = usage;
        return true;
    }

    if (! file.getParentDirectory().createDirectory())
        return false;

    juce::TemporaryFile temp (file);
    if (! temp.getFile().replaceWithText (juce::String::fromUTF8 (usage.toJson().dump().c_str())))
        return false;
    return temp.overwriteTargetFileWithTemporary();
}

Result CloudUsageLedger::reserve (const CloudSettings& settings, const std::string& month)
{
    const Locked locked;
    if (! locked.ok)
        return Result::fail ("Another AURORA window is busy with the cloud usage; please try again");

    auto usage = load (month);
    if (auto r = reserveRequest (usage, settings, month); r.failed())
        return r;

    if (! save (usage))
        return Result::fail ("Could not save the cloud usage count (" + file.getFullPathName().toStdString()
                             + "), so nothing was sent");
    return Result::ok();
}

void CloudUsageLedger::addTokens (std::int64_t inputTokens, std::int64_t outputTokens)
{
    const Locked locked;
    if (! locked.ok)
        return;

    auto usage = load (currentMonth());
    recordTokens (usage, inputTokens, outputTokens);
    (void) save (usage);
}

CloudUsage CloudUsageLedger::read (const std::string& month) const
{
    const Locked locked;
    return load (month);
}

} // namespace aurora::agent::cloud
