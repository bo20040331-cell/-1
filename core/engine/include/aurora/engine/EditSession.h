// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"
#include "aurora/project/ProjectSettings.h"

#include "aurora/engine/EngineHost.h"
#include "aurora/project/ProjectContent.h"

#include <juce_core/juce_core.h>

#include <cstdint>

#include <memory>
#include <string>
#include <vector>

namespace aurora::engine
{

/** Identifies a clip in the Edit (Tracktion's EditItemID as a plain number). 0 = none. */
using ClipId = std::uint64_t;

/** One audio clip in the Edit, as the UI and tests see it. */
struct AudioClipInfo
{
    ClipId clipId = 0;
    std::string name;                ///< UTF-8, the file name without extension
    std::string sourceFileUtf8;      ///< absolute path of the source file
    int trackIndex = 0;              ///< 0-based position among the audio tracks
    double startSeconds = 0.0;
    double lengthSeconds = 0.0;
};

/** An audio input the engine can record from (one mono input or a stereo pair). */
struct AudioInputInfo
{
    std::string name;     ///< UTF-8, as the audio driver names it
    bool stereo = false;
};

/** One file a recording produced, and where it starts in the project. */
struct RecordedTake
{
    juce::File file;
    double startSeconds = 0.0;
};

/** Format of an exported WAV file (EditSession::exportWav). */
struct ExportOptions
{
    double sampleRate = 48000.0;   ///< 44100, 48000, 88200, 96000 ...
    int bitDepth = 24;             ///< 16, 24 or 32 (float)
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
    - No Tracktion type appears in this header (opaque Impl); the Tracktion
      Edit stays inside core/engine's .cpp files.
    - As the ProjectDocument's ProjectContent it saves the Edit into the
      .aurora folder (edit.tracktionedit + audio/) and loads it back.
    - Message thread only. Playback itself runs on Tracktion's audio thread;
      nothing here runs on, or waits for, the audio thread. */
class EditSession final : public project::ProjectContent
{
public:
    /** File and folder names inside the .aurora project folder (format version 2). */
    static constexpr const char* editFileName = "edit.tracktionedit";
    static constexpr const char* audioFolderName = "audio";

    explicit EditSession (EngineHost&);
    ~EditSession() override;

    EditSession (const EditSession&) = delete;
    EditSession& operator= (const EditSession&) = delete;

    EngineHost& getEngineHost() noexcept                   { return host; }

    /** Throws the Edit away and starts an empty, unsaved one. */
    void reset();

    //==============================================================================
    // ProjectContent (called by ProjectDocument)

    /** Copies every clip's audio file that is not yet in <folder>/audio/ into it
        (reusing an identical copy already there; a numbered name if a different
        file has that name) and writes <folder>/edit.tracktionedit through a
        temporary file, with clip paths relative to the project folder
        ("audio/x.wav"). Only the written copy of the Edit gets the new paths:
        the open Edit is not changed, so saving never bypasses the CommandBus. */
    core::Result saveContent (const std::filesystem::path& projectFolder) override;

    /** Loads <folder>/edit.tracktionedit into a new Edit and swaps it in only on
        success (playback of the old Edit continues if loading fails). Relative
        clip paths are turned into absolute ones inside <folder> while loading.
        A format version 1 folder has no edit file and gives an empty Edit; from
        version 2 a missing edit file is an error. Clips whose audio file is
        missing are kept; see getMissingAudioFiles(). */
    core::Result loadContent (const std::filesystem::path& projectFolder, int formatVersion) override;

    /** Writes <folder>/edit.tracktionedit with absolute audio paths, for autosave.
        Copies no audio and changes nothing in the open Edit. An original that
        was deleted after a save is written as the project's copy of it. */
    core::Result writeSnapshot (const std::filesystem::path& folder) override;

    void clearContent() override                           { reset(); }

    /** Source paths (UTF-8) of clips whose audio file does not exist. */
    std::vector<std::string> getMissingAudioFiles() const;

    //==============================================================================
    // Transport
    void play();
    void stop();
    bool isPlaying() const;
    double getPositionSeconds() const;
    void setPositionSeconds (double);

    /** Starts playback; at or past the end of the content it first goes back to 0. */
    void playFromStartIfAtEnd();

