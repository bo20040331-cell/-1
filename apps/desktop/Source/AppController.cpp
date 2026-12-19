// SPDX-License-Identifier: AGPL-3.0-only
#include "AppController.h"

#include "AudioSettingsDialog.h"

#include "aurora/agent/CloudModelClient.h"
#include "aurora/agent/DawTools.h"
#include "aurora/agent/LlmPlanPrompt.h"
#if AURORA_HAS_LOCAL_LLM
 #include "aurora/agent/LocalLlmPlanner.h"
#endif
#include "aurora/agent/RuleBasedIntentParser.h"
#include "aurora/core/BuildInfo.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/AudioFileDecoding.h"
#include "aurora/engine/AutomationCommands.h"
#include "aurora/engine/EffectCommands.h"
#include "aurora/engine/MidiCommands.h"
#include "aurora/engine/MidiFileIO.h"
#include "aurora/engine/MixerCommands.h"
#include "aurora/engine/TrackCommands.h"
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectFile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace aurora::desktop
{

using project::ProjectFile::pathFromUtf8;
using project::ProjectFile::pathToUtf8;

std::filesystem::path toPath (const juce::File& f)  { return pathFromUtf8 (f.getFullPathName().toStdString()); }
juce::File toFile (const std::filesystem::path& p)  { return juce::File (juce::String::fromUTF8 (pathToUtf8 (p).c_str())); }

juce::String formatPosition (double seconds)
{
    const auto totalMs = (juce::int64) std::llround (std::max (0.0, seconds) * 1000.0);
    const auto minutes = totalMs / 60000;
    const auto secs = (totalMs / 1000) % 60;
    const auto ms = totalMs % 1000;
    return juce::String (minutes) + ":" + juce::String (secs).paddedLeft ('0', 2)
         + "." + juce::String (ms).paddedLeft ('0', 3);
}

namespace
{
    Workspace workspaceForCommand (juce::CommandID id)
    {
        switch (id)
        {
            case AppController::showCompose:  return Workspace::compose;
            case AppController::showMix:      return Workspace::mix;
            case AppController::showAIStudio: return Workspace::aiStudio;
            default:                          return Workspace::arrange;
        }
    }

    juce::String projectLabel (const project::ProjectDocument& doc)
    {
        return juce::String::fromUTF8 (doc.getSettings().name.c_str());
    }

    juce::String describeStatus (const engine::EngineHost& host)
    {
        return juce::String (core::describeBuild (core::getBuildInfo()))
             + "  |  Audio: " + host.describeAudioDevice();
    }

    constexpr int positionRefreshHz = 30;
}

//==============================================================================
AppController::AppController (project::ProjectDocument& doc, engine::EditSession& editSession, MainComponent& mainView,
                              project::Autosave* autosaveSlot)
    : document (doc), session (editSession), view (mainView), autosave (autosaveSlot)
{
    analyser = std::make_unique<ClipAnalyser> (analysisStore);
    analysisStore.onChange = [this] { refreshAnalysisPanel(); };

    auto& analysisPanel = view.getWorkspaces().getAIStudio().getAnalysisPanel();
    analysisPanel.onAnalyse = [this] (juce::uint64 clip) { (void) analyseClip (clip); };
    analysisPanel.onAnalyseAll = [this] { (void) analyseAllClips(); };
    analysisPanel.onUseTempo = [this] (double bpm) { (void) useAnalysedTempo (bpm); };

    auto& transport = view.getTransportBar();
    transport.onPlayStopClicked = [this] { togglePlayStop(); };
    transport.onRecordClicked = [this] { (void) toggleRecording(); };
    transport.onMetronomeClicked = [this] { toggleMetronome(); };
    transport.onCycleClicked = [this] { toggleCycle(); };
    transport.onTempoEdited = [this] (const juce::String& text) { setTempoFromText (text); };
    transport.onMasterVolumeDragStarted = [this] { beginMasterVolumeDrag(); };
    transport.onMasterVolumeChanged = [this] (float db) { (void) setMasterVolume (db); };
    transport.onMasterVolumeDragEnded = [this] { endMasterVolumeDrag(); };

    auto& arrange = view.getWorkspaces().getArrangeView();
    arrange.onAddTrack = [this] { (void) addTrack(); };
    arrange.onAddInstrumentTrack = [this] { (void) addInstrumentTrack(); };
    arrange.onSetInstrument = [this] (juce::uint64 track, const juce::String& presetName)
    {
        if (const auto preset = engine::parseInstrumentPreset (presetName.toStdString()))
            (void) setInstrument (track, *preset);
    };
    arrange.onCreateMidiClip = [this] (juce::uint64 track, double seconds) { (void) createMidiClip (track, seconds); };
    arrange.onOpenMidiClip = [this] (juce::uint64 clip) { openMidiClip (clip); };

    auto& pianoRoll = view.getWorkspaces().getPianoRoll();
    pianoRoll.onAddNote = [this] (juce::uint64 clip, PianoRollNote n) { (void) addNote (clip, n); };
    pianoRoll.onChangeNotes = [this] (juce::uint64 clip, std::vector<PianoRollNote> from, std::vector<PianoRollNote> to)
    {
        (void) changeNotes (clip, from, to);
    };
    pianoRoll.onDeleteNotes = [this] (juce::uint64 clip, std::vector<PianoRollNote> notes) { (void) deleteNotes (clip, notes); };
    pianoRoll.onQuantize = [this] (juce::uint64 clip, std::vector<PianoRollNote> notes, double grid)
    {
        const auto& roll = view.getWorkspaces().getPianoRoll();
        (void) quantizeNotes (clip, notes, grid, { roll.getQuantizeStrength(), roll.getQuantizeLengths() });
    };
    arrange.onShowAutomation = [this] (juce::uint64 track) { showAutomation (track); };
    auto& automation = arrange.getAutomationLane();
    automation.onChooseParameter = [this] (juce::String key) { chooseAutomationParameter (key); };
    automation.onClose = [this] { closeAutomation(); };
    automation.onSetPoints = [this] (juce::uint64 track, juce::String key, std::vector<AutomationContent::Point> points, juce::String description)
    {
        (void) setAutomation (track, key, points, description);
    };
    auto& mix = view.getWorkspaces().getMixView();
    mix.onDragStarted = [this] (juce::uint64 track, bool isPan)
    {
        beginFaderDrag (track == 0 ? "Set Master Volume" : isPan ? "Set Track Pan" : "Set Track Volume");
    };
    mix.onVolumeChanged = [this] (juce::uint64 track, float db)
    {
        if (track == 0)
            (void) setMasterVolume (db);
        else
            (void) setTrackVolume (track, db);
    };
    mix.onPanChanged = [this] (juce::uint64 track, float pan) { (void) setTrackPan (track, pan); };
    mix.onDragEnded = [this] { endMasterVolumeDrag(); };
    mix.onSetMute = [this] (juce::uint64 id, bool on) { (void) setTrackMute (id, on); };
    mix.onSetSolo = [this] (juce::uint64 id, bool on) { (void) setTrackSolo (id, on); };
    mix.onAddBus = [this] { (void) addBus(); };
    mix.onSetOutput = [this] (juce::uint64 id, juce::uint64 destination) { (void) setTrackOutput (id, destination); };
    mix.onAddEffect = [this] (juce::uint64 track, int kind)
    {
        if (kind >= 0 && kind <= 3)
            (void) addEffect (track, static_cast<engine::EffectKind> (kind));
    };
    mix.onRemoveEffect = [this] (juce::uint64 track, juce::uint64 fx) { (void) removeEffect (track, fx); };
    mix.onAddPlugin = [this] (juce::uint64 track, juce::String id) { (void) addPluginEffect (track, id); };
    mix.onScanPlugins = [this] { startPluginScan(); };
    mix.onOpenPluginWindow = [this] (juce::uint64 track, juce::uint64 fx) { (void) openPluginWindow (track, fx); };
    mix.onSetEffectEnabled = [this] (juce::uint64 track, juce::uint64 fx, bool on) { (void) setEffectEnabled (track, fx, on); };
    mix.onEffectDragStarted = [this] (juce::uint64, juce::uint64) { beginFaderDrag ("Change Effect Setting"); };
    mix.onEffectParameterChanged = [this] (juce::uint64 track, juce::uint64 fx, juce::String id, float value)
    {
        (void) setEffectParameter (track, fx, id.toStdString(), value);
    };

    pianoRoll.onPreviewNote = [this] (int pitch, int velocity) { previewNote (pitch, velocity); };
    pianoRoll.onStopPreview = [this] { stopNotePreview(); };
    arrange.onDeleteTrack = [this] (juce::uint64 id) { (void) deleteTrack (id); };
    arrange.onSetMute = [this] (juce::uint64 id, bool on) { (void) setTrackMute (id, on); };
    arrange.onSetSolo = [this] (juce::uint64 id, bool on) { (void) setTrackSolo (id, on); };
    arrange.onMoveClip = [this] (juce::uint64 clip, juce::uint64 track, double start) { (void) moveClip (clip, track, start); };
    arrange.onMoveClips = [this] (std::vector<ClipMoveRequest> moves) { (void) moveClips (std::move (moves)); };
    arrange.onTrimClip = [this] (juce::uint64 clip, double start, double length) { (void) trimClip (clip, start, length); };
    arrange.onFilesDropped = [this] (const juce::StringArray& files, juce::uint64 track, double start) { (void) importFiles (files, track, start); };
    arrange.onAddTempoChange = [this] (double beat)
    {
        const auto& s = document.getSettings();
        askForTempo ("Add Tempo Change", project::TempoMap (s).bpmAtBeat (beat),
                     [this, beat] (double bpm) { (void) addTempoChange (beat, bpm); });
    };
    arrange.onEditTempoChange = [this] (int index)
    {
        const auto& changes = document.getSettings().tempoChanges;
        if (index >= 0 && index < (int) changes.size())
            askForTempo ("Change Tempo", changes[(size_t) index].bpm,
                         [this, index] (double bpm) { (void) changeTempoChange (index, bpm); });
    };
    arrange.onDeleteTempoChange = [this] (int index) { (void) deleteTempoChange (index); };
    arrange.onPositionClicked = [this] (double seconds)
    {
        if (session.isRecording())
            return;   // the recording keeps its own position
        session.setPositionSeconds (seconds);
        refreshPosition();
    };
    arrange.onSetLoopRange = [this] (double startBeat, double endBeat) { (void) setLoopRangeFromRuler (startBeat, endBeat); };

    // M6b: the AI assistant in AI Studio. Its tools build the same commands as the UI.
    if (auto r = agent::registerDawTools (aiTools, session, document, [this] (const engine::MetronomeSettings& click)
        {
            return setMetronomeSettings (click);
        }); r.failed())
        jassertfalse;   // a tool spec is broken: a programming error, caught by the tests
    aiAgent = std::make_unique<agent::Agent> (aiTools, document.getCommandBus());
    mcpServer = std::make_unique<agent::McpServer> (*aiAgent, static_cast<agent::ApprovalHandler&> (*this), core::getBuildInfo().version.toString());
    mcpSocket = std::make_unique<agent::McpSocketServer> (*mcpServer, [] (std::function<void()> f)
    {
        juce::MessageManager::callAsync (std::move (f));
    });
    mcpConnectionFile = agent::McpSocketServer::connectionFile();
    {
        auto& panel = view.getWorkspaces().getAssistantPanel();
        juce::StringArray lines;
        for (bool chinese : { true, false })
        {
            juce::StringArray some;
            for (const auto& e : agent::RuleBasedIntentParser::examples (chinese))
                if (some.size() < 4)
                    some.add (juce::String::fromUTF8 (e.c_str()));
            lines.add ((chinese ? "Try:  " : "Or:  ") + some.joinIntoString ("   |   "));
        }
        panel.setExamples (lines);
        panel.onPreview = [this] (const juce::String& text) { (void) previewAiRequest (text); };
        panel.onApply = [this] { (void) applyAiChange(); };
        panel.onCancel = [this] { cancelAiChange(); };
        panel.onUndo = [this] { (void) undoAiChange(); };
        panel.onMcpToggled = [this] (bool on) { (void) setMcpEnabled (on, true); };
        panel.onLocalModelButton = [this] { downloadOrCancelLocalModel(); };
        refreshLocalModelState();
        panel.onCloudChanged = [this] (bool enabled, const juce::String& key, int limit, const juce::String& model)
        {
            setCloudSettings (enabled, key, limit, model);
        };
        refreshCloudState();
        panel.onCopyMcpSetup = [this]
        {
            juce::SystemClipboard::copyTextToClipboard (getMcpClientSetup());
            view.getWorkspaces().getAssistantPanel().showMessage ("Copied. Paste it into the AI app's MCP settings, then restart that app.", false);
        };
        refreshMcpState();
    }

    view.getWorkspaces().onWorkspaceChanged = [this] (Workspace w)
    {
        view.showStatusMessage (getWorkspaceName (w) + " workspace");
    };

    // Tempo and time signature live in ProjectSettings; keep the Edit in step
    // after every change, undo and redo.
    document.addListener ([this]
    {
        session.applySettings (document.getSettings());

        // Saved, or changes discarded by New/Open: the snapshot is out of date
        // at once, so delete it now rather than at the next autosave check.
        if (! document.hasUnsavedChanges() && autosaveWritten)
            discardAutosave();

        refreshViews();
    });
    session.applySettings (document.getSettings());
    updateRecordingFolder();

    session.getEngineHost().getAudioDeviceManager().addChangeListener (this);
    view.setBuildStatus (describeStatus (session.getEngineHost()));

    commandManager.registerAllCommandsForTarget (this);
    commandManager.registerAllCommandsForTarget (juce::JUCEApplication::getInstance());   // Quit
    commandManager.setFirstCommandTarget (this);
    view.addKeyListener (commandManager.getKeyMappings());

    // Any connected keyboard plays by default ("All MIDI Ins"), else the first input.
    {
        const auto inputs = session.getMidiInputs();
        std::string chosen;
        for (const auto& i : inputs)
            if (i.id == "all_midi_in")
                chosen = i.id;
        if (chosen.empty() && ! inputs.empty())
            chosen = inputs.front().id;
        if (! chosen.empty())
            (void) session.setLiveMidiInput (chosen);
    }

    refreshViews();
    view.showStatusMessage ("Ready");
    startTimerHz (positionRefreshHz);
}

class AppController::PluginScanThread final : public juce::Thread
{
public:
    PluginScanThread (engine::EngineHost& h, std::function<void (engine::PluginScanResult)> done)
        : Thread ("AURORA plug-in scan"), host (h), onDone (std::move (done))
    {
    }

    ~PluginScanThread() override
    {
        signalThreadShouldExit();
        host.cancelPluginScan();
        stopThread (10000);
    }

    void run() override
    {
        auto result = host.scanForPlugins (engine::EngineHost::getDefaultPluginFolders(),
                                           [this] (float, const juce::String&) { return ! threadShouldExit(); });
        if (! threadShouldExit())
            onDone (std::move (result));
    }

private:
    engine::EngineHost& host;
    std::function<void (engine::PluginScanResult)> onDone;
};

class AppController::Mp3DecodeThread final : public juce::Thread
{
public:
    Mp3DecodeThread (juce::StringArray files, juce::File destination,
                     std::function<void (juce::StringArray, juce::String)> done)
        : Thread ("AURORA MP3 decode"), sources (std::move (files)), outputFolder (std::move (destination)), onDone (std::move (done))
    {
    }

    ~Mp3DecodeThread() override
    {
        requestStop();
        stopThread (-1);
        if (! keepOutputs)
            for (const auto& file : convertedFiles)
                file.deleteFile();
    }

    void preserveOutputs() noexcept   { keepOutputs = true; }

    void requestStop()
    {
        cancelRequested.store (true, std::memory_order_relaxed);
        signalThreadShouldExit();
    }

    void run() override
    {
        auto paths = sources;
        juce::String error;
        for (int i = 0; i < sources.size(); ++i)
        {
            if (threadShouldExit())
            {
                error = "Audio decoding was cancelled";
                break;
            }

            const juce::File source (sources[i]);
            if (! source.hasFileExtension ("mp3"))
                continue;

            juce::File decoded;
            const auto result = engine::convertMp3ToWav (source, outputFolder, decoded, &cancelRequested);
            if (result.failed())
            {
                error = juce::String::fromUTF8 (result.getError().c_str());
                break;
            }
            paths.set (i, decoded.getFullPathName());
            convertedFiles.push_back (decoded);
        }

        onDone (std::move (paths), std::move (error));
    }

private:
    juce::StringArray sources;
    juce::File outputFolder;
    std::function<void (juce::StringArray, juce::String)> onDone;
    std::vector<juce::File> convertedFiles;
    std::atomic<bool> cancelRequested { false };
    bool keepOutputs = false;
};

AppController::~AppController()
{
    alive->store (false, std::memory_order_relaxed);
    pluginScan.reset();   // stops a running scan first
    if (mp3DecodeThread != nullptr)
        mp3DecodeThread->requestStop();
    mp3DecodeThread.reset();
    analyser.reset();     // cancels a running analysis and joins its thread
    stopTimer();
    if (aiThinkingCancel != nullptr)
        *aiThinkingCancel = true;
    modelDownload.reset();                       // cancels and waits for the download thread
    aiWorker.removeAllJobs (true, 60000);        // a model answer in progress stops at the next token
    if (mcpSocket != nullptr)
        mcpSocket->stop();   // no MCP message arrives after this
    mcpAnswer = nullptr;
    endMasterVolumeDrag();
    session.getEngineHost().getAudioDeviceManager().removeChangeListener (this);
    view.removeKeyListener (commandManager.getKeyMappings());
    commandManager.setFirstCommandTarget (nullptr);
}

juce::String AppController::getWindowTitle() const
{
    return projectLabel (document) + (document.hasUnsavedChanges() ? " *" : "")
         + " - " + juce::String (core::makeWindowTitle (core::getBuildInfo()));
}

bool AppController::isPlaying() const
{
    return session.isPlaying();
}

void AppController::refreshViews()
{
    const auto& s = document.getSettings();
    auto& transport = view.getTransportBar();
    transport.setTempoText (project::formatTempo (s.tempoBpm));
    transport.setTimeSignatureText (project::formatTimeSignature (s.timeSignature));
    transport.setMetronomeEnabled (session.getMetronomeSettings().enabled);
    transport.setCycleEnabled (s.loopEnabled);
    shownAsPlaying = session.isPlaying();
    transport.setPlaying (shownAsPlaying);
    shownAsRecording = session.isRecording();
    transport.setRecording (shownAsRecording);
    if (! masterDragOpen)
        transport.setMasterVolumeDb (session.getMasterVolumeDb());   // after undo/redo/open

    view.getWorkspaces().getArrangeView().setContent (makeTimelineContent());
    view.getWorkspaces().getArrangeView().setAutomationContent (makeAutomationContent());
    view.getWorkspaces().getPianoRoll().setContent (makePianoRollContent());
    updateLiveMidiTrack();   // tracks may have come or gone (edit, undo, redo, open)
    if (! masterDragOpen)
        view.getWorkspaces().getMixView().setContent (makeMixContent());   // during a drag the fader already shows the value
    refreshAnalysisPanel();
    refreshAssistant();
    refreshPosition();

    commandManager.commandStatusChanged();   // refresh Undo/Redo text and enablement
    menuItemsChanged();

    if (onTitleChanged)
        onTitleChanged (getWindowTitle());
}

TimelineContent AppController::makeTimelineContent() const
{
    TimelineContent content;
    for (const auto& t : session.getAudioTracks())
        content.tracks.push_back ({ t.trackId, juce::String::fromUTF8 (t.name.c_str()), t.muted, t.solo,
                                    t.instrument, juce::String::fromUTF8 (t.instrumentPreset.c_str()) });

    for (const auto& c : session.getAudioClips())
        content.clips.push_back ({ c.clipId, c.trackIndex, juce::String::fromUTF8 (c.name.c_str()),
                                  engine::fileFromUtf8 (c.sourceFileUtf8), c.startSeconds, c.lengthSeconds, c.offsetSeconds,
                                  c.sourceSeconds, false, 0.0, {} });

    for (const auto& c : session.getMidiClips())
    {
        TimelineContent::Clip clip;
        clip.clipId = c.clipId;
        clip.trackIndex = c.trackIndex;
        clip.name = juce::String::fromUTF8 (c.name.c_str());
        clip.startSeconds = c.startSeconds;
        clip.lengthSeconds = c.lengthSeconds;
        clip.offsetSeconds = session.beatsToSeconds (c.contentStartBeat);   // constant tempo: offset in seconds
        clip.midi = true;
        clip.contentStartBeat = c.contentStartBeat;
        for (const auto& n : c.notes)
            clip.notes.push_back ({ n.pitch, n.startBeat, n.lengthBeats });
        content.clips.push_back (std::move (clip));
    }

    const auto& s = document.getSettings();
    content.tempoBpm = s.tempoBpm;
    content.tempoChanges = s.tempoChanges;
    content.beatsPerBar = s.timeSignature.numerator;
    content.beatUnit = s.timeSignature.denominator;
    if (s.loopRange)
        content.loopRangeBeats = std::pair { s.loopRange->startBeat, s.loopRange->endBeat };
    content.loopEnabled = s.loopEnabled;
    return content;
}

PianoRollContent AppController::makePianoRollContent() const
{
    PianoRollContent content;
    const auto& sig = document.getSettings().timeSignature;
    content.beatsPerBar = sig.numerator * 4.0 / std::max (1, sig.denominator);

    const auto clip = session.findMidiClip (openMidiClipId);
    if (! clip)
        return content;

    content.clipId = clip->clipId;
    const auto tracks = session.getAudioTracks();
    const auto trackName = clip->trackIndex < (int) tracks.size() ? tracks[(size_t) clip->trackIndex].name : std::string();
    content.title = juce::String::fromUTF8 (trackName.c_str()) + " - " + juce::String::fromUTF8 (clip->name.c_str());
    content.contentStartBeat = clip->contentStartBeat;
    content.contentEndBeat = clip->contentEndBeat;
    for (const auto& n : clip->notes)
        content.notes.push_back ({ n.pitch, n.startBeat, n.lengthBeats, n.velocity });
    return content;
}

MixContent AppController::makeMixContent() const
{
    MixContent content;
    for (const auto& t : session.getAudioTracks())
    {
        MixContent::Strip strip { t.trackId, juce::String::fromUTF8 (t.name.c_str()), t.instrument, t.volumeDb, t.pan, t.muted, t.solo,
                                  t.bus, t.output, {} };
        for (const auto& fx : session.getTrackEffects (t.trackId))
        {
            MixContent::Strip::Effect e { fx.effectId, juce::String::fromUTF8 (fx.name.c_str()), fx.enabled, {},
                                          fx.kind == engine::EffectKind::external, fx.available };
            for (const auto& p : fx.parameters)
                e.parameters.push_back ({ juce::String::fromUTF8 (p.id.c_str()), juce::String::fromUTF8 (p.name.c_str()),
                                          juce::String::fromUTF8 (p.valueText.c_str()), p.value, p.minValue, p.maxValue, p.defaultValue });
            strip.effects.push_back (std::move (e));
        }
        content.strips.push_back (std::move (strip));
    }
    content.masterDb = session.getMasterVolumeDb();
    for (const auto& p : session.getEngineHost().getKnownPlugins())
        if (! p.isInstrument)
            content.plugins.push_back ({ juce::String::fromUTF8 (p.id.c_str()), juce::String::fromUTF8 (p.name.c_str()),
                                         juce::String::fromUTF8 (p.manufacturer.c_str()) });
    return content;
}

void AppController::updateMeters()
{
    if (view.getWorkspaces().getCurrentWorkspace() != Workspace::mix)
        return;

    std::vector<std::tuple<juce::uint64, float, float>> levels;
    for (const auto& l : session.getMeterLevels())
        levels.emplace_back (l.trackId, l.leftDb, l.rightDb);
    view.getWorkspaces().getMixView().setMeterLevels (levels);
}

//==============================================================================
core::Result AppController::executeTrackCommand (std::unique_ptr<commands::Command> command, const juce::String& successMessage)
{
    if (session.isRecording() || command == nullptr)
    {
        const auto r = core::Result::fail ("Stop recording first (R or Space)");
        view.showStatusMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
        return r;
    }

    capturePluginWindowEdits();
    endMasterVolumeDrag();
    const auto result = document.execute (std::move (command));
    refreshViews();
    if (result.failed())
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
    else
        view.showStatusMessage (successMessage);
    return result;
}

//==============================================================================
// AI assistant (M6b)

void AppController::refreshAssistant()
{
    if (aiAgent == nullptr)
        return;

    auto& panel = view.getWorkspaces().getAssistantPanel();

    // Any change made after the preview (by hand, undo, New/Open) makes it stale.
    if (! aiPending.isEmpty() && ! aiAgent->isCurrent (aiPending))
    {
        aiPending = {};
        declineMcpRequest ("The project changed before the user approved it; read the project again and propose the change again");
        panel.clearPreview();
        panel.showMessage ("The project changed after the preview. Press Preview again.", true);
    }

    // Like Apply, undoing an AI change waits until a recording is stopped.
    panel.setUndoEnabled (aiAgent->canUndoLastChange() && ! session.isRecording());
}

void AppController::declineMcpRequest (const std::string& reason)
{
    if (auto answer = std::exchange (mcpAnswer, nullptr))
    {
        agent::ExecutionReport report;
        report.error = reason;
        answer (report);
    }
}

void AppController::showAiPreview (const juce::String& from)
{
    AssistantPreview preview;
    preview.summary = (from.isNotEmpty() ? "[" + from + "]  " : juce::String())
                    + juce::String::fromUTF8 (aiPending.getPlan().summary.c_str());
    const auto lines = aiPending.describeSteps();
    for (std::size_t i = 0; i < lines.size(); ++i)
        preview.steps.push_back ({ juce::String::fromUTF8 (lines[i].c_str()), aiPending.isCheckedWhenRun (i),
                                   juce::String::fromUTF8 (aiPending.getExplanation (i).c_str()) });

    auto& panel = view.getWorkspaces().getAssistantPanel();
    panel.showPreview (preview);
    panel.showMessage ("Check the steps, then press Apply (or Cancel).", false);
}

core::Result AppController::previewAiRequest (const juce::String& request)
{
    auto& panel = view.getWorkspaces().getAssistantPanel();
    declineMcpRequest ("The user typed another request in AURORA instead");
    aiPending = {};
    panel.clearPreview();

    stopThinking();

    agent::Plan plan;
    bool notUnderstood = false;
    auto result = agent::RuleBasedIntentParser().parse (request.toStdString(), aiTools, plan, notUnderstood);

    // Three tiers (docs/AI_AGENT.md): the free rules first, then the local
    // model, then the cloud model. The preview appears when a model answers.
    if (result.failed() && notUnderstood && isLocalModelAvailable())
    {
        askLocalModel (request);
        return core::Result::ok();
    }

    if (result.failed() && notUnderstood && cloudSettings.isUsable())
    {
        return askCloudModel (request, "The built-in rules don't know this one");
    }

    if (result.wasOk())
        result = aiAgent->prepare (plan, aiPending);

    if (result.failed())
    {
        panel.showMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        return result;
    }

    showAiPreview ({});
    return result;
}

//==============================================================================
// Local model (M6d)

bool AppController::isLocalModelAvailable() const
{
   #if AURORA_HAS_LOCAL_LLM
    return agent::isLocalModelInstalled (agent::defaultLocalModel());
   #else
    return false;
   #endif
}

void AppController::stopThinking()
{
    ++aiRequestSerial;   // an answer still on its way is ignored
    if (aiThinkingCancel != nullptr)
        *aiThinkingCancel = true;
    aiThinkingCancel = nullptr;
    view.getWorkspaces().getAssistantPanel().setThinking (false);
}

void AppController::askLocalModel (const juce::String& request)
{
   #if AURORA_HAS_LOCAL_LLM
    auto& panel = view.getWorkspaces().getAssistantPanel();

    agent::Json project;
    if (aiAgent->read ("get_project", agent::Json::object(), project).failed())
        project = nullptr;

    const auto serial = ++aiRequestSerial;
    auto cancelFlag = std::make_shared<std::atomic<bool>> (false);
    aiThinkingCancel = cancelFlag;
    panel.setThinking (true);
    panel.showMessage (! localPlannerLoaded ? "The built-in rules don't know this one; asking the local model (loading it the first time takes a while)..."
                                               : "The built-in rules don't know this one; asking the local model...", false);

    const auto text = request.toStdString();
    const auto modelFile = agent::localModelFile (agent::defaultLocalModel());
    std::weak_ptr<bool> alive = aliveToken;
    auto* tools = &aiTools;
    auto* plannerSlot = &localPlanner;
    auto* plannerLoaded = &localPlannerLoaded;

    aiWorker.addJob ([=, this]
    {
        agent::Plan plan;
        core::Result result = core::Result::ok();

        // localPlanner is only touched on this (single) worker thread, one job
        // after the other; the message thread only reads localPlannerLoaded.
        bool loadFailed = false;
        if (*plannerSlot == nullptr)
        {
            std::unique_ptr<agent::LocalLlmPlanner> loaded;
            result = agent::LocalLlmPlanner::load (std::filesystem::path (modelFile.getFullPathName().toWideCharPointer()), loaded);
            if (result.wasOk())
            {
                *plannerSlot = std::shared_ptr<agent::LocalLlmPlanner> (std::move (loaded));
                *plannerLoaded = true;
            }
            else
            {
                loadFailed = true;
            }
        }

        if (result.wasOk() && ! *cancelFlag)
            result = std::static_pointer_cast<agent::LocalLlmPlanner> (*plannerSlot)->makePlan (text, *tools, project, plan, cancelFlag.get());

        juce::MessageManager::callAsync ([this, alive, serial, result, plan, text, loadFailed, modelFile]
        {
            if (alive.expired())
                return;

            if (loadFailed)
            {
                // A file that does not load is offered for download again.
                agent::forgetLocalModel (modelFile);
                refreshLocalModelState();
            }

            if (serial != aiRequestSerial)
                return;

            aiThinkingCancel = nullptr;
            auto& p = view.getWorkspaces().getAssistantPanel();
            p.setThinking (false);

            auto r = result;
            if (r.wasOk())
                r = aiAgent->prepare (plan, aiPending);

            if (r.failed())
            {
                if (cloudSettings.isUsable())
                {
                    (void) askCloudModel (juce::String::fromUTF8 (text.c_str()),
                                   "The local model could not (" + juce::String::fromUTF8 (r.getError().c_str()) + ")");
                    return;
                }

                p.showMessage ("Local model: " + juce::String::fromUTF8 (r.getError().c_str())
                                   + (loadFailed ? juce::String (" Press Download to fetch the model again.") : juce::String()), true);
                return;
            }

            showAiPreview ("Local model");
        });
    });
   #else
    juce::ignoreUnused (request);
   #endif
}

void AppController::refreshLocalModelState()
{
    auto& panel = view.getWorkspaces().getAssistantPanel();

   #if AURORA_HAS_LOCAL_LLM
    const auto& info = agent::defaultLocalModel();
    const auto sizeText = juce::String (static_cast<double> (info.approxBytes) / 1.0e9, 1) + " GB";

    if (modelDownload != nullptr && modelDownload->isRunning())
        panel.setLocalModelState (modelDownloadStatus.isNotEmpty() ? modelDownloadStatus : juce::String ("Downloading the local model..."), "Cancel download");
    else if (isLocalModelInstalled (info))
        panel.setLocalModelState ("Local model ready (" + juce::String::fromUTF8 (info.name.c_str())
                                  + "): used, on this computer, when the built-in rules don't understand.", {});
    else
        panel.setLocalModelState ("Local model not installed: only the built-in phrasings are understood. Free, works offline.",
                                  "Download (" + sizeText + ")");
   #else
    panel.setLocalModelState ({}, {});
   #endif
}

void AppController::downloadOrCancelLocalModel()
{
    if (modelDownload != nullptr && modelDownload->isRunning())
    {
        modelDownload->cancel();
        return;
    }

    const auto& info = agent::defaultLocalModel();
    modelDownload = std::make_unique<agent::LocalModelDownload> (info, agent::localModelFile (info),
                                                                [] (std::function<void()> f) { juce::MessageManager::callAsync (std::move (f)); });
    std::weak_ptr<bool> alive = aliveToken;
    modelDownloadStatus = "Downloading the local model...";

    modelDownload->start ([this, alive] (double progress)
                          {
                              if (alive.expired())
                                  return;
                              modelDownloadStatus = progress >= 0.0 ? "Downloading the local model: " + juce::String (juce::roundToInt (progress * 100.0)) + "%"
                                                                    : juce::String ("Downloading the local model...");
                              refreshLocalModelState();
                          },
                          [this, alive] (core::Result result)
                          {
                              if (alive.expired())
                                  return;
                              modelDownloadStatus = {};
                              refreshLocalModelState();
                              view.getWorkspaces().getAssistantPanel().showMessage (
                                  result.wasOk() ? juce::String ("The local model is ready.")
                                                 : "Local model: " + juce::String::fromUTF8 (result.getError().c_str()),
                                  result.failed());
                          });
    refreshLocalModelState();
}

void AppController::requestApproval (std::uint64_t ticket, agent::PendingChange change, const std::string& clientName,
                                     std::function<void (const agent::ExecutionReport&)> done)
{
    // One request at a time: a newer one replaces the one still waiting.
    declineMcpRequest ("Another request replaced it before the user decided");
    stopThinking();

    aiPending = std::move (change);
    mcpAnswer = std::move (done);
    mcpTicket = ticket;

    const auto client = juce::String::fromUTF8 (clientName.c_str());
    showAiPreview (client);
    view.getWorkspaces().showWorkspace (Workspace::aiStudio);
    view.showStatusMessage (client + " proposes a change: check it in AI Studio and press Apply or Cancel");
}

void AppController::withdrawApproval (std::uint64_t ticket, const std::string& reason)
{
    if (! mcpAnswer || ticket != mcpTicket)
        return;   // already decided, or replaced by a newer request

    aiPending = {};
    declineMcpRequest (reason);

    auto& panel = view.getWorkspaces().getAssistantPanel();
    panel.clearPreview();
    panel.showMessage ("The AI app withdrew its proposal; nothing was changed.", false);
    view.showStatusMessage ("The AI app withdrew its proposal");
}

core::Result AppController::applyAiChange()
{
    auto& panel = view.getWorkspaces().getAssistantPanel();

    if (aiPending.isEmpty())
    {
        const auto r = core::Result::fail ("Nothing to apply: type a request and press Preview first");
        panel.showMessage (r.getError(), true);
        return r;
    }

    if (session.isRecording())
    {
        const auto r = core::Result::fail ("Stop recording first (R or Space)");
        panel.showMessage (r.getError(), true);
        return r;
    }

    endMasterVolumeDrag();   // a drag is its own undo step; it makes the preview stale if it changed anything

    if (aiPending.isEmpty())   // the drag's refresh dropped a stale preview
        return core::Result::fail ("The project changed after the preview");

    const auto report = aiAgent->approve (std::move (aiPending));
    aiPending = {};
    auto answer = std::exchange (mcpAnswer, nullptr);
    panel.clearPreview();
    refreshViews();

    if (answer)
        answer (report);

    if (! report.succeeded)
    {
        const auto text = "Nothing was changed. " + juce::String::fromUTF8 (report.error.c_str());
        panel.showMessage (text, true);
        view.showStatusMessage (text, true);
        return core::Result::fail (report.error);
    }

    const auto text = "Done: " + juce::String (report.stepsApplied) + (report.stepsApplied == 1 ? " step" : " steps")
                    + ". Ctrl+Z or \"Undo AI change\" takes it all back.";
    panel.showMessage (text, false);
    view.showStatusMessage (juce::String::fromUTF8 (report.undoDescription.c_str()));
    return core::Result::ok();
}

void AppController::cancelAiChange()
{
    const bool wasThinking = view.getWorkspaces().getAssistantPanel().isThinking();
    stopThinking();
    aiPending = {};
    declineMcpRequest ("The user pressed Cancel");
    auto& panel = view.getWorkspaces().getAssistantPanel();
    panel.clearPreview();
    panel.showMessage (wasThinking ? "Stopped the local model. Nothing was changed." : "Cancelled. Nothing was changed.", false);
}

core::Result AppController::undoAiChange()
{
    if (session.isRecording())
    {
        const auto r = core::Result::fail ("Stop recording first (R or Space)");
        view.getWorkspaces().getAssistantPanel().showMessage (r.getError(), true);
        return r;
    }

    endMasterVolumeDrag();
    const auto result = aiAgent->undoLastChange();
    refreshViews();

    auto& panel = view.getWorkspaces().getAssistantPanel();
    panel.showMessage (result.wasOk() ? juce::String ("The AI change was undone.")
                                      : juce::String::fromUTF8 (result.getError().c_str()), result.failed());
    return result;
}

//==============================================================================
// Cloud model (M6e)

namespace
{
    bool isKnownCloudModel (const juce::String& model)
    {
        const auto& models = agent::cloud::selectableModels();
        return std::find (models.begin(), models.end(), model.toStdString()) != models.end();
    }
}

core::Result AppController::askCloudModel (const juce::String& request, const juce::String& why)
{
    auto& panel = view.getWorkspaces().getAssistantPanel();

    // Counted, and saved, before anything is sent (shared by every AURORA window):
    // the request counts even if it fails halfway, and nothing goes out if the
    // count cannot be saved.
    if (auto r = cloudUsage->reserve (cloudSettings, agent::cloud::currentMonth()); r.failed())
    {
        panel.showMessage (why + ". " + juce::String::fromUTF8 (r.getError().c_str()), true);
        refreshCloudState();
        return r;
    }

    refreshCloudState();

    // Only the tools and the project summary go out: no audio, no file paths.
    agent::Json project;
    if (aiAgent->read ("get_project", agent::Json::object(), project).failed())
        project = nullptr;

    const auto systemPrompt = agent::llm::buildSystemPrompt (aiTools, project);
    const auto text = request.toStdString();
    const auto settings = cloudSettings;
    const auto url = cloudUrl;

    const auto serial = ++aiRequestSerial;
    auto cancelFlag = std::make_shared<std::atomic<bool>> (false);
    aiThinkingCancel = cancelFlag;
    panel.setThinking (true);
    panel.showMessage (why + "; asking the cloud model (" + juce::String (settings.model) + ")...", false);

    std::weak_ptr<bool> alive = aliveToken;

    aiWorker.addJob ([=, this]
    {
        agent::cloud::CloudAnswer answer;
        const auto result = agent::cloud::askForPlan (settings, systemPrompt, text, cancelFlag.get(), answer, url);

        juce::MessageManager::callAsync ([this, alive, serial, result, answer, text]
        {
            if (alive.expired())
                return;

            // Tokens count even when the request was replaced or cancelled meanwhile.
            cloudUsage->addTokens (answer.inputTokens, answer.outputTokens);
            refreshCloudState();

            if (serial != aiRequestSerial)
                return;

            aiThinkingCancel = nullptr;
            auto& p = view.getWorkspaces().getAssistantPanel();
            p.setThinking (false);

            agent::Plan plan;
            auto r = result;
            if (r.wasOk())
                r = agent::llm::parsePlanOutput (answer.text, text, plan);
            if (r.wasOk())
                r = aiAgent->prepare (plan, aiPending);

            if (r.failed())
            {
                p.showMessage ("Cloud model: " + juce::String::fromUTF8 (r.getError().c_str()), true);
                return;
            }

            showAiPreview ("Cloud model");
        });
    });

    return core::Result::ok();
}

void AppController::setCloudSettings (bool enabled, const juce::String& newApiKey, int monthlyRequestLimit, const juce::String& model)
{
    if (isKnownCloudModel (model))
        cloudSettings.model = model.toStdString();

    cloudSettings.enabled = enabled;
    if (newApiKey.trim().isNotEmpty())
        cloudSettings.apiKey = newApiKey.trim().toStdString();
    cloudSettings.monthlyRequestLimit = juce::jlimit (0, agent::cloud::CloudSettings::maxMonthlyRequestLimit, monthlyRequestLimit);
    saveCloudSettings();
    refreshCloudState();
}

void AppController::refreshCloudState()
{
    const auto usage = cloudUsage->read (agent::cloud::currentMonth());
    juce::String status;

    if (! cloudSettings.enabled)
        status = "Off. Your own key; sends only the sentence and track info, never audio.";
    else if (cloudSettings.apiKey.empty())
        status = "Paste your Anthropic API key to use it.";
    else
        status = "Used " + juce::String (usage.requests) + " of " + juce::String (cloudSettings.monthlyRequestLimit)
                 + " requests this month (" + juce::String (static_cast<juce::int64> (usage.inputTokens + usage.outputTokens)) + " tokens).";

    view.getWorkspaces().getAssistantPanel().setCloudState (cloudSettings.enabled, ! cloudSettings.apiKey.empty(),
                                                             cloudSettings.monthlyRequestLimit, status,
                                                             juce::String::fromUTF8 (cloudSettings.model.c_str()));
}

//==============================================================================
// MCP (M6c)

namespace
{
    juce::PropertiesFile::Options assistantSettingsOptions()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "Assistant";
       #if JUCE_LINUX
        o.folderName = ".config/AURORA";   // next to mcp.json (Linux is only a dev check)
       #else
        o.folderName = "AURORA";
       #endif
        o.filenameSuffix = "settings";
        o.osxLibrarySubFolder = "Application Support";
        return o;
    }

    constexpr const char* mcpEnabledKey = "mcpEnabled";
    constexpr const char* cloudEnabledKey = "cloudEnabled";
    constexpr const char* cloudApiKeyKey = "cloudApiKey";
    constexpr const char* cloudModelKey = "cloudModel";
    constexpr const char* cloudLimitKey = "cloudMonthlyRequestLimit";
    constexpr const char* clickEnabledKey = "metronomeEnabled";
    constexpr const char* clickGainKey = "metronomeGainDb";
    constexpr const char* clickRecordingOnlyKey = "metronomeRecordingOnly";
    constexpr const char* clickCountInKey = "metronomeCountInOneBar";
}

