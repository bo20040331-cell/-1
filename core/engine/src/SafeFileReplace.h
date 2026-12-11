// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_core/juce_core.h>

namespace aurora::engine
{

/** Moves a finished temporary file over target without risking target.
    JUCE's File::moveFileTo deletes an existing target before moving, so a
    failed move would lose it. Here the old file is moved aside first and put
    back if the new one cannot take its place. On failure temp is deleted and
    target is as before. */
inline bool replaceFileSafely (const juce::File& temp, const juce::File& target)
{
    const auto backup = target.getSiblingFile (target.getFileName() + ".old");
    const bool hadTarget = target.existsAsFile();
    backup.deleteFile();

    if (hadTarget && ! target.moveFileTo (backup))
    {
        temp.deleteFile();
        return false;
    }
    if (! temp.moveFileTo (target))
    {
        temp.deleteFile();
        if (hadTarget)
            (void) backup.moveFileTo (target);
        return false;
    }
    backup.deleteFile();
    return true;
}

} // namespace aurora::engine