    /** If playing and the position has reached the end of the last clip, stops
        and returns true. Called by the UI timer so playback does not run on in silence. */
    bool stopIfPastEnd();

    //==============================================================================
    // Project settings -> Edit
    void applySettings (const project::ProjectSettings&);
    double getTempoBpm() const;
    project::TimeSignature getTimeSignature() const;

    //==============================================================================
    // Audio content (called by commands only)

    /** Checks that the file exists and is an audio format the engine can read. */
    core::Result checkAudioFile (const juce::File&) const;

    /** The file to import for `original`: itself if it exists, otherwise the copy
        that a save made of it inside the project (so Undo then Redo of an import
        still works after the original was deleted), otherwise `original`. */
    juce::File resolveImportFile (const juce::File& original) const;

    /** Adds a new audio track at the end with one clip of the whole file at startSeconds.
        On success returns the clip's id; on failure nothing is changed. */
    core::Result insertAudioClip (const juce::File&, double startSeconds, ClipId& newClipId);

    /** Removes the clip and, if it is then empty, the track it was on.
        Returns false if no such clip exists. */
    bool removeAudioClip (ClipId);

    std::vector<AudioClipInfo> getAudioClips() const;
    int getNumAudioTracks() const;

    /** End of the last clip in seconds, 0 for an empty Edit. */
    double getContentEndSeconds() const;

    /** Renders [start, end) of the Edit offline (no audio device needed) and
        returns the peak sample magnitude of the track mix, about 0 for
        silence. The master volume is NOT applied (use exportWav() to hear the
        final mix). Blocks the calling thread; never call it from the audio thread. */
    float measureOutputPeak (double startSeconds, double endSeconds);

    //==============================================================================
    // Master volume (set by SetMasterVolumeCommand only)

    static constexpr float minMasterVolumeDb = -60.0f;
    static constexpr float maxMasterVolumeDb = 6.0f;

    /** The Edit's master volume in dB. New projects start at 0 dB. Saved with the
        project (it is part of the Edit). */
    float getMasterVolumeDb() const;

    /** Fails, changing nothing, if db is not finite or outside
        [minMasterVolumeDb, maxMasterVolumeDb]. */
    core::Result setMasterVolumeDb (float db);

    //==============================================================================
    // Recording
    //
    // startRecording() puts a temporary track at the end of the Edit, routes the
    // input to it and starts the transport in record mode (existing tracks play
    // along). stopRecording() stops, collects what was recorded, and removes the
    // temporary track again, so the Edit is back as it was. The caller then adds
    // each take through ImportAudioClipCommand at its start position, which makes
    // the recording one undoable step like any other change (AGENTS.md §6, §12).
    // Input monitoring is off (no feedback through the speakers).

    /** The audio inputs of the current audio device (enabled in Audio Settings). */
    std::vector<AudioInputInfo> getAudioInputs() const;

    /** Where recorded WAV files are written. Created when recording starts. */
    void setRecordingFolder (const juce::File&);
    juce::File getRecordingFolder() const;

    /** Fails, changing nothing, if already recording, the input does not exist
        or the recording folder cannot be created. */
    core::Result startRecording (int inputIndex);

    bool isRecording() const;

    /** Stops recording (and playback). Returns the takes in recording order;
        empty if nothing was recorded or no recording was running. */
    std::vector<RecordedTake> stopRecording();

    //==============================================================================
    // Export

    /** Renders the whole project (0 to the end of the last clip) offline, with
        the master volume, into a WAV file. The file is written next to `target`
        under a temporary name and only then moved over `target`, so a failed
        export never leaves a half-written file or damages an existing one.
        Fails on an empty project or invalid options. Stops playback. Blocks the
        message thread until done (a progress window comes later). Changes
        nothing in the project, so it is not a command. */
    core::Result exportWav (const juce::File& target, const ExportOptions& = {});

private:
    struct Impl;   // Tracktion Engine reference, the Edit, saved copies (EditSession.cpp)

    EngineHost& host;
    std::unique_ptr<Impl> impl;
};

/** Absolute path as UTF-8 (std::string), and back. */
std::string toUtf8 (const juce::File&);
juce::File fileFromUtf8 (const std::string&);

} // namespace aurora::engine