void AppController::saveCloudSettings()
{
    if (! cloudSettingsPersist)
        return;

    // Stored as plain text in the user's own settings folder (docs/AI_AGENT.md).
    juce::PropertiesFile settings (assistantSettingsOptions());
    settings.setValue (cloudEnabledKey, cloudSettings.enabled);
    settings.setValue (cloudApiKeyKey, juce::String::fromUTF8 (cloudSettings.apiKey.c_str()));
    settings.setValue (cloudModelKey, juce::String::fromUTF8 (cloudSettings.model.c_str()));
    settings.setValue (cloudLimitKey, cloudSettings.monthlyRequestLimit);
    if (! settings.saveIfNeeded())
        view.getWorkspaces().getAssistantPanel().showMessage ("Could not save the cloud settings ("
                                                              + settings.getFile().getFullPathName() + ")", true);
}

bool AppController::isMcpEnabled() const
{
    return mcpSocket != nullptr && mcpSocket->isRunning();
}

core::Result AppController::setMcpEnabled (bool enabled, bool remember)
{
    auto result = core::Result::ok();

    if (enabled && ! isMcpEnabled())
        result = mcpSocket->start (mcpConnectionFile);
    else if (! enabled && isMcpEnabled())
    {
        declineMcpRequest ("The user turned MCP off");
        mcpSocket->stop();
    }

    if (remember && result.wasOk())
    {
        juce::PropertiesFile settings (assistantSettingsOptions());
        settings.setValue (mcpEnabledKey, enabled);
        settings.saveIfNeeded();
    }

    refreshMcpState();

    if (result.failed())
        view.getWorkspaces().getAssistantPanel().showMessage (juce::String::fromUTF8 (result.getError().c_str()), true);

    return result;
}

