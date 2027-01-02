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
#include <string_view>
#include <utility>
#include <vector>

namespace aurora::engine
{

/** Identifies a clip in the Edit (Tracktion's EditItemID as a plain number). 0 = none. */
using ClipId = std::uint64_t;

/** Identifies a track in the Edit (Tracktion's EditItemID as a plain number). 0 = none. */
using TrackId = std::uint64_t;

/** Built-in sounds available on MIDI tracks. Drum Kit uses Tracktion's sampler
    with short, procedurally generated WAV files; the other presets use 4OSC. */
enum class InstrumentPreset
{
    piano,
    electricPiano,
    bass,
    pad,
    lead,
    pluck,
    drumKit,
    // The improvisation studio's own sounds, for what was recorded there.
    studioDrums,
    studioBass,
    studioPiano,
    studioStrings,
    studioVoice,
    studioViolin,
    studioLowVoice,
    studioGuitar
};
inline constexpr int numInstrumentPresets = 15;

/** Display name and stable command value for a built-in instrument preset. */
const char* instrumentPresetName (InstrumentPreset) noexcept;
std::string_view instrumentPresetId (InstrumentPreset) noexcept;
/** Whether its notes are drums, General MIDI, rather than pitches. */
bool isDrums (InstrumentPreset) noexcept;
std::optional<InstrumentPreset> parseInstrumentPreset (std::string_view);

/** One audio track, top to bottom, as the UI and tests see it. */
struct AudioTrackInfo
{
    TrackId trackId = 0;
    std::string name;                ///< UTF-8
    bool muted = false;
    bool solo = false;
    bool recordArmed = false;
    bool instrument = false;         ///< has the built-in synth: MIDI clips on it make sound (M3)
    float volumeDb = 0.0f;           ///< the track's fader (M4a)
    float pan = 0.0f;                ///< -1 (left) .. 0 (centre) .. +1 (right)
    bool bus = false;                ///< M4e: a bus: no clips, other tracks can send their sound to it
    TrackId output = 0;              ///< M4e: where the track's sound goes: 0 = master, else a bus
    std::string instrumentPreset;     ///< Empty on non-instrument tracks; otherwise the selected built-in preset
};

/** Pick the track for a new recording using the UI's established priority.
    Invalid ids and buses are ignored; if there is no explicit choice, use the
    first recordable audio track so recording does not create a needless track. */
inline TrackId chooseRecordingTargetTrack (const std::vector<AudioTrackInfo>& tracks,
                                           TrackId selectedTrack, TrackId lastRecordingTrack,
                                           TrackId selectedClipTrack) noexcept
{
    const auto available = [&tracks] (TrackId id) noexcept
    {
        for (const auto& track : tracks)
            if (track.trackId == id)
                return ! track.bus;
        return false;
    };

    for (const auto& track : tracks)
        if (track.recordArmed && ! track.bus)
            return track.trackId;
    if (available (selectedTrack))
        return selectedTrack;
    if (available (lastRecordingTrack))
        return lastRecordingTrack;
    if (available (selectedClipTrack))
        return selectedClipTrack;
    for (const auto& track : tracks)
        if (! track.bus)
            return track.trackId;
    return 0;
}

/** Current output level of a track (or the master), for meters. */
struct MeterLevel
{
    TrackId trackId = 0;             ///< 0 = master
    float leftDb = -100.0f, rightDb = -100.0f;   ///< peak since the last call; -100 = silence
};

/** Identifies an effect on a track (Tracktion's EditItemID as a plain number). 0 = none. */
using EffectId = std::uint64_t;

/** The built-in effects (M4b), Tracktion Engine's own plugins, and (M4d)
    an external VST3 plug-in. */
enum class EffectKind
{
    equaliser,    ///< 4-band EQ
    compressor,
    reverb,
    delay,
    external      ///< a VST3 plug-in (M4d), see EffectInfo::pluginId
};

/** One adjustable value of an effect. */
struct EffectParameterInfo
{
    std::string id;                  ///< stable id, e.g. "room size" (used by commands)
    std::string name;                ///< for display, e.g. "Room Size"
    float value = 0.0f, minValue = 0.0f, maxValue = 1.0f, defaultValue = 0.0f;
    std::string valueText;           ///< value as text with its unit, e.g. "-6.0 dB"
};

/** One effect in a track's insert chain, top (first) to bottom. */
struct EffectInfo
{
    EffectId effectId = 0;
    EffectKind kind = EffectKind::equaliser;
    std::string name;                ///< e.g. "Reverb", or the plug-in's name
    bool enabled = true;             ///< false = bypassed
    std::vector<EffectParameterInfo> parameters;

