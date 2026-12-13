// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/agent/CloudModel.h"

#include <juce_core/juce_core.h>

namespace aurora::agent::cloud
{

/** Where the monthly cloud usage is kept, so that the limit holds across
    restarts and across several AURORA windows at once (M6e).

    Every change happens under an inter-process lock: the file is read again,
    changed and written back (via a temporary file) before the lock is let go.
    A request is only sent after its count was written; if the file cannot be
    written, the request is refused. A damaged file counts as "this month used
    up" (CloudUsage::usedUpFor), never as "nothing used".

    With no file (tests, the smoke test) the usage is kept in memory only. */
class CloudUsageLedger
{
public:
    /** <user app data>/AURORA/CloudUsage.json */
    static juce::File defaultFile();

    explicit CloudUsageLedger (juce::File file = {});

    /** Counts one request for `month` if the limit allows it; otherwise (or
        if the count cannot be saved) fails with a message for the user. */
    core::Result reserve (const CloudSettings&, const std::string& month);

    /** Adds the tokens the provider reported (best effort). */
    void addTokens (std::int64_t inputTokens, std::int64_t outputTokens);

    /** The usage for `month`, as stored now. */
    CloudUsage read (const std::string& month) const;

    const juce::File& getFile() const noexcept   { return file; }

private:
    /** Reads the stored usage (caller holds the lock). */
    CloudUsage load (const std::string& month) const;
    bool save (const CloudUsage&);

    juce::File file;
    CloudUsage memory;   ///< without a file
};

} // namespace aurora::agent::cloud