void AppController::restoreAssistantSettings()
{
    juce::PropertiesFile settings (assistantSettingsOptions());
    engine::MetronomeSettings click;
    click.enabled = settings.getBoolValue (clickEnabledKey, click.enabled);
    click.gainDb = (float) settings.getDoubleValue (clickGainKey, click.gainDb);
    click.recordingOnly = settings.getBoolValue (clickRecordingOnlyKey, click.recordingOnly);
    click.countInOneBar = settings.getBoolValue (clickCountInKey, click.countInOneBar);
    (void) session.setMetronomeSettings (click);
    metronomeSettingsPersist = true;
    refreshViews();
    if (settings.getBoolValue (mcpEnabledKey, false))
        (void) setMcpEnabled (true, false);

    cloudSettings.enabled = settings.getBoolValue (cloudEnabledKey, false);
    cloudSettings.apiKey = settings.getValue (cloudApiKeyKey).trim().toStdString();
    if (const auto model = settings.getValue (cloudModelKey).trim(); model.isNotEmpty())
        cloudSettings.model = model.toStdString();
    cloudSettings.monthlyRequestLimit = juce::jlimit (0, agent::cloud::CloudSettings::maxMonthlyRequestLimit,
                                                      settings.getIntValue (cloudLimitKey, cloudSettings.monthlyRequestLimit));
    if (const auto model = juce::String::fromUTF8 (cloudSettings.model.c_str()); ! isKnownCloudModel (model))
        cloudSettings.model = agent::cloud::CloudSettings().model;

    // The monthly count lives in its own file, shared by every AURORA window.
    cloudUsage = std::make_unique<agent::cloud::CloudUsageLedger> (agent::cloud::CloudUsageLedger::defaultFile());

    cloudSettingsPersist = true;
    refreshCloudState();
}

void AppController::persistMetronomeSettings (const engine::MetronomeSettings& click)
{
    if (! metronomeSettingsPersist)
        return;   // smoke tests do not touch the user's application preferences

    juce::PropertiesFile settings (assistantSettingsOptions());
    settings.setValue (clickEnabledKey, click.enabled);
    settings.setValue (clickGainKey, (double) click.gainDb);
    settings.setValue (clickRecordingOnlyKey, click.recordingOnly);
    settings.setValue (clickCountInKey, click.countInOneBar);
    settings.saveIfNeeded();
}

core::Result AppController::setMetronomeSettings (const engine::MetronomeSettings& click)
{
    if (auto result = session.setMetronomeSettings (click); result.failed())
        return result;
    persistMetronomeSettings (click);
    refreshViews();
    return core::Result::ok();
}

void AppController::toggleMetronome()
{
    auto click = session.getMetronomeSettings();
    click.enabled = ! click.enabled;
    const auto result = setMetronomeSettings (click);
    reportResult (result, click.enabled ? "Metronome on" : "Metronome off");
}

void AppController::toggleCycle()
{
    if (session.isRecording())
    {
        view.showStatusMessage ("Finish recording before changing Cycle", true);
        return;
    }

    endMasterVolumeDrag();
    auto& settings = document.getSettingsForCommands();
    if (settings.loopEnabled)
    {
        reportResult (document.execute (std::make_unique<project::SetLoopEnabledCommand> (document, false)), "Cycle off");
        return;
    }

    std::optional<project::LoopRange> selectedRange;
    if (! settings.loopRange)
    {
        const auto selected = view.getWorkspaces().getArrangeView().getSelectedClipId();
        if (const auto audio = session.findAudioClip (selected))
            selectedRange = project::LoopRange { session.secondsToBeats (audio->startSeconds),
                                                 session.secondsToBeats (audio->startSeconds + audio->lengthSeconds) };
        else if (const auto midi = session.findMidiClip (selected))
            selectedRange = project::LoopRange { session.secondsToBeats (midi->startSeconds),
                                                 session.secondsToBeats (midi->startSeconds + midi->lengthSeconds) };

        const auto& sig = settings.timeSignature;
        const auto beatsPerBar = sig.numerator * 4.0 / std::max (1, sig.denominator);
        const auto range = project::defaultLoopRange (selectedRange, beatsPerBar);
        auto& bus = document.getCommandBus();
        auto result = bus.beginTransaction ("Set Cycle Range");
        if (result.wasOk())
            result = document.execute (std::make_unique<project::SetLoopRangeCommand> (settings, range));
        if (result.wasOk())
            result = document.execute (std::make_unique<project::SetLoopEnabledCommand> (document, true));
        if (result.wasOk())
            result = bus.commitTransaction();
        else if (bus.isInTransaction())
            bus.rollbackTransaction();
        reportResult (result, "Cycle on");
        return;
    }

    reportResult (document.execute (std::make_unique<project::SetLoopEnabledCommand> (document, true)), "Cycle on");
}

core::Result AppController::setLoopRangeFromRuler (double startBeat, double endBeat)
{
    if (session.isRecording())
        return core::Result::fail ("Finish recording before changing the cycle range");

    endMasterVolumeDrag();
    project::LoopRange range { startBeat, endBeat };
    const auto result = document.execute (std::make_unique<project::SetLoopRangeCommand> (document.getSettingsForCommands(), range));
    reportResult (result, "Cycle range changed (Ctrl+Z to undo)");
    return result;
}

void AppController::refreshMcpState()
{
    const bool on = isMcpEnabled();
    view.getWorkspaces().getAssistantPanel().setMcpState (on,
        on ? "On: AI apps connect through aurora-mcp (local only). Every change still needs your Apply."
           : "Off: no AI app can reach AURORA.");
}

juce::String AppController::getMcpClientSetup() const
{
    const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                         .getSiblingFile ("aurora-mcp")
                         .withFileExtension (juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFileExtension());

    // The usual MCP client format ("mcpServers"), e.g. Claude Desktop's claude_desktop_config.json.
    const agent::Json setup = { { "mcpServers", { { "aurora", { { "command", exe.getFullPathName().toStdString() } } } } } };
    return juce::String::fromUTF8 (setup.dump (2).c_str());
}

//==============================================================================
core::Result AppController::addTrack()
{
    return executeTrackCommand (std::make_unique<engine::AddTrackCommand> (session), "Track added");
}

core::Result AppController::deleteTrack (engine::TrackId id)
{
    return executeTrackCommand (std::make_unique<engine::DeleteTrackCommand> (session, id), "Track deleted (Ctrl+Z brings it back)");
}

core::Result AppController::setTrackMute (engine::TrackId id, bool muted)
{
    return executeTrackCommand (std::make_unique<engine::SetTrackFlagCommand> (session, id, engine::SetTrackFlagCommand::Flag::mute, muted),
                                muted ? "Track muted" : "Track unmuted");
}

core::Result AppController::setTrackSolo (engine::TrackId id, bool solo)
{
    return executeTrackCommand (std::make_unique<engine::SetTrackFlagCommand> (session, id, engine::SetTrackFlagCommand::Flag::solo, solo),
                                solo ? "Track soloed" : "Solo off");
}

core::Result AppController::setInstrument (engine::TrackId id, engine::InstrumentPreset preset)
{
    return executeTrackCommand (std::make_unique<engine::SetInstrumentCommand> (session, id, preset),
                                "Instrument changed to " + juce::String (engine::instrumentPresetName (preset)));
}

//==============================================================================
// MIDI (M3a)

namespace
{
    engine::MidiNoteInfo toEngine (const PianoRollNote& n)   { return { n.pitch, n.startBeat, n.lengthBeats, n.velocity }; }

    std::vector<engine::MidiNoteInfo> toEngine (const std::vector<PianoRollNote>& notes)
    {
        std::vector<engine::MidiNoteInfo> result;
        for (const auto& n : notes)
            result.push_back (toEngine (n));
        return result;
    }
}

