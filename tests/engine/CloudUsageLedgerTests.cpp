// SPDX-License-Identifier: AGPL-3.0-only
// M6e: the monthly cloud limit is kept in a file shared by every AURORA
// window; a damaged file blocks the month instead of resetting it.

#include "aurora/agent/CloudUsageLedger.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <thread>
#include <vector>

using namespace aurora;
using namespace aurora::agent::cloud;

namespace
{
    CloudSettings usable (int limit)
    {
        CloudSettings s;
        s.enabled = true;
        s.apiKey = "k";
        s.monthlyRequestLimit = limit;
        return s;
    }

    struct TempFolder
    {
        juce::TemporaryFile temp;
        juce::File dir = temp.getFile();
        TempFolder()  { dir.createDirectory(); }
        ~TempFolder() { dir.deleteRecursively(); }
    };
}

TEST_CASE ("Cloud usage: two windows share one monthly limit", "[engine][agent][cloud]")
{
    TempFolder folder;
    const auto file = folder.dir.getChildFile ("CloudUsage.json");
    CloudUsageLedger first (file), second (file);   // like two AURORA windows

    CHECK (first.reserve (usable (3), "2027-02").wasOk());
    CHECK (second.reserve (usable (3), "2027-02").wasOk());
    CHECK (first.reserve (usable (3), "2027-02").wasOk());
    CHECK (second.reserve (usable (3), "2027-02").failed());   // 3 used between them
    CHECK (first.read ("2027-02").requests == 3);

    // Many threads at once never send more than the limit.
    TempFolder other;
    const auto shared = other.dir.getChildFile ("CloudUsage.json");
    std::atomic<int> allowed { 0 };
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t)
        threads.emplace_back ([&]
        {
            CloudUsageLedger ledger (shared);
            for (int i = 0; i < 10; ++i)
                if (ledger.reserve (usable (25), "2027-02").wasOk())
                    ++allowed;
        });
    for (auto& t : threads)
        t.join();
    CHECK (allowed == 25);
    CHECK (CloudUsageLedger (shared).read ("2027-02").requests == 25);

    // A new month starts again; restarting (a new ledger) keeps the count.
    CHECK (CloudUsageLedger (file).read ("2027-02").requests == 3);
    CHECK (CloudUsageLedger (file).reserve (usable (3), "2027-03").wasOk());
}

TEST_CASE ("Cloud usage: a damaged or unwritable record blocks the request", "[engine][agent][cloud]")
{
    TempFolder folder;
    const auto file = folder.dir.getChildFile ("CloudUsage.json");

    for (const auto* text : { "{not json", R"({"month":"2027-02","requests":"0"})", R"({"month":"2027-02","requests":-1,"input_tokens":0,"output_tokens":0})" })
    {
        INFO (text);
        REQUIRE (file.replaceWithText (text));
        CloudUsageLedger ledger (file);
        const auto r = ledger.reserve (usable (CloudSettings::maxMonthlyRequestLimit), "2027-02");
        CHECK (r.failed());
        CHECK (r.getError().find ("limit") != std::string::npos);
    }

    // The folder cannot be made (a file is in the way): the count cannot be
    // saved, so the request is refused before anything is sent.
    const auto inTheWay = folder.dir.getChildFile ("notAFolder");
    REQUIRE (inTheWay.replaceWithText ("x"));
    CloudUsageLedger cannotSave (inTheWay.getChildFile ("CloudUsage.json"));
    const auto r = cannotSave.reserve (usable (10), "2027-02");
    CHECK (r.failed());
    CHECK (r.getError().find ("Could not save") != std::string::npos);

    // Without a file (smoke test): in memory only.
    CloudUsageLedger memory;
    CHECK (memory.reserve (usable (1), "2027-02").wasOk());
    CHECK (memory.reserve (usable (1), "2027-02").failed());
}
