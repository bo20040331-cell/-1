// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <map>

#include "ClipAnalyser.h"
#include "MainComponent.h"

#include "aurora/agent/Agent.h"
#include "aurora/agent/CloudModel.h"
#include "aurora/agent/McpServer.h"
#include "aurora/agent/LocalModelStore.h"
#include "aurora/agent/CloudUsageLedger.h"
#include "aurora/agent/McpSocketServer.h"
#include "aurora/agent/ToolRegistry.h"
#include "aurora/analysis/ClipAnalysisStore.h"

#include "aurora/engine/EditSession.h"
#include "aurora/engine/MidiCommands.h"
#include "aurora/project/Autosave.h"
#include "aurora/project/ProjectDocument.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace aurora::desktop
{

/** Application behaviour: menus, keyboard shortcuts, file handling,
    transport state and workspace switching.

    Every project change goes through ProjectDocument / CommandBus; this
    class only turns user intent into commands and refreshes the views.
    Playback goes to the EditSession (Tracktion transport); the position
    display is refreshed by a message-thread timer, never from the audio thread. */
class AppController final : public juce::ApplicationCommandTarget,
                            public juce::MenuBarModel,
                            private juce::Timer,
                            private juce::ChangeListener,
                            private agent::ApprovalHandler
{
public:
    enum CommandIDs : juce::CommandID
    {
        newProject = 0x2001,
        openProject,
        saveProject,
        saveProjectAs,
        undo,
        redo,
        playStop,
        showArrange,
        showCompose,
        showMix,
        showAIStudio,
        importAudio,
        audioSettings,
        goToStart,
        exportWav,
        recordToggle,
        addTrackCommand,
        zoomIn,
        zoomOut,
        zoomToFit,
        splitAtPlayheadCommand,
        deleteClipCommand,
        addInstrumentTrackCommand,
        quantizeNotesCommand,
        copyNotesCommand,
        cutNotesCommand,
        pasteNotesCommand,
        selectAllNotesCommand,
        copySelectionCommand,
        cutSelectionCommand,
        pasteClipboardCommand,
        duplicateSelectionCommand,
        clearSelectionCommand,
        importMidiCommand,
        exportMidiCommand,
        analyseClipsCommand,
        toggleMetronomeCommand,
        toggleCycleCommand
    };

    /** Menu item ids of Transport > Recording Input (not commands: they only pick a device). */
    static constexpr int recordingInputMenuBase = 0x3000;
    /** Menu item ids of Transport > MIDI Keyboard: base = Off, base + 1 + i = input i. */
    static constexpr int midiInputMenuBase = 0x3100;

    /** autosave may be nullptr (autosave off, e.g. a second AURORA window). */
    AppController (project::ProjectDocument&, engine::EditSession&, MainComponent&, project::Autosave* autosave);
    ~AppController() override;

    juce::ApplicationCommandManager& getCommandManager() noexcept { return commandManager; }

    /** Called with the new window title whenever it changes. */
    std::function<void (const juce::String&)> onTitleChanged;

    /** If there are unsaved changes, asks whether to save them first.
        Calls `proceed` only if the user did not cancel (and saving worked). */
    void confirmDiscardChanges (std::function<void()> proceed);

    /** First finishes a fader drag or a recording (the take is kept as an undo
        step), then tells whether confirmDiscardChanges() would ask. */
    bool needsDiscardConfirmation();

    bool isPlaying() const;

    /** Set by the smoke test so that no message box appears (errors still go to the status bar). */
    bool suppressDialogs = false;

    /** Imports an audio file as a clip on a new track through ImportAudioClipCommand
        (undoable). Used by File > Import Audio and by the smoke test. */
    core::Result importAudioFile (const juce::File&);

    /** M4a: a track's fader and pan, each through its command (undoable). Inside
        a fader drag (beginFaderDrag) the whole drag is one undo step. */
    core::Result setTrackVolume (engine::TrackId, float db);
    core::Result setTrackPan (engine::TrackId, float pan);
    /** M4b: track effects, each through its command (undoable). A knob drag
        (beginFaderDrag) is one undo step. */
    core::Result addEffect (engine::TrackId, engine::EffectKind);

    /** M4d: an external VST3 effect (PluginInfo::id), through AddEffectCommand. */
    core::Result addPluginEffect (engine::TrackId, const juce::String& pluginId);

    /** M4e: buses and routing, through their commands (undoable). */
    core::Result addBus();
    core::Result setTrackOutput (engine::TrackId, engine::TrackId destination);
    core::Result openPluginWindow (engine::TrackId, engine::EffectId);

    /** M4d: looks for VST3 plug-ins in the standard folders on a background
        thread (in a separate process, so a crashing plug-in cannot take AURORA
        down); the result appears in the status bar and the "+ FX" menu. */
    void startPluginScan();
    bool isScanningPlugins() const noexcept   { return pluginScan != nullptr; }
    /** The same, blocking, in the given folders (smoke test). */
    engine::PluginScanResult scanPluginsNow (const std::vector<juce::File>& folders);

    /** M4c: the automation editor below Arrange. setAutomation replaces the
        curve of a parameter ("<effectId>:<parameterId>") through one
        SetAutomationCommand (undoable). */
    void showAutomation (engine::TrackId);
    void closeAutomation();
    void chooseAutomationParameter (const juce::String& key);
    core::Result setAutomation (engine::TrackId, const juce::String& key, const std::vector<AutomationContent::Point>&,
                                const juce::String& description = "Edit Automation");
    core::Result removeEffect (engine::TrackId, engine::EffectId);
    core::Result setEffectEnabled (engine::TrackId, engine::EffectId, bool enabled);
    core::Result setEffectParameter (engine::TrackId, engine::EffectId, const std::string& parameterId, float value);

    /** Opens the CommandBus transaction of a fader or knob drag; ended by
        endMasterVolumeDrag() (any fader), also before any other action. */
    void beginFaderDrag (const std::string& description);

    /** Sets the master volume through SetMasterVolumeCommand (undoable).
        Used by the fader (outside a drag) and by the smoke test. */
    core::Result setMasterVolume (float db);

    /** Renders the project into a WAV file (File > Export WAV), at the audio
        device's sample rate (48 kHz if none), 24 bit. Stops playback. */
    core::Result exportWavFile (const juce::File&);

    /** Application preference; never enters the project undo history. */
    core::Result setMetronomeSettings (const engine::MetronomeSettings&);
    void toggleMetronome();
    void toggleCycle();
    /** Ruler drag result; quarter-note beat range is one SetLoopRangeCommand. */
    core::Result setLoopRangeFromRuler (double startBeat, double endBeat);

    /** Track changes from the Arrange timeline, each through its command
        (undoable). Refused while recording (the recording adds a track itself). */
    core::Result addTrack();
    core::Result deleteTrack (engine::TrackId);
    core::Result setTrackMute (engine::TrackId, bool muted);
    core::Result setTrackSolo (engine::TrackId, bool solo);
    core::Result setInstrument (engine::TrackId, engine::InstrumentPreset);

    /** MIDI (M3a), each one undo step through its command. */
    core::Result addInstrumentTrack();
    /** A one-bar MIDI clip on an instrument track, starting at `seconds`; it becomes the clip the piano roll shows. */
    core::Result createMidiClip (engine::TrackId, double seconds);
    /** Shows the MIDI clip in the piano roll (Compose workspace). */
    void openMidiClip (engine::ClipId);
    engine::ClipId getOpenMidiClip() const noexcept   { return openMidiClipId; }
    core::Result addNote (engine::ClipId, const PianoRollNote&);
    core::Result changeNotes (engine::ClipId, const std::vector<PianoRollNote>& from, const std::vector<PianoRollNote>& to);
    core::Result deleteNotes (engine::ClipId, const std::vector<PianoRollNote>&);
    /** Delete key in the Compose workspace. */
    core::Result deleteSelectedNotes();
    /** Quantize (M3b): the given notes, or every note of the clip if empty, to the grid.
        M3e: with strength and lengths (the piano roll's options). */
    core::Result quantizeNotes (engine::ClipId, const std::vector<PianoRollNote>&, double gridBeats,
                                engine::QuantizeOptions options = {});

    /** Copy, cut and paste of notes in the piano roll (M3e). Copy changes
        nothing; cut deletes the selected notes and paste adds the copied ones,
        one undo step each. Paste puts the earliest copied note at the
        playback position (down to the grid) if that is inside the open clip,
        otherwise right after the copied notes (same clip) or at the clip's
        start; the pasted notes become the selection. */
    core::Result copySelectedNotes();
    core::Result cutSelectedNotes();
    core::Result pasteNotes();
    const engine::NoteClipboard& getNoteClipboard() const noexcept   { return noteClipboard; }
    /** M3c: each track of a MIDI file becomes an instrument track with one MIDI
        clip from `startSeconds` (rounded down to a bar), as long as its notes
        rounded up to whole bars. One undo step ("Import MIDI"). */
    core::Result importMidiFile (const juce::File&, double startSeconds = 0.0);
    /** Writes the project's MIDI notes to a .mid file (File > Export MIDI). */
    core::Result exportMidiFile (const juce::File&);

    /** Plays a note of the open clip's track while the mouse holds it (not a command). */
    void previewNote (int pitch, int velocity);
    void stopNotePreview();

    /** Clip changes from the Arrange timeline (M2b), each one undo step. */
    core::Result moveClip (engine::ClipId, engine::TrackId, double startSeconds);
    core::Result trimClip (engine::ClipId, double startSeconds, double lengthSeconds);
    /** Splits the selected clip at the playback position; if it is not under
        the position (or nothing is selected), every clip under it. */
    core::Result splitAtPlayhead();
    core::Result deleteSelectedClip();
    /** Dropped files: onto a track one after another from startSeconds, or
        (trackId 0) each on a new track at startSeconds. One undo step. */
    core::Result importFiles (const juce::StringArray& paths, engine::TrackId, double startSeconds);

    /** AI assistant (M6b, AI Studio). previewAiRequest parses the sentence with the
        offline rule-based parser and checks it (nothing changes); applyAiChange runs
        the shown preview as one undo step "AI: ..."; undoAiChange undoes it while it
        is still the last step. Results and errors also go to the assistant panel. */
    core::Result previewAiRequest (const juce::String& request);
    core::Result applyAiChange();
    void cancelAiChange();
    core::Result undoAiChange();

    /** M6c: lets MCP clients (through aurora-mcp) reach this AURORA. Their changes
        appear in the assistant panel and wait for Apply. `remember` stores the
        choice for the next start. The connection file is
        McpSocketServer::connectionFile() unless mcpConnectionFile is set first. */
    core::Result setMcpEnabled (bool enabled, bool remember);
    bool isMcpEnabled() const;
    /** Turns MCP on at start-up if the user left it on (not called by the smoke test). */
    void restoreAssistantSettings();
    juce::File mcpConnectionFile;
    /** The JSON to paste into an MCP client's configuration (the aurora-mcp path). */
    juce::String getMcpClientSetup() const;
    /** M6d: when the built-in rules do not understand a request and the local
        model is installed, previewAiRequest asks the model on a background thread
        and the preview appears when it answers (Cancel stops it). */
    bool isLocalModelAvailable() const;
    void downloadOrCancelLocalModel();

    /** M6e: the cloud tier, after the rules and the local model. `newApiKey`
        empty keeps the stored key. Saved to Assistant.settings only after
        restoreAssistantSettings (the smoke test never writes the user's settings). */
    /** `model` empty = keep the current one; an unknown name is ignored. */
    void setCloudSettings (bool enabled, const juce::String& newApiKey, int monthlyRequestLimit, const juce::String& model = {});
    const agent::cloud::CloudSettings& getCloudSettings() const noexcept   { return cloudSettings; }
    agent::cloud::CloudUsage getCloudUsage() const    { return cloudUsage->read (agent::cloud::currentMonth()); }
    /** Where cloud requests go (the smoke test points it at a local fake). */
    std::string cloudUrl = agent::cloud::anthropicMessagesUrl;

    /** The MCP server, for the smoke test. */
    agent::McpServer& getMcpServer() noexcept   { return *mcpServer; }

    /** Starts recording from the chosen input, or stops it and adds what was
        recorded as clips on new tracks (one undo step, "Record"). */
    core::Result toggleRecording();
    bool isRecording() const;

    /** MIDI keyboard (M3f): the input played live ("" = off). By default
        Tracktion's "All MIDI Ins", so any connected keyboard plays. What it
        plays sounds on the instrument track of the clip open in the piano
        roll, or else on the first instrument track (updateLiveMidiTrack). */
    core::Result setMidiKeyboardInput (const std::string& inputId);
    std::string getMidiKeyboardInput() const     { return session.getLiveMidiInput(); }
    /** Tempo changes (M3g), each one undo step through SetTempoChangesCommand.
        `beat` as in project::TempoChange; the start tempo is the transport
        bar's BPM. Refused while recording. */
    core::Result addTempoChange (double beat, double bpm);
    core::Result changeTempoChange (int index, double bpm);
    core::Result deleteTempoChange (int index);

    //==============================================================================
    // M5b: tempo / key analysis of audio clips (runs on a background thread).

    /** Starts analysing the clip (AI Studio's Analyse button). False if it is
        not an audio clip or is already being analysed for its current audio. */
    bool analyseClip (engine::ClipId);

    /** Analyses every audio clip not analysed yet for its current audio. Returns how many started. */
    int analyseAllClips();

    /** Edit > Analyse Tempo & Key: the clip selected in Arrange, or all clips;
        shows AI Studio. */
    void analyseSelectedOrAllClips();

    /** The clip's result for the audio it plays now (notAnalysed after a trim). */
    analysis::ClipAnalysis getClipAnalysis (engine::ClipId) const;

    /** Sets the project tempo through SetTempoCommand (one undo step). */
    core::Result useAnalysedTempo (double bpm);

    /** Stores finished analyses and refreshes AI Studio (the timer calls it;
        the smoke test calls it while waiting). Returns how many arrived. */
    int deliverAnalysisResults();
    bool isAnalysing() const;

    /** Index into EditSession::getAudioInputs(); the first input by default. */
    void setRecordingInput (int index);
    int getRecordingInput() const noexcept       { return recordingInput; }

    /** New project without asking about unsaved changes (File > New asks first). */
    void startNewProject();

    /** Opens a project folder without asking about unsaved changes (File > Open asks
        first). On success playback stops and the Edit is emptied. */
    core::Result openProjectFolder (const juce::File&);

    /** What the 30 Hz timer does: stop at the end of the content, refresh
        Play/Stop and the position. Public so the smoke test can run it directly. */
    void updateTransport();

    //==============================================================================
    // Autosave and recovery

    /** How often unsaved work is written to the autosave slot. */
    static constexpr int autosaveIntervalSeconds = 60;

    /** If the autosave slot holds work from a session that did not end normally,
        asks whether to restore it (yes: open it as unsaved work, no: delete it). */
    void offerRecovery();

    /** Restores the autosave without asking (offerRecovery's "yes"; smoke test). */
    core::Result recoverAutosave();

    /** Writes the autosave now if there are unsaved changes not yet written;
        deletes it when everything is saved. The timer calls this every
        autosaveIntervalSeconds. */
    void autosaveIfNeeded();

    /** Deletes the autosave (normal quit). */
    void discardAutosave();

    juce::String getWindowTitle() const;

    //==============================================================================
    /** Unhandled commands (e.g. Quit) go to the JUCEApplication. */
    juce::ApplicationCommandTarget* getNextCommandTarget() override { return juce::JUCEApplication::getInstance(); }
    void getAllCommands (juce::Array<juce::CommandID>&) override;
    void getCommandInfo (juce::CommandID, juce::ApplicationCommandInfo&) override;
    bool perform (const InvocationInfo&) override;

    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex (int, const juce::String&) override;
    void menuItemSelected (int menuItemID, int) override;

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    void refreshViews();
    void refreshAnalysisPanel();
    void refreshPosition();
    void afterProjectReplaced();
    void importAudioWithChooser();
    void openAudioSettings();
    void setTempoFromText (const juce::String&);
    core::Result setTempoChanges (std::vector<project::TempoChange>, const juce::String& description);
    /** Asks for a tempo (async); calls `done` with it unless cancelled or invalid. */
    void askForTempo (const juce::String& title, double initialBpm, std::function<void (double)> done);
    void togglePlayStop();
    void persistMetronomeSettings (const engine::MetronomeSettings&);
    void exportWavWithChooser();
    void importMidiWithChooser();
    void exportMidiWithChooser();
    void beginMasterVolumeDrag();
    void endMasterVolumeDrag();
    core::Result moveClips (std::vector<ClipMoveRequest>);
    core::Result copySelection();
    core::Result cutSelection();
    core::Result pasteClipboard();
    core::Result duplicateSelection();
    void clearSelection();
    core::Result transactClipCommands (const std::string& description, std::vector<std::unique_ptr<commands::Command>>,
                                       const juce::String& successMessage);

    /** Commits a fader drag that is still open, so that save, undo, quit and
        every other action see it as one finished undo step. Called first by
        perform(), confirmDiscardChanges() and the project/autosave actions.
        A running recording is stopped and its takes are added (one undo step). */
    void finishPendingEdit();

    /** M4d: settings changed in an open plug-in window become one undoable
        SetPluginStateCommand (so the project shows unsaved changes). Checked
        about once a second and before every other change, undo, save or close. */
    void capturePluginWindowEdits();
    core::Result executeTrackCommand (std::unique_ptr<commands::Command>, const juce::String& successMessage);
    TimelineContent makeTimelineContent() const;
    core::Result finishRecording();
    void updateRecordingFolder();
    void updateLiveMidiTrack();

    void createNewProject();
    void openProjectWithChooser();
    void saveProjectThen (std::function<void()> afterSave);
    void saveProjectAsThen (std::function<void()> afterSave);
    void reportResult (const core::Result&, const juce::String& successMessage);

    project::ProjectDocument& document;
    engine::EditSession& session;
    MainComponent& view;
    juce::ApplicationCommandManager commandManager;
    std::unique_ptr<juce::FileChooser> fileChooser;
    bool shownAsPlaying = false;
    bool shownAsRecording = false;
    int recordingInput = 0;
    bool masterDragOpen = false;    ///< a fader drag's CommandBus transaction is open
    engine::ClipId openMidiClipId = 0;   ///< the clip the piano roll shows
    engine::NoteClipboard noteClipboard;  ///< copied notes (M3e); kept while the app runs
    engine::TrackId automationTrackId = 0;   ///< the track the automation editor shows (0 = closed)
    juce::String automationKey = "0:volume"; ///< its parameter, "<effectId>:<parameterId>"

    struct ClipboardClip
    {
        engine::EditItemSnapshot snapshot;
        engine::TrackId trackId = 0;
        double startSeconds = 0.0, lengthSeconds = 0.0;
    };
    enum class EditClipboardKind { empty, clips, notes };
    EditClipboardKind editClipboardKind = EditClipboardKind::empty;
    std::vector<ClipboardClip> clipClipboard;
    PianoRollContent makePianoRollContent() const;
    MixContent makeMixContent() const;

    class PluginScanThread;
    std::unique_ptr<PluginScanThread> pluginScan;
    class Mp3DecodeThread;
    std::unique_ptr<Mp3DecodeThread> mp3DecodeThread;
    juce::uint64 projectGeneration = 0;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    void finishPluginScan (const engine::PluginScanResult&);
    core::Result importFilesNow (const juce::StringArray&, engine::TrackId, double startSeconds,
                                 const juce::String& successMessage = {});
    AutomationContent makeAutomationContent();
    void updateMeters();

    /** M5b. The analyser is declared after the store: it is destroyed (and its thread joined) first. */
    analysis::ClipAnalysisStore analysisStore;
    std::unique_ptr<ClipAnalyser> analyser;
    std::optional<analysis::AudioSourceRange> getClipSourceRange (engine::ClipId) const;

    agent::ToolRegistry aiTools;
    std::unique_ptr<agent::Agent> aiAgent;
    agent::PendingChange aiPending;   ///< the preview the assistant panel shows
    /** Set while aiPending came from an MCP client: answers it once. */
    std::function<void (const agent::ExecutionReport&)> mcpAnswer;
    std::uint64_t mcpTicket = 0;   ///< the MCP request mcpAnswer answers
    std::unique_ptr<agent::McpServer> mcpServer;
    std::unique_ptr<agent::McpSocketServer> mcpSocket;   // after mcpServer: destroyed first
    void refreshAssistant();
    void refreshLocalModelState();
    void askLocalModel (const juce::String& request);
    core::Result askCloudModel (const juce::String& request, const juce::String& why);
    void refreshCloudState();
    void saveCloudSettings();
    agent::cloud::CloudSettings cloudSettings;
    std::unique_ptr<agent::cloud::CloudUsageLedger> cloudUsage = std::make_unique<agent::cloud::CloudUsageLedger>();   ///< in memory until restoreAssistantSettings
    bool cloudSettingsPersist = false;
    bool metronomeSettingsPersist = false;
    void stopThinking();
    std::shared_ptr<bool> aliveToken = std::make_shared<bool> (true);   ///< background results check it
    int aiRequestSerial = 0;                     ///< a model answer for an older request is ignored
    std::shared_ptr<std::atomic<bool>> aiThinkingCancel;
    std::shared_ptr<void> localPlanner;           ///< agent::LocalLlmPlanner, loaded on first use (worker thread only)
    std::atomic<bool> localPlannerLoaded { false };   ///< what the message thread may read about localPlanner
    std::unique_ptr<agent::LocalModelDownload> modelDownload;
    juce::String modelDownloadStatus;
    juce::ThreadPool aiWorker { juce::ThreadPoolOptions{}.withThreadName ("AURORA AI").withNumberOfThreads (1) };
    void showAiPreview (const juce::String& from);
    /** Tells a waiting MCP client that its change was not applied, and why. */
    void declineMcpRequest (const std::string& reason);
    void refreshMcpState();
    void requestApproval (std::uint64_t ticket, agent::PendingChange, const std::string& clientName,
                          std::function<void (const agent::ExecutionReport&)> done) override;
    void withdrawApproval (std::uint64_t ticket, const std::string& reason) override;

    project::Autosave* autosave = nullptr;
    bool autosaveWritten = false;   ///< this session wrote (or recovered) the slot
    commands::CommandBus::HistoryPosition autosavedPosition = 0;
    juce::uint32 lastAutosaveCheckMs = 0;

    /** M4d: plug-ins whose window is (or just was) open, with their state at the last check. */
    std::map<std::pair<engine::TrackId, engine::EffectId>, std::string> pluginWindowStates;
    commands::CommandBus::HistoryPosition pluginWindowCheckPosition = 0;
    juce::uint32 lastPluginWindowCheckMs = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AppController)
};

/** juce::File <-> std::filesystem::path, keeping non-ASCII names intact. */
std::filesystem::path toPath (const juce::File&);
juce::File toFile (const std::filesystem::path&);

/** Seconds as "m:ss.mmm", e.g. 72.5 -> "1:12.500". Negative values show as 0. */
juce::String formatPosition (double seconds);

} // namespace aurora::desktop