core::Result AppController::addBus()
{
    return executeTrackCommand (std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::bus),
                                "Bus added. Choose it at the bottom of a track's strip to send that track to it.");
}

core::Result AppController::setTrackOutput (engine::TrackId track, engine::TrackId destination)
{
    return executeTrackCommand (std::make_unique<engine::SetTrackOutputCommand> (session, track, destination),
                                destination == 0 ? "Track goes to the master" : "Track goes to the bus");
}

core::Result AppController::addInstrumentTrack()
{
    return executeTrackCommand (std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::instrument),
                                "Instrument track added. Double-click its lane to create a MIDI clip.");
}

core::Result AppController::createMidiClip (engine::TrackId track, double seconds)
{
    const auto& sig = document.getSettings().timeSignature;
    const auto barBeats = sig.numerator * 4.0 / std::max (1, sig.denominator);
    const auto startBeat = std::max (0.0, session.secondsToBeats (std::max (0.0, seconds)));

    auto command = std::make_unique<engine::CreateMidiClipCommand> (session, track, startBeat, barBeats);
    auto* raw = command.get();
    const auto result = executeTrackCommand (std::move (command), "MIDI clip created. Double-click it to edit its notes.");
    if (result.wasOk())
    {
        openMidiClipId = raw->getClipId();
        view.getWorkspaces().getArrangeView().setSelectedClipId (openMidiClipId);
        view.getWorkspaces().getPianoRoll().setContent (makePianoRollContent());
        updateLiveMidiTrack();
    }
    return result;
}

void AppController::openMidiClip (engine::ClipId clip)
{
    if (! session.findMidiClip (clip))
        return;

    openMidiClipId = clip;
    view.getWorkspaces().getPianoRoll().setContent (makePianoRollContent());
    updateLiveMidiTrack();
    view.getWorkspaces().showWorkspace (Workspace::compose);
}

core::Result AppController::addNote (engine::ClipId clip, const PianoRollNote& note)
{
    return executeTrackCommand (std::make_unique<engine::AddNotesCommand> (session, clip, std::vector { toEngine (note) }),
                                "Note added: " + juce::MidiMessage::getMidiNoteName (note.pitch, true, true, 4));
}

core::Result AppController::changeNotes (engine::ClipId clip, const std::vector<PianoRollNote>& from, const std::vector<PianoRollNote>& to)
{
    std::vector<engine::NoteChange> changes;
    for (size_t i = 0; i < from.size() && i < to.size(); ++i)
        changes.push_back ({ toEngine (from[i]), toEngine (to[i]) });

    const bool samePlace = ! from.empty() && ! to.empty() && from[0].samePlace (to[0]);
    const bool velocity = samePlace && std::abs (from[0].lengthBeats - to[0].lengthBeats) < 1.0e-9;
    const std::string what = velocity ? "Change Velocity"
                           : samePlace ? (changes.size() == 1 ? "Resize Note" : "Resize Notes")
                                       : (changes.size() == 1 ? "Move Note" : "Move Notes");
    return executeTrackCommand (std::make_unique<engine::ChangeNotesCommand> (session, clip, std::move (changes), what),
                                juce::String (what));
}

core::Result AppController::deleteNotes (engine::ClipId clip, const std::vector<PianoRollNote>& notes)
{
    return executeTrackCommand (std::make_unique<engine::DeleteNotesCommand> (session, clip, toEngine (notes)),
                                notes.size() == 1 ? "Note deleted" : juce::String ((int) notes.size()) + " notes deleted");
}

core::Result AppController::deleteSelectedNotes()
{
    auto& pianoRoll = view.getWorkspaces().getPianoRoll();
    const auto selected = pianoRoll.getSelectedNotes();
    if (selected.empty() || pianoRoll.getContent().clipId == 0)
    {
        const auto r = core::Result::fail ("Click a note first to select it");
        view.showStatusMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
        return r;
    }
    return deleteNotes (pianoRoll.getContent().clipId, selected);
}

core::Result AppController::quantizeNotes (engine::ClipId clip, const std::vector<PianoRollNote>& notes, double gridBeats,
                                          engine::QuantizeOptions options)
{
    return executeTrackCommand (std::make_unique<engine::QuantizeNotesCommand> (session, clip, gridBeats, toEngine (notes), options),
                                notes.empty() ? "All notes quantized" : juce::String ((int) notes.size()) + " notes quantized");
}

core::Result AppController::copySelectedNotes()
{
    auto& pianoRoll = view.getWorkspaces().getPianoRoll();
    const auto& selected = pianoRoll.getSelectedNotes();
    if (selected.empty() || pianoRoll.getContent().clipId == 0)
    {
        const auto r = core::Result::fail ("Select notes to copy first (click, drag a box or Ctrl+A)");
        view.showStatusMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
        return r;
    }

    noteClipboard = engine::NoteClipboard::copy (pianoRoll.getContent().clipId, toEngine (selected));
    clipClipboard.clear();
    editClipboardKind = EditClipboardKind::notes;
    commandManager.commandStatusChanged();
    view.showStatusMessage (juce::String ((int) selected.size()) + (selected.size() == 1 ? " note copied" : " notes copied"));
    return core::Result::ok();
}

core::Result AppController::cutSelectedNotes()
{
    const auto previousNotes = noteClipboard;
    const auto previousClips = clipClipboard;
    const auto previousKind = editClipboardKind;
    if (const auto r = copySelectedNotes(); r.failed())
        return r;
    const auto result = deleteSelectedNotes();
    if (result.failed())
    {
        // Nothing was cut (e.g. while recording): keep what was copied before.
        noteClipboard = previousNotes;
        clipClipboard = previousClips;
        editClipboardKind = previousKind;
        commandManager.commandStatusChanged();
    }
    return result;
}

core::Result AppController::pasteNotes()
{
    auto& pianoRoll = view.getWorkspaces().getPianoRoll();
    const auto clip = session.findMidiClip (pianoRoll.getContent().clipId);
    if (noteClipboard.empty() || ! clip)
    {
        const auto r = core::Result::fail (noteClipboard.empty() ? "Nothing to paste: copy notes first (Ctrl+C)"
                                                                 : "Open a MIDI clip to paste into (double-click it)");
        view.showStatusMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
        return r;
    }

    // Content beat of the playback position; content beat 0 is at project beat startBeat - contentStartBeat.
    const auto origin = clip->startBeat - clip->contentStartBeat;
    const auto playhead = session.secondsToBeats (session.getPositionSeconds()) - origin;
    double at = 0.0;
    if (playhead >= clip->contentStartBeat - 1.0e-9 && playhead < clip->contentStartBeat + clip->lengthBeats)
        at = pianoRoll.snapBeat (playhead);
    else if (noteClipboard.sourceClip == clip->clipId)
        at = noteClipboard.sourceEndBeat;
    else
        at = clip->contentStartBeat;
    at = std::max (0.0, at);

    const auto notes = noteClipboard.placedAt (at);
    const auto result = executeTrackCommand (std::make_unique<engine::AddNotesCommand> (session, clip->clipId, notes),
                                             juce::String ((int) notes.size()) + (notes.size() == 1 ? " note pasted" : " notes pasted"));
    if (result.wasOk())
    {
        std::vector<PianoRollNote> pasted;
        for (const auto& n : notes)
            pasted.push_back ({ n.pitch, n.startBeat, n.lengthBeats, n.velocity });
        pianoRoll.setSelectedNotes (pasted);
    }
    else
    {
        view.showStatusMessage ("Cannot paste here: " + juce::String::fromUTF8 (result.getError().c_str()), true);
    }
    return result;
}

void AppController::previewNote (int pitch, int velocity)
{
    if (session.isRecording())
        return;

    auto trackId = engine::TrackId {};
    if (const auto clip = session.findMidiClip (openMidiClipId))
        trackId = clip->trackId;
    else
        for (const auto& track : session.getAudioTracks())
            if (track.instrument)
            {
                trackId = track.trackId;
                break;
            }

    if (trackId != 0)
        (void) session.startNotePreview (trackId, pitch, velocity);
}

void AppController::stopNotePreview()
{
    session.stopNotePreview();
}

//==============================================================================
core::Result AppController::moveClip (engine::ClipId clip, engine::TrackId track, double start)
{
    return executeTrackCommand (std::make_unique<engine::MoveClipCommand> (session, clip, track, start), "Clip moved");
}

core::Result AppController::trimClip (engine::ClipId clip, double start, double length)
{
    return executeTrackCommand (std::make_unique<engine::TrimClipCommand> (session, clip, start, length), "Clip trimmed");
}

core::Result AppController::deleteSelectedClip()
{
    const auto selected = view.getWorkspaces().getArrangeView().getSelectedClipIds();
    if (selected.empty())
    {
        const auto r = core::Result::fail ("Click a clip first to select it");
        view.showStatusMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
        return r;
    }

    std::vector<std::unique_ptr<commands::Command>> edits;
    for (const auto id : selected)
        edits.push_back (std::make_unique<engine::DeleteClipCommand> (session, id));

    return transactClipCommands (selected.size() == 1 ? "Delete Clip" : "Delete Clips", std::move (edits),
                                 selected.size() == 1 ? "Clip deleted (Ctrl+Z brings it back)"
                                                     : juce::String ((int) selected.size()) + " clips deleted (Ctrl+Z brings them back)");
}

core::Result AppController::transactClipCommands (const std::string& description,
                                                   std::vector<std::unique_ptr<commands::Command>> edits,
                                                   const juce::String& successMessage)
{
    if (session.isRecording())
    {
        const auto result = core::Result::fail ("Stop recording first (R or Space)");
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        return result;
    }

    capturePluginWindowEdits();
    endMasterVolumeDrag();
    auto& bus = document.getCommandBus();
    auto result = bus.beginTransaction (description);
    for (auto& command : edits)
        if (result.wasOk())
            result = document.execute (std::move (command));

    if (result.wasOk())
        result = bus.commitTransaction();
    else if (bus.isInTransaction())
        bus.rollbackTransaction();

    refreshViews();
    reportResult (result, successMessage);
    return result;
}

core::Result AppController::moveClips (std::vector<ClipMoveRequest> moves)
{
    if (moves.empty())
        return core::Result::ok();

    std::vector<std::unique_ptr<commands::Command>> edits;
    edits.reserve (moves.size());
    for (const auto& move : moves)
        edits.push_back (std::make_unique<engine::MoveClipCommand> (session, move.clipId, move.trackId, move.startSeconds));
    return transactClipCommands (moves.size() == 1 ? "Move Clip" : "Move Clips", std::move (edits),
                                 moves.size() == 1 ? "Clip moved" : juce::String ((int) moves.size()) + " clips moved");
}

core::Result AppController::copySelection()
{
    const auto workspace = view.getWorkspaces().getCurrentWorkspace();
    if (workspace == Workspace::compose)
    {
        return copySelectedNotes();
    }

    if (workspace != Workspace::arrange)
        return core::Result::fail ("Select notes in Compose or clips in Arrange first");

    const auto& arrange = view.getWorkspaces().getArrangeView();
    const auto& selected = arrange.getSelectedClipIds();
    if (selected.empty())
    {
        const auto result = core::Result::fail ("Select one or more clips first");
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        return result;
    }

    std::vector<ClipboardClip> copied;
    for (const auto id : selected)
    {
        const auto snapshot = session.snapshotClip (id);
        if (snapshot.isEmpty())
        {
            const auto result = core::Result::fail ("A selected clip no longer exists");
            view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
            return result;
        }
        if (const auto audio = session.findAudioClip (id))
            copied.push_back ({ snapshot, audio->trackId, audio->startSeconds, audio->lengthSeconds });
        else if (const auto midi = session.findMidiClip (id))
            copied.push_back ({ snapshot, midi->trackId, midi->startSeconds, midi->lengthSeconds });
    }

    if (copied.size() != selected.size())
    {
        const auto result = core::Result::fail ("A selected clip is not supported by the clipboard");
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        return result;
    }

    clipClipboard = std::move (copied);
    noteClipboard = {};
    editClipboardKind = EditClipboardKind::clips;
    commandManager.commandStatusChanged();
    view.showStatusMessage ("Copied " + juce::String ((int) clipClipboard.size()) + " clips");
    return core::Result::ok();
}

core::Result AppController::cutSelection()
{
    const auto workspace = view.getWorkspaces().getCurrentWorkspace();
    if (workspace == Workspace::compose)
    {
        return cutSelectedNotes();
    }

    if (workspace != Workspace::arrange)
        return core::Result::fail ("Select notes in Compose or clips in Arrange first");

    const auto& arrange = view.getWorkspaces().getArrangeView();
    const auto selected = arrange.getSelectedClipIds();
    if (selected.empty())
    {
        const auto result = core::Result::fail ("Select one or more clips first");
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        return result;
    }

    std::vector<ClipboardClip> clipboard;
    std::vector<std::unique_ptr<commands::Command>> edits;
    for (const auto id : selected)
    {
        const auto snapshot = session.snapshotClip (id);
        if (snapshot.isEmpty())
        {
            const auto result = core::Result::fail ("A selected clip no longer exists");
            view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
            return result;
        }
        if (const auto audio = session.findAudioClip (id))
            clipboard.push_back ({ snapshot, audio->trackId, audio->startSeconds, audio->lengthSeconds });
        else if (const auto midi = session.findMidiClip (id))
            clipboard.push_back ({ snapshot, midi->trackId, midi->startSeconds, midi->lengthSeconds });
        edits.push_back (std::make_unique<engine::DeleteClipCommand> (session, id));
    }

    const auto result = transactClipCommands (selected.size() == 1 ? "Cut Clip" : "Cut Clips", std::move (edits),
                                              selected.size() == 1 ? "Clip cut" : juce::String ((int) selected.size()) + " clips cut");
    if (result.wasOk())
    {
        clipClipboard = std::move (clipboard);
        noteClipboard = {};
        editClipboardKind = EditClipboardKind::clips;
        commandManager.commandStatusChanged();
    }
    return result;
}

core::Result AppController::pasteClipboard()
{
    if (editClipboardKind == EditClipboardKind::empty)
    {
        const auto result = core::Result::fail ("The AURORA clipboard is empty");
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        return result;
    }

    if (editClipboardKind == EditClipboardKind::notes)
    {
        if (view.getWorkspaces().getCurrentWorkspace() != Workspace::compose)
        {
            const auto result = core::Result::fail ("The clipboard contains notes; switch to Compose to paste them");
            view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
            return result;
        }

        return pasteNotes();
    }

    if (view.getWorkspaces().getCurrentWorkspace() != Workspace::arrange)
    {
        const auto result = core::Result::fail ("The clipboard contains clips; switch to Arrange to paste them");
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        return result;
    }

    if (clipClipboard.empty())
        return core::Result::fail ("The AURORA clipboard is empty");

    const auto first = std::min_element (clipClipboard.begin(), clipClipboard.end(),
                                         [] (const auto& a, const auto& b) { return a.startSeconds < b.startSeconds; })->startSeconds;
    const auto playhead = session.getPositionSeconds();
    std::vector<std::unique_ptr<commands::Command>> edits;
    std::vector<engine::DuplicateClipCommand*> duplicateCommands;
    for (const auto& item : clipClipboard)
    {
        auto command = std::make_unique<engine::DuplicateClipCommand> (session, item.snapshot, item.trackId,
                                                                       playhead + item.startSeconds - first, "Paste Clip");
        duplicateCommands.push_back (command.get());
        edits.push_back (std::move (command));
    }

    const auto result = transactClipCommands (clipClipboard.size() == 1 ? "Paste Clip" : "Paste Clips",
                                              std::move (edits), "Pasted " + juce::String ((int) clipClipboard.size()) + " clips");
    if (result.wasOk())
    {
        std::vector<juce::uint64> selected;
        for (const auto* command : duplicateCommands)
            selected.push_back (command->getCreatedClipId());
        view.getWorkspaces().getArrangeView().setSelectedClipIds (std::move (selected));
    }
    return result;
}

