// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/analysis/ClipAnalysisStore.h"

#include <cmath>
#include <utility>

namespace aurora::analysis
{

bool AudioSourceRange::operator== (const AudioSourceRange& other) const noexcept
{
    return fileUtf8 == other.fileUtf8
        && std::abs (offsetSeconds - other.offsetSeconds) < 0.001
        && std::abs (lengthSeconds - other.lengthSeconds) < 0.001;
}

ClipAnalysis ClipAnalysisStore::get (ClipKey clip, const AudioSourceRange& current) const
{
    if (auto it = entries.find (clip); it != entries.end() && it->second.range == current)
        return it->second.analysis;

    return {};
}

void ClipAnalysisStore::setAnalysing (ClipKey clip, const AudioSourceRange& range)
{
    ClipAnalysis a;
    a.state = ClipAnalysisState::analysing;
    store (clip, range, std::move (a));
}

void ClipAnalysisStore::setResult (ClipKey clip, const AudioSourceRange& range,
                                   const TempoEstimate& tempo, const KeyEstimate& key)
{
    ClipAnalysis a;
    a.state = ClipAnalysisState::done;
    a.tempo = tempo;
    a.key = key;
    store (clip, range, std::move (a));
}

void ClipAnalysisStore::setFailed (ClipKey clip, const AudioSourceRange& range, std::string error)
{
    ClipAnalysis a;
    a.state = ClipAnalysisState::failed;
    a.error = error.empty() ? std::string ("The audio could not be read") : std::move (error);
    store (clip, range, std::move (a));
}

void ClipAnalysisStore::remove (ClipKey clip)
{
    if (entries.erase (clip) > 0 && onChange)
        onChange();
}

void ClipAnalysisStore::clear()
{
    if (entries.empty())
        return;

    entries.clear();
    if (onChange)
        onChange();
}

bool ClipAnalysisStore::isWaitingFor (ClipKey clip, const AudioSourceRange& range) const
{
    const auto it = entries.find (clip);
    return it != entries.end() && it->second.analysis.state == ClipAnalysisState::analysing && it->second.range == range;
}

void ClipAnalysisStore::store (ClipKey clip, const AudioSourceRange& range, ClipAnalysis analysis)
{
    entries[clip] = Entry { range, std::move (analysis) };
    if (onChange)
        onChange();
}

} // namespace aurora::analysis
