// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/AudioClipCommands.h"

#include <cmath>

namespace aurora::engine
{

using core::Result;

ImportAudioClipCommand::ImportAudioClipCommand (EditSession& s, juce::File f, double startSeconds)
    : session (s), file (std::move (f)), start (startSeconds)
{
}

std::string ImportAudioClipCommand::getDescription() const
{
    return "Import Audio \"" + file.getFileName().toStdString() + "\"";
}

Result ImportAudioClipCommand::validate() const
{
    if (auto r = session.checkAudioFile (session.resolveImportFile (file)); r.failed())
        return r;

    if (! std::isfinite (start) || start < 0.0)
        return Result::fail ("Clip start must be zero or later");

    return Result::ok();
}

Result ImportAudioClipCommand::apply()
{
    // Redo: the same track and clip again. A Redo after the original was
    // deleted uses the copy a save made of it (restoreTrack does that).
    if (! imported.isEmpty())
        return session.restoreTrack (imported);

    if (auto r = session.insertAudioClip (session.resolveImportFile (file), start, clipId); r.failed())
        return r;

    const auto clip = session.findAudioClip (clipId);
    trackId = clip ? clip->trackId : 0;
    imported = session.snapshotTrack (trackId);
    return Result::ok();
}

void ImportAudioClipCommand::revert()
{
    session.removeTrack (trackId);
}

} // namespace aurora::engine