core::Result AppController::duplicateSelection()
{
    if (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose)
    {
        auto& roll = view.getWorkspaces().getPianoRoll();
        const auto clipId = roll.getContent().clipId;
        const auto selected = roll.getSelectedNotes();
        if (clipId == 0 || selected.empty())
        {
            const auto result = core::Result::fail ("Select one or more notes first");
            view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
            return result;
        }

        const auto first = std::min_element (selected.begin(), selected.end(),
                                             [] (const auto& a, const auto& b) { return a.startBeat < b.startBeat; })->startBeat;
        double end = first;
        for (const auto& note : selected)
            end = std::max (end, note.startBeat + note.lengthBeats);
        const auto shift = end - first;
        auto repeated = selected;
        for (auto& note : repeated)
            note.startBeat += shift;

        const auto result = executeTrackCommand (std::make_unique<engine::AddNotesCommand> (session, clipId, toEngine (repeated)),
                                                 "Duplicated " + juce::String ((int) repeated.size()) + " notes");
        if (result.wasOk())
            roll.setSelectedNotes (std::move (repeated));
        return result;
    }

    if (view.getWorkspaces().getCurrentWorkspace() != Workspace::arrange)
        return core::Result::fail ("Select notes in Compose or clips in Arrange first");

    auto& arrange = view.getWorkspaces().getArrangeView();
    const auto selected = arrange.getSelectedClipIds();
    if (selected.empty())
    {
        const auto result = core::Result::fail ("Select one or more clips first");
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        return result;
    }

    std::vector<ClipboardClip> originals;
    double first = std::numeric_limits<double>::max(), end = 0.0;
    for (const auto id : selected)
    {
        const auto snapshot = session.snapshotClip (id);
        if (const auto audio = session.findAudioClip (id))
            originals.push_back ({ snapshot, audio->trackId, audio->startSeconds, audio->lengthSeconds });
        else if (const auto midi = session.findMidiClip (id))
            originals.push_back ({ snapshot, midi->trackId, midi->startSeconds, midi->lengthSeconds });
        else
        {
            const auto result = core::Result::fail ("A selected clip no longer exists");
            view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
            return result;
        }
        first = std::min (first, originals.back().startSeconds);
        end = std::max (end, originals.back().startSeconds + originals.back().lengthSeconds);
    }

    const auto shift = end - first;
    std::vector<std::unique_ptr<commands::Command>> edits;
    std::vector<engine::DuplicateClipCommand*> duplicateCommands;
    for (const auto& item : originals)
    {
        auto command = std::make_unique<engine::DuplicateClipCommand> (session, item.snapshot, item.trackId,
                                                                       item.startSeconds + shift, "Duplicate Clip");
        duplicateCommands.push_back (command.get());
        edits.push_back (std::move (command));
    }

    const auto result = transactClipCommands (selected.size() == 1 ? "Duplicate Clip" : "Duplicate Clips",
                                              std::move (edits), "Duplicated " + juce::String ((int) originals.size()) + " clips");
    if (result.wasOk())
    {
        std::vector<juce::uint64> copies;
        for (const auto* command : duplicateCommands)
            copies.push_back (command->getCreatedClipId());
        arrange.setSelectedClipIds (std::move (copies));
    }
    return result;
}

void AppController::clearSelection()
{
    if (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose)
        view.getWorkspaces().getPianoRoll().setSelectedNotes ({});
    else if (view.getWorkspaces().getCurrentWorkspace() == Workspace::arrange)
        view.getWorkspaces().getArrangeView().clearSelection();
}

core::Result AppController::splitAtPlayhead()
{
    const auto at = session.getPositionSeconds();
    const auto inside = [at] (const auto& c)
    {
        return at >= c.startSeconds + engine::EditSession::minClipSeconds
            && at <= c.startSeconds + c.lengthSeconds - engine::EditSession::minClipSeconds;
    };

    std::vector<engine::ClipId> toSplit;
    const auto selected = view.getWorkspaces().getArrangeView().getSelectedClipId();
    const auto selectedAudio = session.findAudioClip (selected);
    const auto selectedMidi = session.findMidiClip (selected);
    if ((selectedAudio && inside (*selectedAudio)) || (selectedMidi && inside (*selectedMidi)))
    {
        toSplit.push_back (selected);
    }
    else
    {
        for (const auto& c : session.getAudioClips())
            if (inside (c))
                toSplit.push_back (c.clipId);
        for (const auto& c : session.getMidiClips())
            if (inside (c))
                toSplit.push_back (c.clipId);
    }

    if (toSplit.empty())
    {
        const auto r = core::Result::fail ("No clip under the playback position to split");
        view.showStatusMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
        return r;
    }

    if (toSplit.size() == 1)
        return executeTrackCommand (std::make_unique<engine::SplitClipCommand> (session, toSplit.front(), at), "Clip split");

    if (session.isRecording())
        return executeTrackCommand ({}, {});   // reports "stop recording first"

    endMasterVolumeDrag();
    auto& bus = document.getCommandBus();
    auto result = bus.beginTransaction ("Split Clips");
    for (auto id : toSplit)
        if (result.wasOk())
            result = document.execute (std::make_unique<engine::SplitClipCommand> (session, id, at));

    if (result.wasOk())
        result = bus.commitTransaction();
    else if (bus.isInTransaction())
        bus.rollbackTransaction();

    refreshViews();
    reportResult (result, juce::String ((int) toSplit.size()) + " clips split");
    return result;
}

core::Result AppController::importFiles (const juce::StringArray& paths, engine::TrackId track, double start)
{
    // A single dropped MIDI file adds its own instrument tracks (M3c).
    if (paths.size() == 1 && juce::File (paths[0]).hasFileExtension ("mid;midi"))
        return importMidiFile (juce::File (paths[0]), start);

    if (paths.isEmpty())
        return core::Result::ok();

    if (session.isRecording())
        return executeTrackCommand ({}, {});   // reports "stop recording first"

    juce::String dropReason;
    if (track != 0)
        for (const auto& target : session.getAudioTracks())
            if (target.trackId == track && (target.instrument || target.bus))
            {
                dropReason = target.instrument
                    ? "Audio was dropped on an instrument track. A new audio track was created because instrument tracks play MIDI."
                    : "Audio was dropped on a bus. A new audio track was created because buses are routing destinations.";
                track = 0;
                break;
            }

    bool containsMp3 = false;
    juce::String firstMp3Name;
    for (const auto& path : paths)
        if (juce::File (path).hasFileExtension ("mp3"))
        {
            containsMp3 = true;
            if (firstMp3Name.isEmpty())
                firstMp3Name = juce::File (path).getFileName();
        }

    if (containsMp3)
    {
        if (mp3DecodeThread != nullptr)
        {
            const auto error = core::Result::fail ("An audio file is already being decoded");
            view.showStatusMessage (juce::String::fromUTF8 (error.getError().c_str()), true);
            return error;
        }

        endMasterVolumeDrag();
        const auto generation = projectGeneration;
        const auto completionMessage = ! dropReason.isEmpty() ? dropReason
            : paths.size() == 1 ? "Imported " + firstMp3Name + " as WAV"
                                : "Imported " + juce::String (paths.size()) + " audio files";
        view.showStatusMessage ("Decoding " + firstMp3Name + "…");
        mp3DecodeThread = std::make_unique<Mp3DecodeThread> (
            paths, session.getRecordingFolder(),
            [this, token = alive, generation, track, start, completionMessage] (juce::StringArray decodedPaths, juce::String error)
            {
                juce::MessageManager::callAsync (
                    [this, token, generation, track, start, completionMessage,
                     decodedPaths = std::move (decodedPaths), error = std::move (error)] () mutable
                    {
                        if (! token->load (std::memory_order_relaxed))
                            return;

                        auto completedThread = std::move (mp3DecodeThread);
                        if (generation != projectGeneration)
                            return;   // project changed during decoding; discard the generated WAVs

                        if (error.isNotEmpty())
                        {
                            view.showStatusMessage (error, true);
                            return;
                        }

                        const auto result = importFilesNow (decodedPaths, track, start, completionMessage);
                        if (result.wasOk() && completedThread != nullptr)
                            completedThread->preserveOutputs();
                    });
            });
        mp3DecodeThread->startThread();
        return core::Result::ok();
    }

    return importFilesNow (paths, track, start, dropReason);
}

core::Result AppController::importFilesNow (const juce::StringArray& paths, engine::TrackId track, double start,
                                             const juce::String& successMessage)
{
    if (paths.isEmpty())
        return core::Result::ok();
    if (session.isRecording())
        return executeTrackCommand ({}, {});   // reports "stop recording first"

    endMasterVolumeDrag();
    auto& bus = document.getCommandBus();
    auto result = bus.beginTransaction (paths.size() == 1 ? "Import Audio \"" + juce::File (paths[0]).getFileName().toStdString() + "\""
                                                          : std::string ("Import Audio"));
    const bool opened = result.wasOk();
    auto position = std::max (0.0, start);

    for (const auto& path : paths)
    {
        if (result.failed())
            break;

        auto command = std::make_unique<engine::ImportAudioClipCommand> (session, juce::File (path), position, track);
        auto* raw = command.get();
        result = document.execute (std::move (command));

        // On one track the files go one after another.
        if (result.wasOk() && track != 0)
            if (const auto clip = session.findAudioClip (raw->getClipId()))
                position = clip->startSeconds + clip->lengthSeconds;
    }

    if (result.wasOk())
        result = bus.commitTransaction();
    else if (opened && bus.isInTransaction())
        bus.rollbackTransaction();

    refreshViews();
    reportResult (result, successMessage.isNotEmpty() ? successMessage
                                                      : paths.size() == 1 ? "Imported " + juce::File (paths[0]).getFileName()
                                                                          : "Imported " + juce::String (paths.size()) + " files");
    return result;
}

//==============================================================================
core::Result AppController::setTempoChanges (std::vector<project::TempoChange> changes, const juce::String& description)
{
    finishPendingEdit();
    if (session.isRecording())
    {
        const auto refused = core::Result::fail ("Stop recording before changing the tempo");
        reportResult (refused, {});
        return refused;
    }

    const auto result = document.execute (std::make_unique<project::SetTempoChangesCommand> (
        document.getSettingsForCommands(), std::move (changes), description.toStdString()));
    reportResult (result, description);
    refreshViews();
    return result;
}

core::Result AppController::addTempoChange (double beat, double bpm)
{
    auto changes = document.getSettings().tempoChanges;
    changes.push_back ({ beat, bpm });
    std::sort (changes.begin(), changes.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; });
    return setTempoChanges (std::move (changes), "Add Tempo Change");
}

core::Result AppController::changeTempoChange (int index, double bpm)
{
    auto changes = document.getSettings().tempoChanges;
    if (index < 0 || index >= (int) changes.size())
        return core::Result::fail ("No such tempo change");
    changes[(size_t) index].bpm = bpm;
    return setTempoChanges (std::move (changes), "Change Tempo");
}

core::Result AppController::deleteTempoChange (int index)
{
    auto changes = document.getSettings().tempoChanges;
    if (index < 0 || index >= (int) changes.size())
        return core::Result::fail ("No such tempo change");
    changes.erase (changes.begin() + index);
    return setTempoChanges (std::move (changes), "Delete Tempo Change");
}

void AppController::askForTempo (const juce::String& title, double initialBpm, std::function<void (double)> done)
{
    if (suppressDialogs)
        return;   // smoke test: it calls addTempoChange() and friends directly

    auto* window = new juce::AlertWindow (title, "Tempo in BPM (" + juce::String (project::formatTempo (project::limits::minTempoBpm))
                                                     + " to " + juce::String (project::formatTempo (project::limits::maxTempoBpm)) + "):",
                                          juce::MessageBoxIconType::NoIcon, &view);
    window->addTextEditor ("bpm", juce::String (project::formatTempo (initialBpm)));
    window->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create ([this, window, done] (int button)
    {
        const auto text = window->getTextEditorContents ("bpm").trim();
        if (button != 1)
            return;
        if (text.isEmpty() || ! text.containsOnly ("0123456789.") || text.indexOfChar ('.') != text.lastIndexOfChar ('.'))
        {
            view.showStatusMessage ("Tempo must be a number", true);
            return;
        }
        done (text.getDoubleValue());
    }), true);   // deleted when dismissed
}

//==============================================================================
// M5b: tempo / key analysis.

std::optional<analysis::AudioSourceRange> AppController::getClipSourceRange (engine::ClipId clip) const
{
    for (const auto& c : session.getAudioClips())
        if (c.clipId == clip)
            return analysis::AudioSourceRange { c.sourceFileUtf8, c.offsetSeconds, c.lengthSeconds };
    return std::nullopt;
}

bool AppController::analyseClip (engine::ClipId clip)
{
    const auto range = getClipSourceRange (clip);
    if (! range.has_value())
    {
        view.showStatusMessage ("Only audio clips can be analysed", true);
        return false;
    }

    if (! analyser->request (clip, *range))
        return false;

    view.showStatusMessage ("Analysing tempo and key... (you can keep working)");
    return true;
}

int AppController::analyseAllClips()
{
    int started = 0;
    for (const auto& c : session.getAudioClips())
        if (analysisStore.get (c.clipId, { c.sourceFileUtf8, c.offsetSeconds, c.lengthSeconds }).state
              == analysis::ClipAnalysisState::notAnalysed
            && analyser->request (c.clipId, { c.sourceFileUtf8, c.offsetSeconds, c.lengthSeconds }))
            ++started;

    view.showStatusMessage (started > 0 ? "Analysing " + juce::String (started) + " clip(s)... (you can keep working)"
                                        : juce::String ("Every audio clip is already analysed"));
    return started;
}

void AppController::analyseSelectedOrAllClips()
{
    view.getWorkspaces().showWorkspace (Workspace::aiStudio);

    const auto selected = view.getWorkspaces().getArrangeView().getSelectedClipId();
    if (selected != 0 && getClipSourceRange (selected).has_value())
        (void) analyseClip (selected);
    else
        (void) analyseAllClips();
}

analysis::ClipAnalysis AppController::getClipAnalysis (engine::ClipId clip) const
{
    const auto range = getClipSourceRange (clip);
    return range.has_value() ? analysisStore.get (clip, *range) : analysis::ClipAnalysis {};
}

core::Result AppController::useAnalysedTempo (double bpm)
{
    if (juce::exactlyEqual (bpm, document.getSettings().tempoBpm))
    {
        view.showStatusMessage ("The project tempo is already " + juce::String (bpm, 1) + " BPM");
        return core::Result::ok();
    }

    return executeTrackCommand (std::make_unique<project::SetTempoCommand> (document.getSettingsForCommands(), bpm),
                                "Project tempo set to " + juce::String (bpm, 1) + " BPM (Ctrl+Z undoes it)");
}

int AppController::deliverAnalysisResults()
{
    const int delivered = analyser->deliverFinished();
    if (delivered > 0 && ! analyser->isBusy())
        view.showStatusMessage ("Analysis finished: see AI Studio");
    return delivered;
}

bool AppController::isAnalysing() const
{
    return analyser->isBusy();
}

void AppController::refreshAnalysisPanel()
{
    AnalysisContent content;
    content.projectTempoBpm = document.getSettings().tempoBpm;
    content.selectedClipId = view.getWorkspaces().getArrangeView().getSelectedClipId();

    std::map<engine::TrackId, juce::String> trackNames;
    for (const auto& t : session.getAudioTracks())
        trackNames[t.trackId] = juce::String::fromUTF8 (t.name.c_str());

    auto clips = session.getAudioClips();
    std::stable_sort (clips.begin(), clips.end(), [] (const auto& a, const auto& b)
    {
        return a.trackIndex != b.trackIndex ? a.trackIndex < b.trackIndex : a.startSeconds < b.startSeconds;
    });

    for (const auto& c : clips)
    {
        AnalysisRow row;
        row.clipId = c.clipId;
        row.clipName = juce::String::fromUTF8 (c.name.c_str());
        row.trackName = trackNames[c.trackId];
        row.lengthSeconds = c.lengthSeconds;
        row.analysis = analysisStore.get (c.clipId, { c.sourceFileUtf8, c.offsetSeconds, c.lengthSeconds });
        content.rows.push_back (std::move (row));
    }

    view.getWorkspaces().getAIStudio().getAnalysisPanel().setContent (std::move (content));
}

void AppController::setTempoFromText (const juce::String& text)
{
    const auto trimmed = text.trim();
    const bool numeric = trimmed.isNotEmpty()
                      && trimmed.containsOnly ("0123456789.")
                      && trimmed.indexOfChar ('.') == trimmed.lastIndexOfChar ('.');

    // Entering the tempo that is already set (e.g. "120.0" for 120) changes
    // nothing, so it must not create an undo step or mark the project as changed.
    if (numeric && juce::exactlyEqual (trimmed.getDoubleValue(), document.getSettings().tempoBpm))
    {
        refreshViews();
        return;
    }

    core::Result result = numeric
        ? document.execute (std::make_unique<project::SetTempoCommand> (document.getSettingsForCommands(),
                                                                        trimmed.getDoubleValue()))
        : core::Result::fail ("Tempo must be a number");

    if (result.failed())
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);

    refreshViews();   // shows the current tempo again if the edit was rejected
}

core::Result AppController::setMasterVolume (float db)
{
    if (std::abs (db - session.getMasterVolumeDb()) < 0.01f)
        return core::Result::ok();   // no change: no undo step

    const auto result = document.execute (std::make_unique<engine::SetMasterVolumeCommand> (session, db));
    if (result.failed())
    {
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        if (! document.getCommandBus().isInTransaction())
            masterDragOpen = false;   // the bus rolled the drag back and closed it
    }

    if (! masterDragOpen)
        refreshViews();   // during a drag the fader already shows the value
    return result;
}

void AppController::finishPendingEdit()
{
    capturePluginWindowEdits();
    endMasterVolumeDrag();
    session.stopNotePreview();

    if (session.isRecording())
        (void) finishRecording();
}

bool AppController::isRecording() const
{
    return session.isRecording();
}

core::Result AppController::setMidiKeyboardInput (const std::string& inputId)
{
    const auto result = session.setLiveMidiInput (inputId);
    if (result.wasOk())
    {
        updateLiveMidiTrack();
        juce::String name = "off";
        for (const auto& i : session.getMidiInputs())
            if (i.id == inputId)
                name = juce::String::fromUTF8 (i.name.c_str());
        view.showStatusMessage ("MIDI keyboard: " + name);
    }
    else
    {
        reportResult (result, {});
    }
    menuItemsChanged();
    return result;
}

