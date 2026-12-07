// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"
#include "aurora/project/ProjectSettings.h"

#include <tracktion_engine/tracktion_engine.h>

#include <memory>
#include <string>
#include <vector>

namespace aurora::engine
{

/** One audio clip in the Edit, as the UI and tests see it. */
struct AudioClipInfo
{
    tracktion::EditItemID clipId;
    std::string name;                ///< UTF-8, the file name without extension
    std::string sourceFileUtf8;      ///< absolute path of the source file
    int trackIndex = 0;              ///< 0-based position among the audio tracks
    double startSeconds = 0.0;
    double lengthSeconds = 0.0;
};

/** Wraps the Tracktion Edit of the open project (AGENTS.md §12).

    - The Edit is the engine-side model: audio tracks, clips, tempo and the
      transport. AURORA code never reaches into Tracktion directly; it goes
      through this class.
    - Content changes (insertAudioClip / removeAudioClip) are only called by
      commands (see AudioClipCommands.h), so every change is validated and
      undoable through the CommandBus. Tracktion's own undo history is not
      used and is cleared after each change.
    - Tempo and time signature stay owned by ProjectSettings; applySettings()
      copies them into the Edit whenever the project changes.
    - Message thread only. Playback itself runs on Tracktion's audio thread;
      nothing here runs on, or waits for, the audio thread. */
class EditSession
{
public:
    explicit EditSession (tracktion::Engine&);
    ~EditSession();

    EditSession (const EditSession&) = delete;
    EditSession& operator= (const EditSession&) = delete;

    tracktion::Edit& getEdit() noexcept                    { return *edit; }
    tracktion::Engine& getEngine() noexcept                { return engine; }

    /** Throws the Edit away and starts an empty one (New / Open project). */
    void reset();

    //==============================================================================
    // Transport
    void play();
    void stop();
    bool isPlaying() const;
    double getPositionSeconds() const;
    void setPositionSeconds (double);

    //==============================================================================
    // Project settings -> Edit
    void applySettings (const project::ProjectSettings&);
    double getTempoBpm() const;
    project::TimeSignature getTimeSignature() const;

    //==============================================================================
    // Audio content (called by commands only)

    /** Checks that the file exists and is an audio format the engine can read. */
    core::Result checkAudioFile (const juce::File&) const;

    /** Adds a new audio track at the end with one clip of the whole file at startSeconds.
        On success returns the clip's id; on failure nothing is changed. */
    core::Result insertAudioClip (const juce::File&, double startSeconds, tracktion::EditItemID& newClipId);

    /** Removes the clip and, if it is then empty, the track it was on.
        Returns false if no such clip exists. */
    bool removeAudioClip (tracktion::EditItemID);

    std::vector<AudioClipInfo> getAudioClips() const;
    int getNumAudioTracks() const;

    /** End of the last clip in seconds, 0 for an empty Edit. */
    double getContentEndSeconds() const;

private:
    void createEmptyEdit();
    void clearEngineUndoHistory();

    tracktion::Engine& engine;
    std::unique_ptr<tracktion::Edit> edit;
};

/** Absolute path as UTF-8 (std::string), and back. */
std::string toUtf8 (const juce::File&);
juce::File fileFromUtf8 (const std::string&);

} // namespace aurora::engine
