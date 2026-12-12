// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/analysis/ClipAnalysisStore.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace aurora::desktop
{

/** Runs tempo / key analysis of clips on one background thread (M5b).

    request() is called on the message thread and only queues a job. The
    worker decodes the clip's audio (engine::decodeMonoAudio), runs
    analysis::estimateTempo and estimateKey, and queues the result.
    deliverFinished() — called by the message thread's timer — moves finished
    results into the ClipAnalysisStore, but only for clips still waiting for
    that exact audio range. Nothing here touches the Edit or the audio thread.
    The destructor cancels the running job and joins the thread. */
class ClipAnalyser final : private juce::Thread
{
public:
    using ClipKey = analysis::ClipAnalysisStore::ClipKey;

    explicit ClipAnalyser (analysis::ClipAnalysisStore&);
    ~ClipAnalyser() override;

    /** Queues the clip (marks it analysing in the store). Returns false if it
        is already waiting for the same range. */
    bool request (ClipKey, const analysis::AudioSourceRange&);

    /** Drops queued jobs and stops the running one (e.g. the project closed). */
    void cancelAll();

    /** Message thread: stores finished results. Returns how many were stored. */
    int deliverFinished();

    /** True while a job is queued, running or waiting to be delivered. */
    bool isBusy() const;

    /** Longest stretch of a clip that is analysed (from its start). */
    static constexpr double maxAnalysisSeconds = 600.0;

private:
    struct Job
    {
        ClipKey clip = 0;
        analysis::AudioSourceRange range;
        std::uint64_t generation = 0;    ///< cancelAll() count when queued; older jobs' results are dropped
    };

    struct Finished
    {
        Job job;
        bool failed = false;
        std::string error;
        analysis::TempoEstimate tempo;
        analysis::KeyEstimate key;
    };

    void run() override;
    Finished analyse (const Job&);

    analysis::ClipAnalysisStore& store;

    mutable std::mutex lock;             // guards the four members below (never the audio thread)
    std::deque<Job> queue;
    std::vector<Finished> finished;
    bool running = false;
    std::uint64_t generation = 0;        ///< bumped by cancelAll()

    std::atomic<bool> cancelCurrent { false };
    juce::WaitableEvent wake;
};

} // namespace aurora::desktop