void AppController::updateLiveMidiTrack()
{
    engine::TrackId track = 0;
    if (auto clip = session.findMidiClip (openMidiClipId))
        track = clip->trackId;
    else
        for (const auto& t : session.getAudioTracks())
            if (t.instrument)
            {
                track = t.trackId;
                break;
            }

    if (track != session.getLiveMidiTrack())
        (void) session.setLiveMidiTrack (track);   // only instrument tracks: cannot fail here
}

void AppController::setRecordingInput (int index)
{
    recordingInput = std::max (0, index);
    menuItemsChanged();
}

void AppController::updateRecordingFolder()
{
    // A saved project records straight into its audio folder (Save then keeps
    // the files where they are); an unsaved one into Documents/AURORA/Recordings,
    // and Save copies the takes into the project.
    const auto folder = document.hasFile()
        ? toFile (*document.getFolder()).getChildFile (engine::EditSession::audioFolderName)
        : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("AURORA").getChildFile ("Recordings");
    session.setRecordingFolder (folder);
}

core::Result AppController::toggleRecording()
{
    if (session.isRecording())
        return finishRecording();

    endMasterVolumeDrag();

    const auto inputs = session.getAudioInputs();
    if (inputs.empty())
    {
        const auto r = core::Result::fail ("No audio input. Turn on an input in File > Audio Settings, then try again.");
        reportResult (r, {});
        return r;
    }

    if (recordingInput >= (int) inputs.size())
        recordingInput = 0;

    updateRecordingFolder();
    const bool cycleWasEnabled = document.getSettings().loopEnabled;
    if (cycleWasEnabled)
        session.setLoopingForPlayback (false);
    const auto result = session.startRecording (recordingInput);
    if (result.failed() && cycleWasEnabled)
        session.applySettings (document.getSettings());
    refreshViews();
    const auto recordingStatus = "Recording from " + juce::String::fromUTF8 (inputs[(size_t) recordingInput].name.c_str())
                               + (cycleWasEnabled ? "... Cycle is temporarily disabled while recording. (R or Space to stop)"
                                                  : "... (R or Space to stop)");
    reportResult (result, recordingStatus);
    return result;
}

core::Result AppController::finishRecording()
{
    const auto takes = session.stopRecording();
    session.applySettings (document.getSettings()); // restore the saved cycle and click state after recording/count-in
    if (takes.empty())
    {
        refreshViews();
        view.showStatusMessage ("Recording stopped; nothing was recorded", true);
        return core::Result::ok();
    }

    // All takes of one recording are one undo step.
    auto& bus = document.getCommandBus();
    auto result = bus.beginTransaction ("Record");
    for (const auto& take : takes)
    {
        if (result.failed())
            break;
        result = document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, take.file, take.startSeconds));
    }

    if (result.wasOk())
        result = bus.commitTransaction();
    else if (bus.isInTransaction())
        bus.rollbackTransaction();

    refreshViews();
    reportResult (result, "Recorded " + takes.front().file.getFileName() + " (Ctrl+Z removes it)");
    return result;
}

void AppController::beginMasterVolumeDrag()
{
    beginFaderDrag ("Set Master Volume");
}

void AppController::beginFaderDrag (const std::string& description)
{
    auto& bus = document.getCommandBus();
    if (masterDragOpen || bus.isInTransaction() || session.isRecording())
        return;

    masterDragOpen = bus.beginTransaction (description).wasOk();
}

core::Result AppController::setTrackVolume (engine::TrackId track, float db)
{
    for (const auto& t : session.getAudioTracks())
        if (t.trackId == track && std::abs (t.volumeDb - db) < 0.01f)
            return core::Result::ok();   // no change: no undo step

    const auto result = document.execute (std::make_unique<engine::SetTrackVolumeCommand> (session, track, db));
    if (result.failed())
    {
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        if (! document.getCommandBus().isInTransaction())
            masterDragOpen = false;
    }
    if (! masterDragOpen)
        refreshViews();
    return result;
}

core::Result AppController::setTrackPan (engine::TrackId track, float pan)
{
    for (const auto& t : session.getAudioTracks())
        if (t.trackId == track && std::abs (t.pan - pan) < 0.001f)
            return core::Result::ok();

    const auto result = document.execute (std::make_unique<engine::SetTrackPanCommand> (session, track, pan));
    if (result.failed())
    {
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        if (! document.getCommandBus().isInTransaction())
            masterDragOpen = false;
    }
    if (! masterDragOpen)
        refreshViews();
    return result;
}

core::Result AppController::addEffect (engine::TrackId track, engine::EffectKind kind)
{
    auto command = std::make_unique<engine::AddEffectCommand> (session, track, kind);
    auto* raw = command.get();
    const auto result = executeTrackCommand (std::move (command), juce::String (engine::getEffectKindName (kind)) + " added");
    if (result.wasOk())
        view.getWorkspaces().getMixView().selectEffect (track, raw->getEffectId());
    return result;
}

core::Result AppController::addPluginEffect (engine::TrackId track, const juce::String& pluginId)
{
    auto command = std::make_unique<engine::AddEffectCommand> (session, track, pluginId.toStdString());
    auto* raw = command.get();
    const auto name = juce::String::fromUTF8 (command->getDescription().c_str()).fromFirstOccurrenceOf ("Add ", false, false);
    const auto result = executeTrackCommand (std::move (command), name + " added");
    if (result.wasOk())
        view.getWorkspaces().getMixView().selectEffect (track, raw->getEffectId());
    return result;
}

core::Result AppController::openPluginWindow (engine::TrackId track, engine::EffectId effect)
{
    capturePluginWindowEdits();
    const auto result = session.showEffectWindow (track, effect);
    if (result.failed())
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
    else
        pluginWindowStates[{ track, effect }] = session.getPluginState (track, effect);
    return result;
}

void AppController::capturePluginWindowEdits()
{
    if (pluginWindowStates.empty() || session.isRecording())
        return;
    auto& bus = document.getCommandBus();
    if (bus.isInTransaction())
        return;   // a knob drag: its own step; looked at again once it is committed

    // Something else changed the project since the last look (a command, undo,
    // redo): the plug-ins' states now are the new starting points, not window edits.
    const bool historyMoved = bus.getHistoryPosition() != pluginWindowCheckPosition;

    for (auto it = pluginWindowStates.begin(); it != pluginWindowStates.end();)
    {
        const auto [track, effect] = it->first;
        const auto now = session.getPluginState (track, effect);
        if (now.empty())
        {
            it = pluginWindowStates.erase (it);   // the plug-in was removed
            continue;
        }

        if (! historyMoved && now != it->second)
        {
            const auto result = document.execute (std::make_unique<engine::SetPluginStateCommand> (session, track, effect, it->second, now));
            if (result.failed())
                view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
            else
                refreshViews();
        }
        it->second = now;

        if (! session.isEffectWindowShowing (track, effect))
            it = pluginWindowStates.erase (it);   // closed: its last edits are recorded now
        else
            ++it;
    }
    pluginWindowCheckPosition = bus.getHistoryPosition();
}

void AppController::startPluginScan()
{
#if ! JUCE_PLUGINHOST_VST3
    view.showStatusMessage ("Plug-ins are not available on this device");
#else
    if (pluginScan != nullptr)
    {
        view.showStatusMessage ("Already scanning for plug-ins...");
        return;
    }

    view.showStatusMessage ("Scanning for VST3 plug-ins... (you can keep working)");
    pluginScan = std::make_unique<PluginScanThread> (session.getEngineHost(), [this, token = alive] (engine::PluginScanResult r)
    {
        juce::MessageManager::callAsync ([this, token, r]
        {
            if (! token->load (std::memory_order_relaxed))
                return;
            pluginScan.reset();
            finishPluginScan (r);
        });
    });
    pluginScan->startThread();
#endif
}

engine::PluginScanResult AppController::scanPluginsNow (const std::vector<juce::File>& folders)
{
    const auto result = session.getEngineHost().scanForPlugins (folders);
    finishPluginScan (result);
    return result;
}

void AppController::finishPluginScan (const engine::PluginScanResult& r)
{
    refreshViews();
    if (! r.error.empty())
    {
        view.showStatusMessage ("Plug-in scan stopped: " + juce::String::fromUTF8 (r.error.c_str()), true);
        return;
    }
    auto message = "Plug-in scan finished: " + juce::String (r.numPlugins) + " VST3 plug-in(s) known, "
                 + juce::String (r.numNew) + " new";
    if (! r.failedFiles.empty())
        message << ", " << (int) r.failedFiles.size() << " could not be loaded";
    view.showStatusMessage (message, ! r.failedFiles.empty());
}

core::Result AppController::removeEffect (engine::TrackId track, engine::EffectId effect)
{
    return executeTrackCommand (std::make_unique<engine::RemoveEffectCommand> (session, track, effect),
                                "Effect removed (Ctrl+Z brings it back)");
}

core::Result AppController::setEffectEnabled (engine::TrackId track, engine::EffectId effect, bool enabled)
{
    return executeTrackCommand (std::make_unique<engine::SetEffectEnabledCommand> (session, track, effect, enabled),
                                enabled ? "Effect on" : "Effect bypassed");
}

core::Result AppController::setEffectParameter (engine::TrackId track, engine::EffectId effect, const std::string& id, float value)
{
    for (const auto& fx : session.getTrackEffects (track))
        if (fx.effectId == effect)
            for (const auto& p : fx.parameters)
                if (p.id == id && std::abs (p.value - value) <= 1.0e-6f * std::max (1.0f, std::abs (p.maxValue - p.minValue)))
                    return core::Result::ok();   // no change: no undo step

    const auto result = document.execute (std::make_unique<engine::SetEffectParameterCommand> (session, track, effect, id, value));
    if (result.failed())
    {
        view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        if (! document.getCommandBus().isInTransaction())
            masterDragOpen = false;
    }
    if (! masterDragOpen)
        refreshViews();
    return result;
}

namespace
{
    juce::String automationKeyFor (engine::EffectId effect, const std::string& id)
    {
        return juce::String ((juce::int64) effect) + ":" + juce::String::fromUTF8 (id.c_str());
    }

    bool parseAutomationKey (const juce::String& key, engine::EffectId& effect, std::string& id)
    {
        const auto colon = key.indexOfChar (':');
        if (colon <= 0)
            return false;
        effect = (engine::EffectId) key.substring (0, colon).getLargeIntValue();
        id = key.substring (colon + 1).toStdString();
        return ! id.empty();
    }
}

AutomationContent AppController::makeAutomationContent()
{
    AutomationContent content;
    if (automationTrackId == 0 || session.getTrackIndex (automationTrackId) < 0)
    {
        automationTrackId = 0;   // the track is gone (deleted, undone, other project)
        return content;
    }

    content.trackId = automationTrackId;
    for (const auto& t : session.getAudioTracks())
        if (t.trackId == automationTrackId)
            content.trackName = juce::String::fromUTF8 (t.name.c_str());

    for (const auto& p : session.getAutomatableParameters (automationTrackId))
        content.parameters.push_back ({ automationKeyFor (p.effectId, p.id), juce::String::fromUTF8 (p.name.c_str()),
                                        p.minValue, p.maxValue, p.defaultValue });

    const bool known = std::any_of (content.parameters.begin(), content.parameters.end(),
                                    [this] (const AutomationContent::Parameter& p) { return p.key == automationKey; });
    if (! known)
        automationKey = "0:volume";   // e.g. its effect was removed
    content.parameterKey = automationKey;

    engine::EffectId effect = 0;
    std::string id;
    if (parseAutomationKey (automationKey, effect, id))
        for (const auto& p : session.getAutomation (automationTrackId, effect, id))
            content.points.push_back ({ p.seconds, p.value });
    return content;
}

void AppController::showAutomation (engine::TrackId track)
{
    automationTrackId = track;
    if (view.getWorkspaces().getCurrentWorkspace() != Workspace::arrange)
        view.getWorkspaces().showWorkspace (Workspace::arrange);
    refreshViews();
}

void AppController::closeAutomation()
{
    automationTrackId = 0;
    refreshViews();
}

void AppController::chooseAutomationParameter (const juce::String& key)
{
    automationKey = key;
    refreshViews();
}

core::Result AppController::setAutomation (engine::TrackId track, const juce::String& key,
                                           const std::vector<AutomationContent::Point>& points, const juce::String& description)
{
    engine::EffectId effect = 0;
    std::string id;
    if (! parseAutomationKey (key, effect, id))
        return core::Result::fail ("Unknown parameter");

    std::vector<engine::AutomationPoint> enginePoints;
    for (const auto& p : points)
        enginePoints.push_back ({ p.seconds, p.value });
    return executeTrackCommand (std::make_unique<engine::SetAutomationCommand> (session, track, effect, id, std::move (enginePoints),
                                                                                description.toStdString()),
                                description + " (Ctrl+Z undoes it)");
}

void AppController::endMasterVolumeDrag()
{
    if (! masterDragOpen)
        return;

    masterDragOpen = false;
    // A drag that ended where it started applied nothing: commitTransaction
    // then adds no undo step.
    if (const auto r = document.getCommandBus().commitTransaction(); r.failed())
        view.showStatusMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
    else
        view.showStatusMessage ("Mix changed (Ctrl+Z undoes the whole drag)");

    refreshViews();
}

core::Result AppController::exportWavFile (const juce::File& target)
{
    finishPendingEdit();

    engine::ExportOptions options;
    if (auto* device = session.getEngineHost().getAudioDeviceManager().getCurrentAudioDevice())
        if (const auto rate = device->getCurrentSampleRate(); rate > 0.0)
            options.sampleRate = rate;

    view.showStatusMessage ("Exporting " + target.getFileName() + "...");
    const auto result = session.exportWav (target, options);
    refreshViews();
    reportResult (result, "Exported " + target.getFileName() + " (" + juce::String (options.sampleRate / 1000.0, 1) + " kHz, 24 bit)");
    return result;
}

void AppController::exportWavWithChooser()
{
    if (session.getContentEndSeconds() <= 0.0)
    {
        reportResult (core::Result::fail ("The project is empty; import some audio before exporting"), {});
        return;
    }

    const auto suggested = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                               .getChildFile (juce::File::createLegalFileName (projectLabel (document)) + ".wav");

    fileChooser = std::make_unique<juce::FileChooser> ("Export WAV", suggested, "*.wav");

    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& chooser)
    {
        auto target = chooser.getResult();
        if (target == juce::File())
            return;   // cancelled

        if (! target.hasFileExtension ("wav"))
            target = target.withFileExtension ("wav");

        (void) exportWavFile (target);   // reports its own result
    });
}

core::Result AppController::importMidiFile (const juce::File& file, double startSeconds)
{
    if (session.isRecording())
        return executeTrackCommand ({}, {});   // reports "stop recording first"

    std::vector<engine::MidiFileTrack> tracks;
    engine::MidiFileInfo fileInfo;
    if (auto r = engine::readMidiFile (file, tracks, &fileInfo); r.failed())
    {
        reportResult (r, {});
        return r;
    }

    endMasterVolumeDrag();
    const bool hasExistingContent = ! session.getAudioClips().empty() || ! session.getMidiClips().empty();
    const auto projectTempoBeforeImport = document.getSettings().tempoBpm;
    const auto noteBeatScale = hasExistingContent ? projectTempoBeforeImport / fileInfo.firstTempoBpm : 1.0;

    auto& bus = document.getCommandBus();
    auto result = bus.beginTransaction ("Import MIDI \"" + file.getFileName().toStdString() + "\"");
    const bool opened = result.wasOk();   // only roll back a transaction this import opened
    engine::ClipId firstClip = 0;

    if (result.wasOk() && ! hasExistingContent)
    {
        result = document.execute (std::make_unique<project::SetTempoCommand> (document.getSettingsForCommands(),
                                                                                fileInfo.firstTempoBpm));
        if (result.wasOk())
            result = document.execute (std::make_unique<project::SetTimeSignatureCommand> (
                document.getSettingsForCommands(),
                project::TimeSignature { fileInfo.timeSignatureNumerator, fileInfo.timeSignatureDenominator }));
    }

    const auto& sig = document.getSettings().timeSignature;
    const auto barBeats = sig.numerator * 4.0 / std::max (1, sig.denominator);
    const auto tempoForPosition = hasExistingContent ? projectTempoBeforeImport : fileInfo.firstTempoBpm;
    const auto startBeat = std::floor (std::max (0.0, startSeconds) * tempoForPosition / 60.0 / barBeats + 1.0e-9) * barBeats;

    for (const auto& t : tracks)
    {
        if (result.failed())
            break;

        const auto name = t.name.empty() ? file.getFileNameWithoutExtension().toStdString() : t.name;
        auto add = std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::instrument, name);
        auto* addRaw = add.get();
        result = document.execute (std::move (add));
        if (result.failed())
            break;

        if (t.channel == 10)
        {
            result = document.execute (std::make_unique<engine::SetInstrumentCommand> (
                session, addRaw->getTrackId(), engine::InstrumentPreset::drumKit));
            if (result.failed())
                break;
        }

        double end = 0.0;
        for (const auto& n : t.notes)
            end = std::max (end, (n.startBeat + n.lengthBeats) * noteBeatScale);
        const auto length = std::max (1.0, std::ceil (end / barBeats - 1.0e-9)) * barBeats;

        auto create = std::make_unique<engine::CreateMidiClipCommand> (session, addRaw->getTrackId(), startBeat, length, name);
        auto* createRaw = create.get();
        result = document.execute (std::move (create));
        if (result.wasOk())
        {
            auto notes = t.notes;
            if (noteBeatScale != 1.0)
                for (auto& n : notes)
                {
                    n.startBeat *= noteBeatScale;
                    n.lengthBeats *= noteBeatScale;
                }
            result = document.execute (std::make_unique<engine::AddNotesCommand> (session, createRaw->getClipId(), std::move (notes)));
        }
        if (result.wasOk() && firstClip == 0)
            firstClip = createRaw->getClipId();
    }

    if (result.wasOk())
        result = bus.commitTransaction();
    else if (opened && bus.isInTransaction())
        bus.rollbackTransaction();

    if (result.wasOk())
        openMidiClipId = firstClip;

    refreshViews();
    auto successMessage = "Imported " + file.getFileName() + " (" + juce::String ((int) tracks.size())
                        + (tracks.size() == 1 ? " track)" : " tracks)");
    if (result.wasOk())
    {
        const auto usedTempo = hasExistingContent ? projectTempoBeforeImport : fileInfo.firstTempoBpm;
        successMessage += " at " + juce::String (usedTempo, 1) + " BPM";
        if (hasExistingContent)
            successMessage += " (note timing scaled from " + juce::String (fileInfo.firstTempoBpm, 1) + " BPM)";
        else
            successMessage += "; project tempo and time signature set to "
                           + juce::String (fileInfo.firstTempoBpm, 1) + " BPM, "
                           + juce::String (fileInfo.timeSignatureNumerator) + "/"
                           + juce::String (fileInfo.timeSignatureDenominator);
        if (fileInfo.tempoChangeCount > 0)
            successMessage += ". File changes tempo; notes were placed at their original times";
    }
    reportResult (result, successMessage);
    return result;
}

