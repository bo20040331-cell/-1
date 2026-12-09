// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/commands/Command.h"
#include "aurora/engine/EditSession.h"

namespace aurora::engine
{

/** Imports an audio file as a clip on a new audio track. Command name: "import_audio".

    apply() adds the track and clip; revert() removes them again. A redo puts
    back the same track and clip (same ids), so later commands that refer to
    them still work after undo and redo. */
class ImportAudioClipCommand final : public commands::Command
{
public:
    ImportAudioClipCommand (EditSession&, juce::File audioFile, double startSeconds = 0.0);

    std::string getName() const override         { return "import_audio"; }
    std::string getDescription() const override;
    core::Result validate() const override;
    core::Result apply() override;
    void revert() override;

    /** The clip created by the last successful apply(). */
    ClipId getClipId() const noexcept { return clipId; }

private:
    EditSession& session;
    juce::File file;
    double start;
    ClipId clipId = 0;
    TrackId trackId = 0;
    EditItemSnapshot imported;   ///< the new track with its clip, for redo
};

} // namespace aurora::engine
