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
    // A Redo after the original was deleted uses the copy a save made of it.
    return session.insertAudioClip (session.resolveImportFile (file), start, clipId);
}

void ImportAudioClipCommand::revert()
{
    session.removeAudioClip (clipId);
    clipId = 0;
}

} // namespace aurora::engine