core::Result AppController::exportMidiFile (const juce::File& target)
{
    const auto& s = document.getSettings();
    const auto result = engine::writeMidiFile (session, target, s.tempoBpm, s.timeSignature.numerator, s.timeSignature.denominator, s.tempoChanges);
    reportResult (result, "Exported " + target.getFileName());
    return result;
}

void AppController::importMidiWithChooser()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Import MIDI file",
                                                       juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.mid;*.midi");

    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& chooser)
    {
        if (const auto file = chooser.getResult(); file != juce::File())
            (void) importMidiFile (file);   // reports its own result
    });
}

void AppController::exportMidiWithChooser()
{
    const auto suggested = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                               .getChildFile (juce::File::createLegalFileName (projectLabel (document)) + ".mid");
    fileChooser = std::make_unique<juce::FileChooser> ("Export MIDI", suggested, "*.mid");

    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this] (const juce::FileChooser& chooser)
    {
        auto target = chooser.getResult();
        if (target == juce::File())
            return;
        if (! target.hasFileExtension ("mid;midi"))
            target = target.withFileExtension ("mid");
        (void) exportMidiFile (target);
    });
}

void AppController::togglePlayStop()
{
    if (session.isRecording())
    {
        (void) finishRecording();   // Space while recording: stop and keep the take
        return;
    }

    if (session.isPlaying())
    {
        session.stop();
        view.showStatusMessage ("Stopped at " + formatPosition (session.getPositionSeconds()));
    }
    else
    {
        session.playFromStartIfAtEnd();   // at the end: start again from the top
        view.showStatusMessage (session.getNumAudioTracks() == 0 ? "Playing (the project is empty: File > Import Audio adds a clip)"
                                                                 : "Playing");
    }
    refreshViews();
}

void AppController::refreshPosition()
{
    const auto position = session.getPositionSeconds();
    view.getTransportBar().setPositionText (formatPosition (position));
    view.getWorkspaces().getArrangeView().setPlayheadSeconds (position, session.isPlaying());
}

void AppController::timerCallback()
{
    updateTransport();
    updateMeters();
    deliverAnalysisResults();

    const auto now = juce::Time::getMillisecondCounter();
    if (now - lastPluginWindowCheckMs >= 1000)
    {
        lastPluginWindowCheckMs = now;
        capturePluginWindowEdits();
    }
    if (now - lastAutosaveCheckMs >= (juce::uint32) autosaveIntervalSeconds * 1000)
    {
        lastAutosaveCheckMs = now;
        autosaveIfNeeded();
    }
}

//==============================================================================
void AppController::autosaveIfNeeded()
{
    if (autosave == nullptr || document.getCommandBus().isInTransaction() || session.isRecording())
        return;   // mid-drag: write it at the next check, once the drag is one finished step

    if (! document.hasUnsavedChanges())
    {
        if (autosaveWritten)   // everything is saved: the snapshot is no longer needed
        {
            autosave->discard();
            autosaveWritten = false;
        }
        return;
    }

    const auto position = document.getCommandBus().getHistoryPosition();
    if (autosaveWritten && position == autosavedPosition)
        return;   // nothing new since the last autosave

    if (const auto r = autosave->write (document); r.failed())
    {
        view.showStatusMessage ("Autosave failed: " + juce::String::fromUTF8 (r.getError().c_str()), true);
        return;
    }

    autosaveWritten = true;
    autosavedPosition = position;
}

void AppController::discardAutosave()
{
    if (autosave != nullptr)
        autosave->discard();
    autosaveWritten = false;
}

core::Result AppController::recoverAutosave()
{
    if (autosave == nullptr)
        return core::Result::fail ("Autosave is off");

    finishPendingEdit();
    session.stop();
    const auto result = autosave->recover (document);
    if (result.wasOk())
    {
        afterProjectReplaced();
        autosaveWritten = true;   // the slot already holds exactly this work
        autosavedPosition = document.getCommandBus().getHistoryPosition();
    }
    reportResult (result, "Restored unsaved work. Save it to keep it.");
    return result;
}

void AppController::offerRecovery()
{
    if (autosave == nullptr || ! autosave->hasRecovery())
        return;

    const auto original = autosave->getRecoveryOriginalFolder();
    const auto what = original ? "\"" + toFile (*original).getFileName() + "\"" : juce::String ("an unsaved project");

    juce::NativeMessageBox::showYesNoBox (juce::MessageBoxIconType::QuestionIcon,
                                          "Restore unsaved work?",
                                          "AURORA did not close normally last time. Restore the unsaved work on " + what + "?\n\n"
                                          "No deletes it.",
                                          &view,
                                          juce::ModalCallbackFunction::create ([this] (int yes)
    {
        if (yes != 0)
            (void) recoverAutosave();   // reports its own result
        else
            discardAutosave();
    }));
}

void AppController::updateTransport()
{
    // Stop by itself at the end of the last clip, so playback does not run on in silence.
    if (session.stopIfPastEnd())
        view.showStatusMessage ("Reached the end");

    if (session.isPlaying() != shownAsPlaying || session.isRecording() != shownAsRecording)
        refreshViews();   // also refreshes the position
    else
        refreshPosition();
}

void AppController::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // Audio device changed (Audio Settings, unplugged headphones, ...).
    view.setBuildStatus (describeStatus (session.getEngineHost()));
}

void AppController::afterProjectReplaced()
{
    ++projectGeneration;
    if (mp3DecodeThread != nullptr)
        mp3DecodeThread->requestStop();

    // ProjectDocument has already replaced the Edit's content (cleared or loaded).
    session.setPositionSeconds (0.0);
    session.applySettings (document.getSettings());
    updateRecordingFolder();
    openMidiClipId = 0;   // ids of another project mean nothing here
    editClipboardKind = EditClipboardKind::empty;
    clipClipboard.clear();
    noteClipboard = {};
    view.getWorkspaces().getArrangeView().clearSelection();
    view.getWorkspaces().getPianoRoll().setSelectedNotes ({});
    automationTrackId = 0;
    analyser->cancelAll();   // clip ids of another project mean nothing here either
    analysisStore.clear();
    refreshViews();
}

core::Result AppController::importAudioFile (const juce::File& file)
{
    juce::StringArray paths;
    paths.add (file.getFullPathName());
    return importFiles (paths, 0, 0.0);
}

void AppController::importAudioWithChooser()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Import audio file",
                                                       juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                       "*.wav;*.mp3;*.aif;*.aiff;*.flac;*.ogg");

    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& chooser)
    {
        const auto file = chooser.getResult();
        if (file == juce::File())
            return;   // cancelled

        (void) importAudioFile (file);   // reports its own result; MP3 decoding is asynchronous
    });
}

void AppController::openAudioSettings()
{
    showAudioSettings (session.getEngineHost().getAudioDeviceManager(), session.getMetronomeSettings(),
                       [this] (engine::MetronomeSettings settings) { (void) setMetronomeSettings (settings); }, &view);
}

//==============================================================================
bool AppController::needsDiscardConfirmation()
{
    finishPendingEdit();   // quit/New/Open during a fader drag or a recording: count it as a change
    return document.hasUnsavedChanges();
}

void AppController::confirmDiscardChanges (std::function<void()> proceed)
{
    if (! needsDiscardConfirmation())
    {
        proceed();
        return;
    }

    auto callback = [this, proceed = std::move (proceed)] (int result)
    {
        if (result == 1)        // Yes: save first
            saveProjectThen (proceed);
        else if (result == 2)   // No: discard
            proceed();
        // 0: Cancel
    };

    juce::NativeMessageBox::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon,
                                                "Unsaved changes",
                                                "Save changes to \"" + projectLabel (document) + "\" first?",
                                                &view,
                                                juce::ModalCallbackFunction::create (std::move (callback)));
}

void AppController::startNewProject()
{
    finishPendingEdit();
    session.stop();
    document.createNew();
    afterProjectReplaced();
    view.showStatusMessage ("New project");
}

core::Result AppController::openProjectFolder (const juce::File& folder)
{
    finishPendingEdit();

    // Playback goes on if opening fails: the Edit is only replaced (and the old
    // one stopped) once the new project has loaded completely.
    const auto result = document.open (toPath (folder));   // loads project.json and the Edit
    if (result.failed())
    {
        reportResult (result, {});
        return result;
    }

    afterProjectReplaced();

    const auto missing = session.getMissingAudioFiles();
    if (missing.empty())
    {
        view.showStatusMessage ("Opened " + folder.getFileName());
    }
    else
    {
        juce::String list;
        for (const auto& m : missing)
            list << "\n" << juce::String::fromUTF8 (m.c_str());

        const auto message = juce::String ((int) missing.size()) + " audio file(s) could not be found and will play as silence:" + list;
        view.showStatusMessage (juce::String ((int) missing.size()) + " audio file(s) missing", true);
        if (! suppressDialogs)
            juce::NativeMessageBox::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "AURORA", message, &view);
    }
    return result;
}

void AppController::createNewProject()
{
    confirmDiscardChanges ([this] { startNewProject(); });
}

void AppController::openProjectWithChooser()
{
    confirmDiscardChanges ([this]
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Open AURORA project (choose the .aurora folder)",
                                                           juce::File::getSpecialLocation (juce::File::userDocumentsDirectory));

        fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                  [this] (const juce::FileChooser& chooser)
        {
            const auto folder = chooser.getResult();
            if (folder == juce::File())
                return;   // cancelled

            (void) openProjectFolder (folder);   // reports its own result
        });
    });
}

void AppController::saveProjectThen (std::function<void()> afterSave)
{
    finishPendingEdit();
    if (! document.hasFile())
    {
        saveProjectAsThen (std::move (afterSave));
        return;
    }

    const auto result = document.save();
    updateRecordingFolder();
    reportResult (result, "Saved");

    if (result.wasOk() && afterSave)
        afterSave();
}

void AppController::saveProjectAsThen (std::function<void()> afterSave)
{
    finishPendingEdit();
    const auto suggested = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                               .getChildFile (juce::File::createLegalFileName (projectLabel (document)) + ".aurora");

    fileChooser = std::make_unique<juce::FileChooser> ("Save AURORA project as", suggested);

    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, afterSave = std::move (afterSave)] (const juce::FileChooser& chooser)
    {
        const auto target = chooser.getResult();
        if (target == juce::File())
            return;   // cancelled

        auto doSave = [this, target, afterSave]
        {
            const auto result = document.saveAs (toPath (target));
            updateRecordingFolder();
            reportResult (result, "Saved as " + (document.hasFile() ? toFile (*document.getFolder()).getFileName() : juce::String()));

            if (result.wasOk() && afterSave)
                afterSave();
        };

        // The dialog only warns about overwriting files, but a project is a
        // folder: ask before replacing another existing project.
        const auto projectFolder = toFile (project::ProjectFile::withFolderExtension (toPath (target)));
        const bool isCurrentProject = document.hasFile() && toFile (*document.getFolder()) == projectFolder;

        if (! isCurrentProject && projectFolder.getChildFile ("project.json").existsAsFile())
        {
            juce::NativeMessageBox::showOkCancelBox (juce::MessageBoxIconType::WarningIcon,
                                                     "Replace project?",
                                                     "\"" + projectFolder.getFileName() + "\" already exists. Replace it?",
                                                     &view,
                                                     juce::ModalCallbackFunction::create ([doSave] (int ok) { if (ok != 0) doSave(); }));
            return;
        }

        doSave();
    });
}

void AppController::reportResult (const core::Result& result, const juce::String& successMessage)
{
    if (result.wasOk())
    {
        view.showStatusMessage (successMessage);
        return;
    }

    const auto message = juce::String::fromUTF8 (result.getError().c_str());
    view.showStatusMessage (message, true);
    if (! suppressDialogs)
        juce::NativeMessageBox::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "AURORA", message, &view);
}

//==============================================================================
void AppController::getAllCommands (juce::Array<juce::CommandID>& commands)
{
    commands.addArray ({ newProject, openProject, saveProject, saveProjectAs, undo, redo, playStop,
                         showArrange, showCompose, showMix, showAIStudio, importAudio, audioSettings, goToStart,
                         exportWav, recordToggle, addTrackCommand, zoomIn, zoomOut, zoomToFit,
                         splitAtPlayheadCommand, deleteClipCommand, addInstrumentTrackCommand,
                         quantizeNotesCommand, copyNotesCommand, cutNotesCommand, pasteNotesCommand,
                         selectAllNotesCommand, copySelectionCommand, cutSelectionCommand, pasteClipboardCommand,
                         duplicateSelectionCommand, clearSelectionCommand, importMidiCommand, exportMidiCommand,
                         analyseClipsCommand, toggleMetronomeCommand, toggleCycleCommand });
}

