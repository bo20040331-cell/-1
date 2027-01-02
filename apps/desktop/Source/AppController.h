// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <map>

#include "ClipAnalyser.h"
#include "MainComponent.h"
#include "PlanetList.h"
#if AURORA_HAND_VISION
 #include "HandCamera.h"
#endif

#include "aurora/notebook/Notebook.h"
#include "aurora/theory/SongChords.h"
#include "aurora/agent/Agent.h"
#include "aurora/agent/OperationLog.h"
#include "aurora/agent/PartWork.h"
#include "aurora/agent/CloudModel.h"
#include "aurora/agent/McpServer.h"
#include "aurora/agent/LocalModelStore.h"
#include "aurora/agent/CloudUsageLedger.h"
#include "aurora/agent/McpSocketServer.h"
#include "aurora/agent/ToolRegistry.h"
#include "aurora/analysis/ClipAnalysisStore.h"
#include "aurora/body/BodyServer.h"
#include "BandCaller.h"
#include "BrainCaller.h"
#include "VoiceChat.h"

#include "aurora/engine/EditSession.h"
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
        selectAllNotesCommand,
        copySelectionCommand,
        cutSelectionCommand,
        pasteClipboardCommand,
        duplicateSelectionCommand,
        clearSelectionCommand,
        importMidiCommand,
        exportMidiCommand,
        analyseClipsCommand,
        showHome,
        handControl,
        lightInstrument,
        letAiAct
    };

    /** Menu item ids of Transport > Recording Input (not commands: they only pick a device). */
    static constexpr int recordingInputMenuBase = 0x3000;
    /** View menu: fetch the helper that understands free wording, or stop fetching it. */
    static constexpr int helperMenuId = 0x3200;
    /** View menu: whether "look it up" may go online. */
    static constexpr int webLookupMenuId = 0x3201;
    static constexpr int notebookMenuId = 0x3210;
    static constexpr int askHelperMenuId = 0x3211;
    static constexpr int operationsMenuId = 0x3212;
    /** View menu: whether Aurora talks with her new brain (BrainTalk.h) or as before. */
    static constexpr int newBrainMenuId = 0x3202;
    /** View menu: whether another AI answers for Aurora until her own brain is ready. */
    static constexpr int standInMenuId = 0x3203;

    /** autosave may be nullptr (autosave off, e.g. a second AURORA window). */
    AppController (project::ProjectDocument&, engine::EditSession&, MainComponent&, project::Autosave* autosave,
                   bool playtestAutoApprove = false);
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

    /** Back to the start screen; the project stays open. Playback pauses, and a
        recording has to be stopped first. */
    void goHome();

    /** What was played in the improvisation studio becomes tracks, one for the user
        and one for every player, in one undo step; then Arrange is shown. In an
        empty project it brings its tempo along; otherwise it goes after what is
        there and sounds as fast as it was played. */
    core::Result keepTake (const jam::Take&);

    /** Turns the camera and the hand on or off. Off at every start. */
    void setHandControl (bool);

    /** Shows which AIs are connected (the planets in AI Studio and on the start screen). */
    void refreshAgents();
    /** The user wants the players that come with AURORA connected, now. */
    void connectBand();
    /** Makes a new, empty planet and opens it; returns its id. */
    juce::String createPlanet();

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
    /** Looks for the computer's VST3 plug-ins in the background. unasked: it only speaks up when it found something new. */
    void startPluginScan (bool unasked = false);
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
    /** Quantize (M3b): the given notes, or every note of the clip if empty, to the grid. */
    core::Result quantizeNotes (engine::ClipId, const std::vector<PianoRollNote>&, double gridBeats);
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

    /** From now on everything an AI or AURORA's own rules do in the project is written
        into this file, a line each, for good (agent::OperationLog). Never leaves the computer. */
    void keepOperations (const juce::File&);

    /** M6c: lets MCP clients (through aurora-mcp) reach this AURORA. Their changes
        appear in the assistant panel and wait for Apply. `remember` stores the
        choice for the next start. The connection file is
        McpSocketServer::connectionFile() unless mcpConnectionFile is set first. */
    core::Result setMcpEnabled (bool enabled, bool remember);
    bool isMcpEnabled() const;
    /** Lets AI apps change the project, play and stop without asking each time
        (agent::mayRunUnasked); every change stays one undo step. Off until the
        user switches it on. `remember` stores the choice. */
    void setAiActsUnasked (bool, bool remember);
    bool doesAiActUnasked() const noexcept { return aiActsUnasked; }
    /** Where what the user wants changed in AURORA is written down, one line each. */
    juce::File feedbackFile;
    /** Turns MCP on at start-up if the user left it on (not called by the smoke test). */
    void restoreAssistantSettings();
    juce::File mcpConnectionFile;
    /** The JSON to paste into an MCP client's configuration (the aurora-mcp path). */
    juce::String getMcpClientSetup() const;
    /** M6d: when the built-in rules do not understand a request and the local
        model is installed, previewAiRequest asks the model on a background thread
        and the preview appears when it answers (Cancel stops it). */
    bool isLocalModelAvailable() const;
    /** The smoke test switches this off, so that its result does not depend on
        whether this computer has the model. */
    bool localModelAllowed = true;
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

    /** Whether the assistant may look something up on Wikipedia when the user asks
        (docs/AI_AGENT.md). Kept in the user's settings. */
    void setWebLookupAllowed (bool);
    void setHelperAllowed (bool);
    bool isWebLookupAllowed() const noexcept    { return webLookupAllowed; }
    /** Replaces Wikipedia's address (the smoke test never goes online). */
    std::string webLookupSite;

    /** Lets the user call the players of their list into the studio, and starts
        those that come with AURORA a little later (not called by the smoke test). */
    void enableBand (const juce::File& list);
    /** Aurora's talking brain, a program of the user's (BrainTalk.h). It is started
        when the conversation opens. Switched off, all is as it was without it. */
    void enableBrain (const juce::File& setupFile);
    void setNewBrain (bool on);
    /** Another brain program that answers instead (aurora-gpt.json), for as long as the
        user wants. The two never see each other's conversations. */
    void enableStandIn (const juce::File& setupFile);
    void setStandIn (bool on);
    bool isStandingIn() const noexcept         { return standInOn && standIn.isThere(); }
    /** Talking instead of typing (VoiceChat). */
    void enableVoice (const juce::File& setupFile);
    VoiceChat& getVoiceChat() noexcept         { return voiceChat; }
    /** Opens the conversation with one planet; an empty id is Aurora. Each planet has a conversation of its own. */
    void talkTo (const juce::String& planetId, bool byVoice);
    const juce::String& getTalkingTo() const noexcept { return talkingTo; }
    bool isNewBrainOn() const noexcept          { return newBrainOn; }
    /** What the brain answered to `request`: talk, a preview, or one of a few buttons. */
    core::Result hearBrain (const std::string& answerLine, const juce::String& request);

    /** The MCP server, for the smoke test. */
    agent::McpServer& getMcpServer() noexcept   { return *mcpServer; }

    /** Opens the local connection a brain uses (docs/BODY_LINK.md). The default file is
        in the user's settings folder; the smoke test passes its own. */
    core::Result startBodyLink (const juce::File& connectionFile = {});
    /** Recent projects and orb preferences; from then on they are saved too. */
    void restoreHomeSettings();
    bool isBodyServerListening() const noexcept { return bodyServer != nullptr && bodyServer->isRunning(); }
    /** The drummer that follows a brain ("跟着我打鼓"). Off until the user asks. */
    void setDrummerEnabled (bool);
    /** False, with a notice, when no external brain is connected. */
    bool setDrummerSource (bool external);
    double getDrummerBpm() const noexcept;
    bool isDrummerEnabled() const noexcept;
    bool isBodyClientConnected() const noexcept { return bodyServer != nullptr && bodyServer->isConnected(); }

    /** Starts recording from the chosen input, or stops it and adds the take
        at the captured playhead on the selected/last recording track (one
        undo step, "Record"). */
    core::Result toggleRecording();
    bool isRecording() const;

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
    /** For the sound check's report. */
    juce::String getStatusLine() const;
    static juce::String getCommit();

    /** Opens a project folder without asking about unsaved changes (File > Open asks
        first). On success playback stops and the Edit is emptied. */
    core::Result openProjectFolder (const juce::File&);

    /** What the 30 Hz timer does: stop at the end of the content, refresh
        Play/Stop and the position. Public so the smoke test can run it directly. */
    void updateTransport();
    void watchSoundDevice();

    //==============================================================================
    // Autosave and recovery

    /** How often unsaved work is written to the autosave slot. */
    static constexpr int autosaveIntervalSeconds = 60;

    /** If the autosave slot holds work from a session that did not end normally,
        asks whether to restore it (yes: open it as unsaved work, no: delete it). */
    void offerRecovery();
    /** From asking until the answer, the saved work is neither overwritten nor deleted. */
    void setRecoveryAsked (bool asked) noexcept     { recoveryAsked = asked; }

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
    void togglePlayPause();
    void stopTransport();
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
    engine::TrackId recordingTargetTrack = 0;
    double recordingStartSeconds = 0.0;
    double transportStartSeconds = 0.0;
    bool recordingPaused = false;
    bool masterDragOpen = false;    ///< a fader drag's CommandBus transaction is open
    engine::ClipId openMidiClipId = 0;   ///< the clip the piano roll shows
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
    std::vector<PianoRollNote> noteClipboard;
    double noteClipboardFirstBeat = 0.0;
    PianoRollContent makePianoRollContent() const;
    MixContent makeMixContent() const;

    class PluginScanThread;
    std::unique_ptr<PluginScanThread> pluginScan;
    bool pluginScanUnasked = false, pluginsLookedFor = false;
    juce::StringArray guestNames;                     ///< AI players that answered in the studio; Phrase::guest counts them from 1
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);   ///< for callbacks from the scan thread
    void finishPluginScan (const engine::PluginScanResult&);
    AutomationContent makeAutomationContent();
    void updateMeters();

    /** M5b. The analyser is declared after the store: it is destroyed (and its thread joined) first. */
    analysis::ClipAnalysisStore analysisStore;
    std::unique_ptr<ClipAnalyser> analyser;
    std::optional<analysis::AudioSourceRange> getClipSourceRange (engine::ClipId) const;

    agent::ToolRegistry aiTools;
    std::unique_ptr<agent::Agent> aiAgent;
    agent::PendingChange aiPending;   ///< the preview the assistant panel shows
    /** The goal behind the preview, when Aurora writes the part herself (PartWork.h),
        with the plan it belongs to: any other preview is not her own work. */
    std::optional<agent::parts::Goal> aiGoal;
    agent::Json aiGoalPlan;
    /** Set while aiPending came from an MCP client: answers it once. */
    std::function<void (const agent::ExecutionReport&)> mcpAnswer;
    std::uint64_t mcpTicket = 0;   ///< the MCP request mcpAnswer answers
    std::unique_ptr<agent::McpServer> mcpServer;
    std::unique_ptr<agent::McpSocketServer> mcpSocket;   // after mcpServer: destroyed first
    void refreshAssistant();
    void askLocalModel (const juce::String& request);
    BrainCaller brain, standIn { "GPT", "aurora-gpt.json" };
    BrainCaller& answering() noexcept             { return isStandingIn() ? standIn : brain; }
    std::map<juce::String, agent::brain::Talk> talks;   ///< by planet
    juce::String talkingTo;                       ///< a planet's id; empty: Aurora
    agent::brain::Talk& brainTalk()               { return talks[talkingTo]; }
    juce::String getTalkingName() const;
    void showWhoAnswers();
    bool standInOn = true;
    voice::SampleRing voiceOut;
    VoiceChat voiceChat { voiceOut };
    bool answerIsOpen = false;                    ///< the last words or press have not been answered on the screen yet
    bool standInAnswered = false;                 ///< not one of AURORA's own written lines: the conversation says so
    juce::String aloud;                           ///< what to read, where it is not what the screen says
    bool tellTheRoom (const juce::String& text);
    bool conduct (const juce::String& text);
    juce::String describeBand() const;
    std::pair<juce::StringArray, juce::StringArray> getAiPlayers() const;
    void updateJam();
    agent::Json notesFor (const juce::String& request) const;
    void takeNote (const agent::brain::Reply&, const char* by);
    void storeNotes();
    void showNotebook();
    void setNotebookOn (bool);
    static std::string keyName (jam::Key);
    notebook::Notebook learned;   ///< what was looked up and is worth keeping; only on this computer
    juce::File notebookFile;
    bool notebookOn = true;
    mutable std::vector<theory::SongChord> projectChords;   ///< as the timeline shows them
    juce::String saidEarly;                        ///< the first sentence of an answer that is still being written
    juce::String whoIsSilent;                      ///< the last line about those who cannot answer
    void passOnAnswer();                          ///< once it is there: into the studio's conversation, and aloud
    bool playAfterApply = false;                  ///< the brain wants the user to hear the change
    double playFromBeat = 0.0;
    bool newBrainOn = true;
    bool brainIsWaking = false;
    juce::uint32 brainFailedMs = 0;   ///< 0: it did not; else it is left alone for a while
    void wakeBrain();   ///< starts it if it sleeps, and says so in the conversation
    bool canBrainTalk() const;
    /** @param lookItUp GPT is asked before Aurora says anything herself */
    void askBrain (const juce::String& request, bool lookItUp = false);
    /** One question of the user on its way through Aurora's own brain, and what GPT told her about it. */
    struct Errand
    {
        juce::String request;
        std::string line, firstAnswer;
        int port = 0, serial = 0;
        std::vector<agent::brain::Helped> helped;
        std::shared_ptr<std::atomic<bool>> cancel;
    };
    void sendToBrain (Errand);

    // What she can hear of what was played, and the record of what was done.
    agent::OperationLog operations;
    juce::File operationsFile;
    commands::CommandBus::ListenerId historyListener = 0;
    agent::Json readForRecord() const;
    struct Ear { std::uint64_t samples = 0; juce::uint32 lastMs = 0; };   ///< how much was heard, and when last
    Ear handsEar, projectEar;
    void noticeSound();                          ///< ten times a second and more: what was played last
    juce::String lastListened;                   ///< the same sound is not sent twice to the same brain
    /** Sends what was just played to Aurora's own brain, before the words about it. */
    void letBrainListen (const agent::brain::Hello&, std::shared_ptr<std::atomic<bool>> cancel);
    void askHelper (Errand, const std::string& question);
    void hearHelped (const Errand&, const std::string& answerLine);
    bool mayAskHelper() const { return helperAllowed && ! isStandingIn() && standIn.isThere() && standIn.getSetup().online; }
    bool helperAllowed = true;   ///< Aurora may ask GPT by herself what she does not know
    /** It is not there after all: says so once and answers the old way. */
    void answerWithoutBrain (const juce::String& request, const std::string& why);
    core::Result pressButton (agent::brain::Reply::Kind, const juce::String& request);
    core::Result askCloudModel (const juce::String& request, const juce::String& why);
    void refreshCloudState();
    void saveCloudSettings();
    agent::cloud::CloudSettings cloudSettings;
    std::unique_ptr<agent::cloud::CloudUsageLedger> cloudUsage = std::make_unique<agent::cloud::CloudUsageLedger>();   ///< in memory until restoreAssistantSettings
    bool cloudSettingsPersist = false;
    bool webLookupAllowed = true;
    void lookUp (const juce::String& request);
    PlanetList planets;
    void savePlanets();
   #if AURORA_HAND_VISION
    std::unique_ptr<HandCamera> handCamera;
   #endif
    void planetsChanged();
    void stopThinking();
    std::shared_ptr<bool> aliveToken = std::make_shared<bool> (true);   ///< background results check it
    int aiRequestSerial = 0;                     ///< a model answer for an older request is ignored
    std::shared_ptr<std::atomic<bool>> aiThinkingCancel;
    std::shared_ptr<void> localPlanner;           ///< agent::LocalLlmPlanner, loaded on first use (worker thread only)
    std::atomic<bool> localPlannerLoaded { false };   ///< what the message thread may read about localPlanner
    std::unique_ptr<agent::LocalModelDownload> modelDownload;
    juce::ThreadPool aiWorker { juce::ThreadPoolOptions{}.withThreadName ("AURORA AI").withNumberOfThreads (1) };
    void showAiPreview (const juce::String& from, const juce::String& plain = {});
    /** Tells a waiting MCP client that its change was not applied, and why. */
    void declineMcpRequest (const std::string& reason);
    void refreshMcpState();
    /** Tools for what is not in the project: playing, the light instrument, the user's wishes. */
    void registerBodyTools();
    bool aiActsUnasked = false;
    void requestApproval (std::uint64_t ticket, agent::PendingChange, const std::string& clientName,
                          std::function<void (const agent::ExecutionReport&)> done) override;
    void withdrawApproval (std::uint64_t ticket, const std::string& reason) override;

    project::Autosave* autosave = nullptr;
    struct BodyAudioCallback;
    struct BodyMicSender;
    std::unique_ptr<body::BodyServer> bodyServer;
    std::unique_ptr<body::AudioBridge> audioBridge;
    std::unique_ptr<BandCaller> band;
    AuroraPresence presenceWithoutBrain = AuroraPresence::away;   ///< refreshed once a second
    std::unique_ptr<BodyAudioCallback> bodyAudio;
    std::unique_ptr<BodyMicSender> bodyMicSender;
    void updateBody();
    void updateDrummerStrip();
    std::uint32_t shownFailovers = 0;
    void rememberRecentProject (const juce::File& folder);
    juce::StringArray recentProjects;
    bool homeSettingsPersist = false;   ///< only after restoreHomeSettings (the smoke test never writes the user's settings)
    std::atomic<body::AiState> bodyState { body::AiState::resting };
    bool playtestAutoApprove = false;
    bool autosaveWritten = false;   ///< this session wrote (or recovered) the slot
    commands::CommandBus::HistoryPosition autosavedPosition = 0;
    juce::uint32 lastAutosaveCheckMs = 0;

    /** M4d: plug-ins whose window is (or just was) open, with their state at the last check. */
    std::map<std::pair<engine::TrackId, engine::EffectId>, std::string> pluginWindowStates;
    commands::CommandBus::HistoryPosition pluginWindowCheckPosition = 0;
    juce::uint32 lastPluginWindowCheckMs = 0;
    double watchedPosition = -1.0;        ///< watchSoundDevice
    juce::uint32 watchedSinceMs = 0;
    int soundRestarts = 0, cutOffs = 0;
    bool recoveryAsked = false;
    juce::uint32 lastRunAwayMs = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AppController)
};

/** juce::File <-> std::filesystem::path, keeping non-ASCII names intact. */
std::filesystem::path toPath (const juce::File&);
juce::File toFile (const std::filesystem::path&);

/** Seconds as "m:ss.mmm", e.g. 72.5 -> "1:12.500". Negative values show as 0. */
juce::String formatPosition (double seconds);

} // namespace aurora::desktop