    // External plug-ins only (M4d):
    std::string pluginId;            ///< PluginInfo::id
    std::string manufacturer;
    /** false when the plug-in could not be loaded (not installed on this
        computer): the sound passes through unchanged, its saved settings are
        kept and come back when the project is opened where it is installed. */
    bool available = true;
};

/** Display name of an effect kind ("EQ", "Compressor", "Reverb", "Delay", "Plug-in"). */
const char* getEffectKindName (EffectKind);

/** A parameter of a track that can follow an automation curve (M4c): the
    track's volume ("volume", dB) and pan ("pan", -1..1) with effectId 0, or a
    parameter of one of its effects. */
struct AutomationParameterInfo
{
    EffectId effectId = 0;           ///< 0 = the track's own volume / pan
    std::string id;                  ///< "volume", "pan" or an EffectParameterInfo id
    std::string name;                ///< e.g. "Volume", "Reverb: Room Size"
    float minValue = 0.0f, maxValue = 1.0f, defaultValue = 0.0f;
};

/** One point of an automation curve; the value changes in a straight line
    (in the parameter's own scale) to the next point. Before the first and
    after the last point the curve holds that point's value. */
struct AutomationPoint
{
    double seconds = 0.0;
    float value = 0.0f;              ///< in the parameter's unit (dB for volume)

    /** Same value (within 0.001 units) and time (within a microsecond). */
    bool operator== (const AutomationPoint&) const;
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

/** Message-thread snapshot of the active recording waveform. */
struct RecordingWaveform
{
    double startSeconds = -1.0;
    double lengthSeconds = 0.0;
    std::vector<std::pair<float, float>> peaks;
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
    /** play() was asked for and stop() was not, yet it does not play: the sound device
        was opened anew just then, and the engine dropped it. Ask again. */
    bool wasCutOff() const;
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
    /** Not for buses: their names say where a track goes. Not empty, at most 60 characters. */
    core::Result renameTrack (TrackId, const std::string& name);
    core::Result setTrackMute (TrackId, bool muted);
    core::Result setTrackSolo (TrackId, bool solo);
    core::Result setTrackRecordArmed (TrackId, bool armed);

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

    /** Applies a built-in preset to an instrument track. For non-drum presets,
        Tracktion 4OSC parameters are changed through their automatable
        parameters so offline rendering uses the new values. */
    core::Result setInstrumentPreset (TrackId, InstrumentPreset);

    //==============================================================================
    // Buses and routing (M4e; changed by AddTrackCommand(bus) and SetTrackOutputCommand only)
    //
    // A bus is a track without clips. Other tracks (and other buses) can send
    // their sound to it instead of the master; the bus's own fader, pan,
    // effects, mute and solo then act on their sum, and the bus goes to the
    // master (or to another bus). The routing is saved with the project.

    /** Adds an empty bus named "Bus <n>" at `index` (like insertAudioTrack). */
    core::Result insertBusTrack (int index, TrackId& newTrackId);

    bool isBusTrack (TrackId) const;

    /** Where the track's sound goes: 0 = master, else a bus. */
    TrackId getTrackOutput (TrackId) const;

    /** Sends the track's sound to the master (0) or to a bus. Fails, changing
        nothing, if either does not exist, the destination is not a bus, or the
        route would make a loop (a bus into itself, directly or through others). */
    core::Result setTrackOutput (TrackId, TrackId destination);

    /** The tracks whose output is this bus, top to bottom. */
    std::vector<TrackId> getTracksRoutedTo (TrackId bus) const;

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

    /** Checks whether a saved audio or MIDI clip can be copied onto a track.
        The snapshot retains the clip's source and musical content, so this also
        works after the original clip has been cut from the Edit. */
    core::Result checkCanDuplicateClip (const EditItemSnapshot&, TrackId targetTrack) const;

    /** Creates a new clip from a snapshot at startSeconds. Audio clips keep
        referencing the same source file; MIDI clips keep their notes. */
    core::Result duplicateClip (const EditItemSnapshot&, TrackId targetTrack, double startSeconds,
                                ClipId& newClipId);

    /** End of the last clip (audio or MIDI) in seconds, 0 for an empty Edit. */
    double getContentEndSeconds() const;

    /** Renders [start, end) of the Edit offline (no audio device needed) and
        returns the peak sample magnitude of the track mix, about 0 for
        silence. The master volume is NOT applied (use exportWav() to hear the
        final mix). Blocks the calling thread; never call it from the audio thread. */
    float measureOutputPeak (double startSeconds, double endSeconds);

    /** The same for one track alone (its volume, mute and the others' solo count);
        0 when there is no such track. Stops playback, like every offline render. */
    float measureTrackPeak (TrackId, double startSeconds, double endSeconds);

    //==============================================================================
    // Track volume and pan (M4a, set by SetTrackVolumeCommand / SetTrackPanCommand only)

    static constexpr float minTrackVolumeDb = -60.0f;
    static constexpr float maxTrackVolumeDb = 6.0f;

    /** Fail, changing nothing, if there is no such track or the value is out
        of range (volume minTrackVolumeDb..maxTrackVolumeDb, pan -1..1). Saved
        with the project (part of the Edit). */
    core::Result setTrackVolumeDb (TrackId, float db);
    core::Result setTrackPan (TrackId, float pan);

