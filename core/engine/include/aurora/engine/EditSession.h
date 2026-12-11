// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"
#include "aurora/project/ProjectSettings.h"

#include "aurora/engine/EngineHost.h"
#include "aurora/project/ProjectContent.h"

#include <juce_core/juce_core.h>

#include <cstdint>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace aurora::engine
{

/** Identifies a clip in the Edit (Tracktion's EditItemID as a plain number). 0 = none. */
using ClipId = std::uint64_t;

/** Identifies a track in the Edit (Tracktion's EditItemID as a plain number). 0 = none. */
using TrackId = std::uint64_t;

/** One audio track, top to bottom, as the UI and tests see it. */
struct AudioTrackInfo
{
    TrackId trackId = 0;
    std::string name;                ///< UTF-8
    bool muted = false;
    bool solo = false;
    bool instrument = false;         ///< has the built-in synth: MIDI clips on it make sound (M3)
    std::string instrumentPreset;    ///< instrument tracks: id of the synth's sound (M3d), else empty
};

/** One of the built-in synth's sounds (M3d). */
struct InstrumentPresetInfo
{
    std::string id;                  ///< stable, saved in projects, e.g. "saw-lead"
    std::string name;                ///< shown to the user, e.g. "Saw Lead"
};

/** One MIDI note. Times are in beats (quarter notes) from the start of the
    clip's content, so notes follow the tempo. */
struct MidiNoteInfo
{
    int pitch = 60;                  ///< MIDI note number 0-127 (60 = middle C)
    double startBeat = 0.0;
    double lengthBeats = 1.0;
    int velocity = 100;              ///< 1-127

    /** Same pitch, velocity and (within a millionth of a beat) times. */
    bool operator== (const MidiNoteInfo&) const;
};

/** One MIDI clip on an instrument track, as the UI and tests see it. */
struct MidiClipInfo
{
    ClipId clipId = 0;
    std::string name;
    int trackIndex = 0;              ///< 0-based position among the tracks
    TrackId trackId = 0;
    double startSeconds = 0.0;
    double lengthSeconds = 0.0;
    double startBeat = 0.0;          ///< where the clip starts in the project, in beats
    double lengthBeats = 0.0;
    /** The part of the content the clip plays: note beats from contentStartBeat
        (at the clip's start) to contentEndBeat (at its end). Notes outside it are
        kept but not heard. 0 and lengthBeats unless the start was trimmed. */
    double contentStartBeat = 0.0;
    double contentEndBeat = 0.0;
    std::vector<MidiNoteInfo> notes; ///< sorted by start, then pitch
};

/** One audio clip in the Edit, as the UI and tests see it. */
struct AudioClipInfo
{
    ClipId clipId = 0;
    std::string name;                ///< UTF-8, the file name without extension
    std::string sourceFileUtf8;      ///< absolute path of the source file
    int trackIndex = 0;              ///< 0-based position among the audio tracks
    double startSeconds = 0.0;
    double lengthSeconds = 0.0;
    TrackId trackId = 0;
    double offsetSeconds = 0.0;      ///< where in the source file the clip starts playing
    double sourceSeconds = 0.0;      ///< playable length of the source: offset + length never exceeds it
};

/** A saved copy of one track (with its clips) or one clip, ids included, so
    that an undo or redo can put it back exactly as it was. Commands keep
    these; only EditSession can make or read them. Cheap to copy. */
class EditItemSnapshot
{
public:
    bool isEmpty() const noexcept    { return data == nullptr; }

private:
    friend class EditSession;
    struct Data;   // EditSession.cpp
    std::shared_ptr<const Data> data;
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
    - Content changes (tracks, clips, mute/solo) are only called by commands
      (AudioClipCommands.h, TrackCommands.h), so every change is validated and
      undoable through the CommandBus. Undo puts back saved copies of tracks
      and clips (EditItemSnapshot), so ids stay the same through undo and redo. Tracktion's own undo history is not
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

    /** Adds a clip of the whole file to an existing track at startSeconds
        (other clips on the track stay; overlapping clips both play). */
    core::Result insertAudioClipOnTrack (const juce::File&, TrackId, double startSeconds, ClipId& newClipId);

    /** Removes the clip and, if it is then empty, the track it was on.
        Returns false if no such clip exists. */
    bool removeAudioClip (ClipId);

    /** Audio clips of all tracks, track by track (top to bottom). MIDI clips: getMidiClips(). */
    std::vector<AudioClipInfo> getAudioClips() const;
    std::optional<AudioClipInfo> findAudioClip (ClipId) const;
    int getNumAudioTracks() const;

    //==============================================================================
    // Tracks (called by commands only, see TrackCommands.h)

    /** All tracks (audio and instrument tracks), top to bottom. */
    std::vector<AudioTrackInfo> getAudioTracks() const;

    /** Position among the audio tracks, -1 if there is no such track. */
    int getTrackIndex (TrackId) const;

    /** Inserts an empty audio track so that it becomes the audio track at
        `index` (clamped to 0..number of tracks). Tracks without a name of
        their own are shown as "Track <position>". */
    core::Result insertAudioTrack (int index, TrackId& newTrackId);

    /** A copy of the track and its clips, and its position. Empty if there is no such track. */
    EditItemSnapshot snapshotTrack (TrackId) const;

    /** Deletes the track and its clips. Returns false if there is no such track. */
    bool removeTrack (TrackId);

    /** Puts a track from snapshotTrack() back at its old position, with the same
        id and clips. Fails if that track still exists. Clips whose original
        audio file was deleted use the copy a save made of it (resolveImportFile). */
    core::Result restoreTrack (const EditItemSnapshot&);

    /** Fail if there is no such track. A soloed track silences every track
        that is not soloed (Tracktion's solo). */
    core::Result setTrackMute (TrackId, bool muted);
    core::Result setTrackSolo (TrackId, bool solo);

    /** A copy of the clip and the track it is on. Empty if there is no such clip. */
    EditItemSnapshot snapshotClip (ClipId) const;

    /** Removes one clip; its track stays, even if empty. Returns false if there is no such clip. */
    bool removeClip (ClipId);

    //==============================================================================
    // Instrument tracks and MIDI (M3, called by commands only, see MidiCommands.h)

    /** Like insertAudioTrack(), with AURORA's built-in synth on it (Tracktion's
        4OSC plugin, part of Tracktion Engine), so MIDI clips on it make sound. */
    core::Result insertInstrumentTrack (int index, TrackId& newTrackId);

    /** True if the track has the built-in synth. */
    bool isInstrumentTrack (TrackId) const;

    /** The built-in synth's sounds (M3d), in menu order. The first one,
        "sine", is the sound a new instrument track starts with. */
    static const std::vector<InstrumentPresetInfo>& getInstrumentPresets();
    static constexpr const char* defaultInstrumentPreset = "sine";

    /** Id of the sound the track's synth plays (projects from before M3d:
        "sine"). Empty if the track is not an instrument track. */
    std::string getInstrumentPreset (TrackId) const;

    /** Gives the track's synth one of getInstrumentPresets(): every synth
        setting is set, so the result does not depend on the sound before.
        Fails, changing nothing, if the track is not an instrument track or
        the id is unknown. Called by SetInstrumentPresetCommand. */
    core::Result setInstrumentPreset (TrackId, const std::string& presetId);

    /** All settings of the track's synth as text (for undo); empty if the
        track is not an instrument track. restoreInstrumentState() puts them
        back exactly. */
    std::string getInstrumentState (TrackId) const;
    core::Result restoreInstrumentState (TrackId, const std::string& state);

    /** Shortest note and shortest MIDI clip, in beats. */
    static constexpr double minNoteBeats = 1.0 / 64.0;
    static constexpr double minMidiClipBeats = 1.0 / 16.0;

    /** Checks pitch 0-127, velocity 1-127, start >= 0, length >= minNoteBeats. */
    static core::Result checkMidiNote (const MidiNoteInfo&);

    /** Adds an empty MIDI clip on an instrument track. Beats are project beats
        (0 = the start of the project). */
    core::Result insertMidiClip (TrackId, double startBeat, double lengthBeats, ClipId& newClipId,
                                 const std::string& name = "MIDI");

    /** MIDI clips of all tracks, track by track (top to bottom), with their notes. */
    std::vector<MidiClipInfo> getMidiClips() const;
    std::optional<MidiClipInfo> findMidiClip (ClipId) const;

    /** Replaces all notes of the MIDI clip. Fails, changing nothing, if the clip
        does not exist or a note is invalid (checkMidiNote). */
    core::Result setMidiNotes (ClipId, const std::vector<MidiNoteInfo>&);

    /** Plays a note on the track's synth right away (clicking a note in the
        piano roll), whether or not the transport runs, until stopNotePreview().
        Not a command: nothing in the project changes. Fails if the track is
        not an instrument track or the values are out of range. */
    core::Result startNotePreview (TrackId, int pitch, int velocity);
    void stopNotePreview();

    /** Project beats <-> seconds with the current tempo. */
    double beatsToSeconds (double beats) const;
    double secondsToBeats (double seconds) const;

    //==============================================================================
    // Clip editing (called by commands only, see AudioClipCommands.h). All
    // fail without changing anything if the clip or track does not exist or
    // the values are out of range.

    /** Shortest clip a trim or split may leave. */
    static constexpr double minClipSeconds = 0.01;

    /** These work on audio and MIDI clips alike. A MIDI clip can only go onto
        an instrument track, and has no source length limit when trimmed. */

    /** Moves the clip to startSeconds (>= 0) on the given track (may be its own). */
    core::Result moveClip (ClipId, TrackId, double startSeconds);

    /** Sets the clip's start and length; the audio stays where it is in time
        (trimming the start moves the offset into the file along with it).
        The result must lie inside the source: offset >= 0, offset + length <= sourceSeconds. */
    core::Result trimClip (ClipId, double startSeconds, double lengthSeconds);

    /** Splits the clip at atSeconds into two clips; the right part gets a new id.
        atSeconds must leave at least minClipSeconds on both sides. */
    core::Result splitClip (ClipId, double atSeconds, ClipId& rightClipId);

    /** Puts a clip from snapshotClip() back on its track, with the same id,
        replacing the clip with that id if it exists (e.g. after a move or
        trim). Fails if the track no longer exists. */
    core::Result restoreClip (const EditItemSnapshot&);

    /** End of the last clip (audio or MIDI) in seconds, 0 for an empty Edit. */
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
