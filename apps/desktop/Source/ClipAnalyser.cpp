// SPDX-License-Identifier: AGPL-3.0-only
#include "ClipAnalyser.h"

#include "aurora/engine/AudioFileDecoding.h"

namespace aurora::desktop
{

ClipAnalyser::ClipAnalyser (analysis::ClipAnalysisStore& s)
    : juce::Thread ("AURORA clip analysis"), store (s)
{
    startThread (juce::Thread::Priority::low);
}

ClipAnalyser::~ClipAnalyser()
{
    cancelCurrent = true;
    signalThreadShouldExit();
    wake.signal();
    stopThread (10000);
}

bool ClipAnalyser::request (ClipKey clip, const analysis::AudioSourceRange& range)
{
    if (store.isWaitingFor (clip, range))
        return false;

    {
        const std::scoped_lock sl (lock);
        // A newer request for the same clip replaces a queued older one.
        std::erase_if (queue, [clip] (const Job& j) { return j.clip == clip; });
        queue.push_back ({ clip, range, generation });
    }

    store.setAnalysing (clip, range);
    wake.signal();
    return true;
}

void ClipAnalyser::cancelAll()
{
    const std::scoped_lock sl (lock);
    ++generation;           // a job already running finishes into nothing (see run())
    queue.clear();
    finished.clear();
    cancelCurrent = true;   // ...and ends early
}

int ClipAnalyser::deliverFinished()
{
    std::vector<Finished> done;
    {
        const std::scoped_lock sl (lock);
        done.swap (finished);
    }

    int stored = 0;
    for (auto& f : done)
    {
        if (! store.isWaitingFor (f.job.clip, f.job.range))
            continue;   // the clip was trimmed, re-analysed, deleted or the project changed

        if (f.failed)
            store.setFailed (f.job.clip, f.job.range, f.error);
        else
            store.setResult (f.job.clip, f.job.range, f.tempo, f.key);
        ++stored;
    }
    return stored;
}

bool ClipAnalyser::isBusy() const
{
    const std::scoped_lock sl (lock);
    return running || ! queue.empty() || ! finished.empty();
}

void ClipAnalyser::run()
{
    while (! threadShouldExit())
    {
        Job job;
        {
            const std::scoped_lock sl (lock);
            if (! queue.empty())
            {
                job = std::move (queue.front());
                queue.pop_front();
                running = true;
                cancelCurrent = false;
            }
        }

        if (job.clip == 0)
        {
            wake.wait (500);
            continue;
        }

        auto result = analyse (job);

        const std::scoped_lock sl (lock);
        running = false;
        if (job.generation == generation)   // checked under the lock cancelAll() takes: no gap
            finished.push_back (std::move (result));
    }
}

ClipAnalyser::Finished ClipAnalyser::analyse (const Job& job)
{
    Finished f;
    f.job = job;

    const auto audio = engine::decodeMonoAudio (job.range.fileUtf8, job.range.offsetSeconds, job.range.lengthSeconds,
                                                maxAnalysisSeconds, &cancelCurrent);
    if (audio.result.failed())
    {
        f.failed = true;
        f.error = audio.result.getError();
        return f;
    }

    analysis::TempoOptions tempoOptions;
    tempoOptions.maxSeconds = maxAnalysisSeconds;
    tempoOptions.cancel = &cancelCurrent;
    f.tempo = analysis::estimateTempo (audio.samples, audio.sampleRate, tempoOptions);

    analysis::AnalysisOptions keyOptions;
    keyOptions.maxSeconds = maxAnalysisSeconds;
    keyOptions.cancel = &cancelCurrent;
    f.key = analysis::estimateKey (audio.samples, audio.sampleRate, keyOptions);
    return f;
}

} // namespace aurora::desktop