    /** Peak levels of every track and the master (trackId 0, last) since the
        previous call, read from Tracktion's level meters on the message
        thread. Not a command: nothing changes. A meter is registered on its
        first call, so a new track (or the master, once playback has started)
        reads -100 dB once; the UI polls this, so that is not visible. */
    std::vector<MeterLevel> getMeterLevels();

    //==============================================================================
    // Track effects (M4b, changed by the commands in EffectCommands.h only)
    //
    // Each track has an insert chain of built-in effects that sits after the
    // synth (instrument tracks) and before the track's fader and pan, so the
    // fader controls the effected sound. Effects are saved with the project.

    static constexpr int maxEffectsPerTrack = 8;

    /** The track's effects, first to last. Empty if there is no such track. */
    std::vector<EffectInfo> getTrackEffects (TrackId) const;

    /** Adds a new effect with its default settings at `index` in the track's
        chain (-1 or past the end = last). Fails, changing nothing, if there is
        no such track or the chain is full. */
    core::Result insertEffect (TrackId, EffectKind, int index, EffectId& newEffectId);

    /** M4d: adds an external effect plug-in (a PluginInfo::id from
        EngineHost::getKnownPlugins()) at `index`. Fails, changing nothing, if
        the plug-in is unknown, an instrument, or cannot be loaded. */
    core::Result insertPluginEffect (TrackId, const std::string& pluginId, int index, EffectId& newEffectId);

    /** A known plug-in by id (see EngineHost::getKnownPlugins). */
    std::optional<PluginInfo> findKnownPlugin (const std::string& pluginId) const;

    /** M4d: opens the plug-in's own editor in a window (closed again when the
        effect is removed or the project is closed). Fails for built-in or
        unavailable effects. */
    core::Result showEffectWindow (TrackId, EffectId);
    bool isEffectWindowShowing (TrackId, EffectId) const;
    void closeEffectWindow (TrackId, EffectId);

    /** M4d: the plug-in's whole saved state (an opaque text), as the plug-in reports it now.
        Changes made in the plug-in's own window show up here. Empty if there is no such
        plug-in effect or it is not installed. Asks the plug-in, so call it at most a few
        times a second (message thread). */
    std::string getPluginState (TrackId, EffectId) const;

    /** M4d: puts back a state from getPluginState(). Used by SetPluginStateCommand. */
    core::Result setPluginState (TrackId, EffectId, const std::string& state);

    /** A copy of the effect (settings, position, track). Empty if there is no such effect. */
    EditItemSnapshot snapshotEffect (TrackId, EffectId) const;

    /** Removes one effect. Returns false if there is no such effect. */
    bool removeEffect (TrackId, EffectId);

    /** Puts an effect from snapshotEffect() back at its old position with the
        same id and settings. Fails if the track no longer exists or the effect
        is still there. */
    core::Result restoreEffect (const EditItemSnapshot&);

    /** Sets one parameter (an id from EffectParameterInfo). Fails, changing
        nothing, if the effect or parameter does not exist or the value is out
        of range. Changing the delay's "length" releases the playback graph first
        (a longer delay needs a bigger buffer, which the audio thread must not
        allocate) and resumes playback, so there is a short gap while playing. */
    core::Result setEffectParameter (TrackId, EffectId, const std::string& parameterId, float value);

    /** Bypasses (false) or re-enables an effect. */
    core::Result setEffectEnabled (TrackId, EffectId, bool enabled);

    //==============================================================================
    // Automation (M4c, changed by SetAutomationCommand only)
    //
    // A parameter with at least one point follows its curve while playing and
    // rendering; its fader or knob value is then only used when the curve is
    // cleared. Curves are saved with the project (inside the Edit) and move
    // with their track or effect (delete + undo brings them back).

    static constexpr int maxAutomationPoints = 4096;

    /** What can be automated on the track: volume, pan, then every effect parameter. */
    std::vector<AutomationParameterInfo> getAutomatableParameters (TrackId) const;

    /** The curve's points in time order. Empty if none (or no such parameter). */
    std::vector<AutomationPoint> getAutomation (TrackId, EffectId, const std::string& parameterId) const;

    /** Replaces the whole curve (empty = no automation). Fails, changing
        nothing, if the parameter does not exist, a time is negative or the
        times are not in order, a value is out of range, or there are more
        than maxAutomationPoints points. */
    core::Result setAutomation (TrackId, EffectId, const std::string& parameterId, const std::vector<AutomationPoint>&);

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
    // startRecording() routes the input to targetTrack, or creates a temporary
    // track when targetTrack is 0, then starts the transport in record mode
    // (existing tracks play along). stopRecording() collects the takes and removes
    // temporary recording clips/track so the caller can add the takes through commands. The caller then adds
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
    core::Result startRecording (int inputIndex, TrackId targetTrack = 0);

    bool isRecording() const;

    /** Where on the timeline the running recording started; -1 when not recording. */
    double getRecordingStartSeconds() const;

    /** Returns a bounded peak snapshot of the active take; empty until the
        Tracktion recording thumbnail receives audio. Message thread only. */
    RecordingWaveform getRecordingWaveform (int numPoints = 256) const;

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
