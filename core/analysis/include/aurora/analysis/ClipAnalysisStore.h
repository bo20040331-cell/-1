// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/analysis/AudioAnalysis.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace aurora::analysis
{

/** The audio a clip plays: which file, and which part of it. A clip whose
    range changed (trimmed, file replaced) needs a new analysis. */
struct AudioSourceRange
{
    std::string fileUtf8;          ///< absolute path
    double offsetSeconds = 0.0;    ///< where in the file the clip starts
    double lengthSeconds = 0.0;

    /** Same file, and offset / length within a millisecond. */
    bool operator== (const AudioSourceRange&) const noexcept;
};

enum class ClipAnalysisState
{
    notAnalysed,
    analysing,
    done,     ///< tempo and key hold the estimates (each with its own status)
    failed    ///< the audio could not be read; see error
};

/** What is known about one clip. */
struct ClipAnalysis
{
    ClipAnalysisState state = ClipAnalysisState::notAnalysed;
    TempoEstimate tempo;
    KeyEstimate key;
    std::string error;             ///< UTF-8; only for failed
};

/** Tempo / key results per clip (M5b), for the UI and the AI assistant (M6).

    Results are kept for the audio range they were computed from: a lookup
    with a different range (the clip was trimmed or its file changed) reads as
    notAnalysed. Not saved with the project (analysis is quick to redo).

    Message thread only: the background worker hands results to the message
    thread, which stores them here. Not thread-safe, never touches audio. */
class ClipAnalysisStore
{
public:
    using ClipKey = std::uint64_t;   ///< aurora::engine::ClipId

    /** State of the clip for the audio it plays now. */
    ClipAnalysis get (ClipKey, const AudioSourceRange& current) const;

    void setAnalysing (ClipKey, const AudioSourceRange&);
    void setResult (ClipKey, const AudioSourceRange&, const TempoEstimate&, const KeyEstimate&);
    void setFailed (ClipKey, const AudioSourceRange&, std::string error);

    /** Forgets one clip / everything (e.g. a new or opened project). */
    void remove (ClipKey);
    void clear();

    /** True if a result arriving for (clip, range) is still wanted: the clip
        is waiting for exactly that range. */
    bool isWaitingFor (ClipKey, const AudioSourceRange&) const;

    /** Called after every change. */
    std::function<void()> onChange;

private:
    struct Entry
    {
        AudioSourceRange range;
        ClipAnalysis analysis;
    };

    void store (ClipKey, const AudioSourceRange&, ClipAnalysis);

    std::map<ClipKey, Entry> entries;
};

} // namespace aurora::analysis