void AppController::getCommandInfo (juce::CommandID id, juce::ApplicationCommandInfo& info)
{
    const auto cmd = juce::ModifierKeys::commandModifier;
    const auto& bus = document.getCommandBus();

    switch (id)
    {
        case newProject:
            info.setInfo ("New Project", "Start a new, empty project", "File", 0);
            info.addDefaultKeypress ('n', cmd);
            break;
        case openProject:
            info.setInfo ("Open Project...", "Open an .aurora project folder", "File", 0);
            info.addDefaultKeypress ('o', cmd);
            break;
        case saveProject:
            info.setInfo ("Save", "Save the project", "File", 0);
            info.addDefaultKeypress ('s', cmd);
            break;
        case saveProjectAs:
            info.setInfo ("Save As...", "Save the project to a new folder", "File", 0);
            info.addDefaultKeypress ('s', cmd | juce::ModifierKeys::shiftModifier);
            break;
        case undo:
        {
            const auto what = juce::String::fromUTF8 (bus.getUndoDescription().c_str());
            info.setInfo (what.isEmpty() ? "Undo" : "Undo " + what, "Undo the last change", "Edit", 0);
            info.setActive (bus.canUndo());
            info.addDefaultKeypress ('z', cmd);
            break;
        }
        case redo:
        {
            const auto what = juce::String::fromUTF8 (bus.getRedoDescription().c_str());
            info.setInfo (what.isEmpty() ? "Redo" : "Redo " + what, "Redo the last undone change", "Edit", 0);
            info.setActive (bus.canRedo());
            info.addDefaultKeypress ('y', cmd);
            info.addDefaultKeypress ('z', cmd | juce::ModifierKeys::shiftModifier);
            break;
        }
        case playStop:
            info.setInfo (session.isPlaying() ? "Stop" : "Play", "Start or stop the transport", "Transport", 0);
            info.addDefaultKeypress (juce::KeyPress::spaceKey, 0);
            break;
        case recordToggle:
            info.setInfo (session.isRecording() ? "Stop Recording" : "Record", "Record from the chosen audio input onto a new track", "Transport", 0);
            info.addDefaultKeypress ('r', 0);
            break;
        case toggleMetronomeCommand:
            info.setInfo ("Metronome", "Toggle the metronome", "Transport", 0);
            info.setTicked (session.getMetronomeSettings().enabled);
            info.addDefaultKeypress ('k', 0);
            break;
        case toggleCycleCommand:
            info.setInfo ("Cycle", "Toggle cycle playback", "Transport", 0);
            info.setTicked (document.getSettings().loopEnabled);
            info.addDefaultKeypress ('c', 0);
            break;
        case goToStart:
            info.setInfo ("Go to Start", "Move the playback position to the beginning", "Transport", 0);
            info.addDefaultKeypress (juce::KeyPress::homeKey, 0);
            break;
        case importAudio:
            info.setInfo ("Import Audio...", "Add an audio file (WAV, MP3, AIFF, FLAC, Ogg) on a new track", "File", 0);
            info.addDefaultKeypress ('i', cmd);
            break;
        case importMidiCommand:
            info.setInfo ("Import MIDI...", "Add the tracks of a MIDI file (.mid) as instrument tracks", "File", 0);
            info.addDefaultKeypress ('i', cmd | juce::ModifierKeys::shiftModifier);
            break;
        case exportMidiCommand:
            info.setInfo ("Export MIDI...", "Write the project's MIDI notes to a .mid file", "File", 0);
            info.setActive (! session.getMidiClips().empty());
            break;
        case analyseClipsCommand:
            info.setInfo ("Analyse Tempo && Key", "Find the tempo (BPM) and key of the selected audio clip, or of every audio clip", "Edit", 0);
            info.setActive (! session.getAudioClips().empty());
            info.addDefaultKeypress ('a', cmd | juce::ModifierKeys::shiftModifier);
            break;
        case exportWav:
            info.setInfo ("Export WAV...", "Render the whole project into a WAV file", "File", 0);
            info.setActive (session.getContentEndSeconds() > 0.0);
            info.addDefaultKeypress ('e', cmd);
            break;
        case audioSettings:
            info.setInfo ("Audio Settings...", "Choose the output device, sample rate and buffer size", "File", 0);
            info.addDefaultKeypress (',', cmd);
            break;
        case addTrackCommand:
            info.setInfo ("Add Track", "Add an empty audio track at the bottom", "Edit", 0);
            info.addDefaultKeypress ('t', cmd);
            break;
        case addInstrumentTrackCommand:
            info.setInfo ("Add Instrument Track", "Add a track with the built-in synth, for MIDI clips", "Edit", 0);
            info.addDefaultKeypress ('t', cmd | juce::ModifierKeys::shiftModifier);
            break;
        case quantizeNotesCommand:
        {
            auto& roll = view.getWorkspaces().getPianoRoll();
            info.setInfo ("Quantize Notes", "Move the selected notes (all notes if none is selected) to the piano roll grid", "Edit", 0);
            info.setActive (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose
                            && roll.getContent().clipId != 0 && ! roll.getContent().notes.empty());
            info.addDefaultKeypress ('q', 0);
            break;
        }
        case copyNotesCommand:
        case cutNotesCommand:
        {
            const bool copy = id == copyNotesCommand;
            info.setInfo (copy ? "Copy Notes" : "Cut Notes",
                          copy ? "Copy the selected notes of the piano roll" : "Copy the selected notes, then delete them", "Edit", 0);
            info.setActive (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose
                            && ! view.getWorkspaces().getPianoRoll().getSelectedNotes().empty());
            break;
        }
        case pasteNotesCommand:
            info.setInfo ("Paste Notes", "Paste the copied notes at the playback position (or after the copied notes)", "Edit", 0);
            info.setActive (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose
                            && editClipboardKind == EditClipboardKind::notes && ! noteClipboard.empty()
                            && view.getWorkspaces().getPianoRoll().getContent().clipId != 0);
            break;
        case selectAllNotesCommand:
            if (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose)
            {
                info.setInfo ("Select All Notes", "Select every note of the clip in the piano roll", "Edit", 0);
                info.setActive (! view.getWorkspaces().getPianoRoll().getContent().notes.empty());
            }
            else if (view.getWorkspaces().getCurrentWorkspace() == Workspace::arrange)
            {
                info.setInfo ("Select All Clips", "Select every clip in Arrange", "Edit", 0);
                info.setActive (! view.getWorkspaces().getArrangeView().getContent().clips.empty());
            }
            else
            {
                info.setInfo ("Select All", "Select all notes or clips in the active workspace", "Edit", 0);
                info.setActive (false);
            }
            info.addDefaultKeypress ('a', cmd);
            break;
        case copySelectionCommand:
        case cutSelectionCommand:
        {
            const auto workspace = view.getWorkspaces().getCurrentWorkspace();
            const bool notes = workspace == Workspace::compose;
            const bool clips = workspace == Workspace::arrange;
            const bool hasSelection = notes ? ! view.getWorkspaces().getPianoRoll().getSelectedNotes().empty()
                                            : clips && ! view.getWorkspaces().getArrangeView().getSelectedClipIds().empty();
            const bool copy = id == copySelectionCommand;
            info.setInfo (copy ? (notes ? "Copy Notes" : "Copy Clips") : (notes ? "Cut Notes" : "Cut Clips"),
                          copy ? "Copy the current selection into AURORA's clipboard"
                               : "Cut the current selection into AURORA's clipboard", "Edit", 0);
            info.setActive (hasSelection);
            info.addDefaultKeypress (copy ? 'c' : 'x', cmd);
            break;
        }
        case pasteClipboardCommand:
        {
            const auto workspace = view.getWorkspaces().getCurrentWorkspace();
            const bool notes = workspace == Workspace::compose;
            const bool clips = workspace == Workspace::arrange;
            info.setInfo (notes ? "Paste Notes" : (clips ? "Paste Clips" : "Paste"),
                          "Paste AURORA clipboard contents at the playback position", "Edit", 0);
            const bool canPasteNotes = notes && editClipboardKind == EditClipboardKind::notes
                                       && ! noteClipboard.empty()
                                       && view.getWorkspaces().getPianoRoll().getContent().clipId != 0;
            const bool canPasteClips = clips && editClipboardKind == EditClipboardKind::clips && ! clipClipboard.empty();
            info.setActive (canPasteNotes || canPasteClips);
            info.addDefaultKeypress ('v', cmd);
            break;
        }
        case duplicateSelectionCommand:
            info.setInfo ("Duplicate", "Repeat the selected notes or clips", "Edit", 0);
            info.setActive (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose
                                ? ! view.getWorkspaces().getPianoRoll().getSelectedNotes().empty()
                                : view.getWorkspaces().getCurrentWorkspace() == Workspace::arrange
                                    && ! view.getWorkspaces().getArrangeView().getSelectedClipIds().empty());
            info.addDefaultKeypress ('d', cmd);
            break;
        case clearSelectionCommand:
            info.setInfo ("Clear Selection", "Clear the current selection", "Edit", 0);
            info.setActive (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose
                                ? ! view.getWorkspaces().getPianoRoll().getSelectedNotes().empty()
                                : view.getWorkspaces().getCurrentWorkspace() == Workspace::arrange
                                    && ! view.getWorkspaces().getArrangeView().getSelectedClipIds().empty());
            info.addDefaultKeypress (juce::KeyPress::escapeKey, 0);
            break;
        case splitAtPlayheadCommand:
            info.setInfo ("Split at Playhead", "Cut the selected clip (or every clip) at the playback position", "Edit", 0);
            info.addDefaultKeypress ('s', 0);
            break;
        case deleteClipCommand:
            if (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose)
            {
                info.setInfo ("Delete Notes", "Delete the selected notes", "Edit", 0);
                info.setActive (! view.getWorkspaces().getPianoRoll().getSelectedNotes().empty());
            }
            else
            {
                info.setInfo ("Delete Clip", "Delete the selected clip", "Edit", 0);
                info.setActive (! view.getWorkspaces().getArrangeView().getSelectedClipIds().empty());
            }
            info.addDefaultKeypress (juce::KeyPress::deleteKey, 0);
            info.addDefaultKeypress (juce::KeyPress::backspaceKey, 0);
            break;
        case zoomIn:
            info.setInfo ("Zoom In", "Show less time, in more detail", "View", 0);
            info.addDefaultKeypress ('=', cmd);
            info.addDefaultKeypress ('+', cmd);
            break;
        case zoomOut:
            info.setInfo ("Zoom Out", "Show more time", "View", 0);
            info.addDefaultKeypress ('-', cmd);
            break;
        case zoomToFit:
            info.setInfo ("Zoom to Fit", "Show the whole project", "View", 0);
            info.addDefaultKeypress ('0', cmd);
            break;
        case showArrange:
        case showCompose:
        case showMix:
        case showAIStudio:
        {
            const auto w = workspaceForCommand (id);
            info.setInfo (getWorkspaceName (w), "Show the " + getWorkspaceName (w) + " workspace", "View", 0);
            info.setTicked (view.getWorkspaces().getCurrentWorkspace() == w);
            info.addDefaultKeypress ('1' + (int) w, cmd);
            break;
        }
        default:
            break;
    }
}

bool AppController::perform (const InvocationInfo& info)
{
    // These two start or stop a recording themselves.
    if (info.commandID == recordToggle)  { (void) toggleRecording(); return true; }
    if (info.commandID == playStop)      { endMasterVolumeDrag(); togglePlayStop(); return true; }
    if (info.commandID == toggleMetronomeCommand) { toggleMetronome(); return true; }
    if (info.commandID == toggleCycleCommand) { toggleCycle(); return true; }

    // A keyboard shortcut can arrive while the mouse still drags the fader or
    // while recording (Ctrl+S, Ctrl+Z, ...): finish that first so the action sees it.
    finishPendingEdit();

    switch (info.commandID)
    {
        case newProject:    createNewProject(); return true;
        case openProject:   openProjectWithChooser(); return true;
        case saveProject:   saveProjectThen ({}); return true;
        case saveProjectAs: saveProjectAsThen ({}); return true;

        case undo:
        {
            const auto what = juce::String::fromUTF8 (document.getCommandBus().getUndoDescription().c_str());
            const auto r = document.getCommandBus().undo();
            reportResult (r, "Undid " + what);
            return true;
        }
        case redo:
        {
            const auto what = juce::String::fromUTF8 (document.getCommandBus().getRedoDescription().c_str());
            const auto r = document.getCommandBus().redo();
            reportResult (r, "Redid " + what);
            return true;
        }

        case playStop:      togglePlayStop(); return true;
        case goToStart:
            session.setPositionSeconds (0.0);
            refreshPosition();
            return true;
        case importAudio:   importAudioWithChooser(); return true;
        case addTrackCommand: (void) addTrack(); return true;
        case splitAtPlayheadCommand: (void) splitAtPlayhead(); return true;
        case deleteClipCommand:
            if (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose)
                (void) deleteSelectedNotes();
            else
                (void) deleteSelectedClip();
            return true;
        case addInstrumentTrackCommand: (void) addInstrumentTrack(); return true;
        case quantizeNotesCommand:
        {
            auto& roll = view.getWorkspaces().getPianoRoll();
            (void) quantizeNotes (roll.getContent().clipId, roll.getSelectedNotes(), roll.getGridBeats(),
                                  { roll.getQuantizeStrength(), roll.getQuantizeLengths() });
            return true;
        }
        case copyNotesCommand:   (void) copySelectedNotes(); return true;
        case cutNotesCommand:    (void) cutSelectedNotes(); return true;
        case pasteNotesCommand:  (void) pasteNotes(); return true;
        case selectAllNotesCommand:
            if (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose)
                view.getWorkspaces().getPianoRoll().selectAll();
            else if (view.getWorkspaces().getCurrentWorkspace() == Workspace::arrange)
                view.getWorkspaces().getArrangeView().selectAllClips();
            return true;
        case copySelectionCommand: (void) copySelection(); return true;
        case cutSelectionCommand: (void) cutSelection(); return true;
        case pasteClipboardCommand: (void) pasteClipboard(); return true;
        case duplicateSelectionCommand: (void) duplicateSelection(); return true;
        case clearSelectionCommand: clearSelection(); return true;
        case zoomIn:        view.getWorkspaces().getArrangeView().zoomIn(); return true;
        case zoomOut:       view.getWorkspaces().getArrangeView().zoomOut(); return true;
        case zoomToFit:     view.getWorkspaces().getArrangeView().zoomToFit(); return true;
        case exportWav:     exportWavWithChooser(); return true;
        case importMidiCommand: importMidiWithChooser(); return true;
        case exportMidiCommand: exportMidiWithChooser(); return true;
        case analyseClipsCommand: analyseSelectedOrAllClips(); return true;
        case audioSettings: openAudioSettings(); return true;

        case showArrange:
        case showCompose:
        case showMix:
        case showAIStudio:
            view.getWorkspaces().showWorkspace (workspaceForCommand (info.commandID));
            commandManager.commandStatusChanged();
            return true;

        default:
            return false;
    }
}

//==============================================================================
juce::StringArray AppController::getMenuBarNames()
{
    return { "File", "Edit", "View", "Transport" };
}

juce::PopupMenu AppController::getMenuForIndex (int index, const juce::String&)
{
    juce::PopupMenu menu;

    switch (index)
    {
        case 0:
            menu.addCommandItem (&commandManager, newProject);
            menu.addCommandItem (&commandManager, openProject);
            menu.addSeparator();
            menu.addCommandItem (&commandManager, saveProject);
            menu.addCommandItem (&commandManager, saveProjectAs);
            menu.addSeparator();
            menu.addCommandItem (&commandManager, importAudio);
            menu.addCommandItem (&commandManager, importMidiCommand);
            menu.addCommandItem (&commandManager, exportWav);
            menu.addCommandItem (&commandManager, exportMidiCommand);
            menu.addSeparator();
            menu.addCommandItem (&commandManager, audioSettings);
           #if ! JUCE_MAC
            menu.addSeparator();
            menu.addCommandItem (&commandManager, juce::StandardApplicationCommandIDs::quit);
           #endif
            break;
        case 1:
            menu.addCommandItem (&commandManager, undo);
            menu.addCommandItem (&commandManager, redo);
            menu.addSeparator();
            menu.addCommandItem (&commandManager, addTrackCommand);
            menu.addCommandItem (&commandManager, addInstrumentTrackCommand);
            menu.addSeparator();
            menu.addCommandItem (&commandManager, splitAtPlayheadCommand);
            menu.addCommandItem (&commandManager, deleteClipCommand);
            menu.addSeparator();
            menu.addCommandItem (&commandManager, copySelectionCommand);
            menu.addCommandItem (&commandManager, cutSelectionCommand);
            menu.addCommandItem (&commandManager, pasteClipboardCommand);
            menu.addCommandItem (&commandManager, duplicateSelectionCommand);
            menu.addCommandItem (&commandManager, clearSelectionCommand);
            menu.addSeparator();
            menu.addCommandItem (&commandManager, selectAllNotesCommand);
            menu.addCommandItem (&commandManager, quantizeNotesCommand);
            menu.addSeparator();
            menu.addCommandItem (&commandManager, analyseClipsCommand);
            break;
        case 2:
            for (auto id : { showArrange, showCompose, showMix, showAIStudio })
                menu.addCommandItem (&commandManager, id);
            menu.addSeparator();
            for (auto id : { zoomIn, zoomOut, zoomToFit })
                menu.addCommandItem (&commandManager, id);
            break;
        case 3:
            menu.addCommandItem (&commandManager, playStop);
            menu.addCommandItem (&commandManager, recordToggle);
            menu.addCommandItem (&commandManager, toggleMetronomeCommand);
            menu.addCommandItem (&commandManager, toggleCycleCommand);
            menu.addCommandItem (&commandManager, goToStart);
            menu.addSeparator();
            {
                juce::PopupMenu inputs;
                const auto available = session.getAudioInputs();
                for (size_t i = 0; i < available.size(); ++i)
                    inputs.addItem (recordingInputMenuBase + (int) i, juce::String::fromUTF8 (available[i].name.c_str()),
                                    ! session.isRecording(), (int) i == recordingInput);
                if (available.empty())
                    inputs.addItem (recordingInputMenuBase - 1, "(no input: turn one on in File > Audio Settings)", false, false);
                menu.addSubMenu ("Recording Input", inputs);
            }
            {
                juce::PopupMenu keyboards;
                const auto current = session.getLiveMidiInput();
                keyboards.addItem (midiInputMenuBase, "Off", true, current.empty());
                const auto available = session.getMidiInputs();
                for (size_t i = 0; i < available.size() && i < 255; ++i)
                    keyboards.addItem (midiInputMenuBase + 1 + (int) i, juce::String::fromUTF8 (available[i].name.c_str()),
                                       true, available[i].id == current);
                menu.addSubMenu ("MIDI Keyboard", keyboards);
            }
            break;
        default:
            break;
    }

    return menu;
}

void AppController::menuItemSelected (int menuItemID, int)
{
    if (menuItemID >= midiInputMenuBase && menuItemID < midiInputMenuBase + 256)
    {
        const auto inputs = session.getMidiInputs();
        const auto index = menuItemID - midiInputMenuBase - 1;
        if (index < 0)
            (void) setMidiKeyboardInput ({});
        else if (index < (int) inputs.size())
            (void) setMidiKeyboardInput (inputs[(size_t) index].id);
        return;
    }

    if (menuItemID >= recordingInputMenuBase && menuItemID < recordingInputMenuBase + 256)
    {
        setRecordingInput (menuItemID - recordingInputMenuBase);
        const auto inputs = session.getAudioInputs();
        if (recordingInput < (int) inputs.size())
            view.showStatusMessage ("Recording input: " + juce::String::fromUTF8 (inputs[(size_t) recordingInput].name.c_str()));
    }
}

} // namespace aurora::desktop
