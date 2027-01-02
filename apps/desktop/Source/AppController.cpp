// SPDX-License-Identifier: AGPL-3.0-only
#include "AppController.h"
#include "aurora/agent/AdapterAgent.h"
#include "aurora/agent/BrainClient.h"

#include "AudioSettingsDialog.h"

#include "aurora/body/Drummer.h"
#include "aurora/agent/CloudModelClient.h"
#include "aurora/agent/DawTools.h"
#include "aurora/agent/HelpKnowledge.h"
#include "aurora/agent/SmallTalk.h"
#include "aurora/agent/WebLookup.h"
#include "NotebookView.h"
#include "aurora/agent/LlmPlanPrompt.h"
#if AURORA_HAS_LOCAL_LLM
 #include "aurora/agent/LocalLlmPlanner.h"
#endif
#include "aurora/agent/RuleBasedIntentParser.h"
#include "aurora/core/BuildInfo.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/AutomationCommands.h"
#include "aurora/engine/EffectCommands.h"
#include "aurora/jam/Conductor.h"
#include "aurora/jam/StudioSound.h"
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

    /** The start screen and the orb: recent projects, hidden orb, less movement. */
    juce::PropertiesFile::Options homeSettingsOptions()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "Home";
       #if JUCE_LINUX
        o.folderName = ".config/AURORA";
       #else
        o.folderName = "AURORA";
       #endif
        o.filenameSuffix = "settings";
        o.osxLibrarySubFolder = "Application Support";
        return o;
    }

    constexpr const char* recentProjectsKey = "recentProjects";
    constexpr const char* orbHiddenKey = "orbHidden";
    constexpr const char* reducedMotionKey = "reducedMotion";
    constexpr int maxRecentProjects = 5;
}

//==============================================================================
/** Lets the brain hear the microphone and be heard. A second callback next to
    the engine's own: JUCE hands it a scratch buffer to fill and adds that to the output. */
struct AppController::BodyAudioCallback final : juce::AudioIODeviceCallback
{
    BodyAudioCallback (const engine::EngineHost& h, body::AudioBridge& b, const body::BodyServer& s, jam::LightInstrument& l, voice::SampleRing& v) : host (h), bridge (b), server (s), light (l), voiceOut (v) {}

    void audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs,
                                           int numSamples, const juce::AudioIODeviceCallbackContext&) override
    {
        const juce::ScopedNoDenormals noDenormals;
        const auto rate = sampleRate.load (std::memory_order_relaxed);
        const auto* input = numInputs > 0 ? inputs[0] : nullptr;
        const bool listening = input != nullptr && server.isConnected();   // nobody else may hear the microphone

        if (host.isSoundRunningAway())
        {
            for (int channel = 0; channel < numOutputs; ++channel)
                if (outputs[channel] != nullptr)
                    juce::FloatVectorOperations::clear (outputs[channel], numSamples);
            return;   // the players would race, too
        }

        for (int done = 0; done < numSamples;)
        {
            const auto count = juce::jmin (numSamples - done, (int) body::AudioBridge::maxBlockSamples);
            if (listening)
                bridge.pushMicrophone (input + done, (std::size_t) count, streamPosition);

            const auto position = clock.advance ((std::size_t) count, rate);
            bridge.renderPreview (preview.data(), (std::size_t) count, rate, position.beat, position.bpm, position.playing);
            drummer.render (preview.data(), (std::size_t) count, streamPosition, rate);
            if (numInputs > 0 && light.hasGuitarEar())
                light.hearInput (pickInput (inputs, numInputs, done, count), (std::size_t) count);
            light.render (preview.data(), (std::size_t) count);
            if (const auto spoken = voiceOut.pop (words.data(), (std::size_t) count); spoken > 0)
                juce::FloatVectorOperations::add (preview.data(), words.data(), (int) spoken);
            streamPosition += (std::uint64_t) count;

            for (int channel = 0; channel < numOutputs; ++channel)
                if (outputs[channel] != nullptr)
                    juce::FloatVectorOperations::copy (outputs[channel] + done, preview.data(), count);   // replace, never add
            done += count;
        }
    }

    void audioDeviceAboutToStart (juce::AudioIODevice* device) override
    {
        if (device == nullptr)
            return;
        sampleRate.store (device->getCurrentSampleRate(), std::memory_order_relaxed);
        openInputs.store (device->getActiveInputChannels().countNumberOfSetBits(), std::memory_order_relaxed);
        loudness.fill (0.0f);
        chosenInput = 0;
        drummer.setLatency (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples());
        drummer.deviceRestarted();
        light.setRoundTrip ((device->getInputLatencyInSamples() + device->getOutputLatencyInSamples()) / juce::jmax (1.0, device->getCurrentSampleRate()));
        light.prepare (device->getCurrentSampleRate());   // the audio is not running yet: this may allocate
    }
    void audioDeviceStopped() override { openInputs.store (0, std::memory_order_relaxed); }

    /** The guitar is in one socket, and nobody wants to say which: the clearly loudest one. */
    const float* pickInput (const float* const* inputs, int numInputs, int from, int count) noexcept
    {
        const auto n = juce::jmin (numInputs, (int) loudness.size());
        for (int c = 0; c < n; ++c)
        {
            auto& l = loudness[(size_t) c];
            const auto peak = inputs[c] == nullptr ? 0.0f : juce::jmax (-juce::FloatVectorOperations::findMinimum (inputs[c] + from, count),
                                                                        juce::FloatVectorOperations::findMaximum (inputs[c] + from, count));
            l = std::isfinite (peak) ? juce::jmax (l * std::exp (-(float) count / 48000.0f), peak) : 0.0f;   // remembers about a second
        }
        for (int c = 0; c < n; ++c)
            if (loudness[(size_t) c] > 0.01f && loudness[(size_t) c] > 3.0f * loudness[(size_t) juce::jmin (chosenInput, n - 1)])
                chosenInput = c;
        const auto* chosen = inputs[juce::jmin (chosenInput, n - 1)];
        return chosen != nullptr ? chosen + from : silence.data();
    }

    std::atomic<int> openInputs { 0 };
    std::array<float, 32> loudness {};
    int chosenInput = 0;
    std::array<float, body::AudioBridge::maxBlockSamples> silence {};

    const engine::EngineHost& host;
    body::AudioBridge& bridge;
    const body::BodyServer& server;
    body::BeatClock clock;
    body::Drummer drummer;
    jam::LightInstrument& light;
    voice::SampleRing& voiceOut;   ///< what Aurora says
    std::uint64_t streamPosition = 0;   ///< audio thread; goes on counting when the device restarts
    std::atomic<double> sampleRate { 48000.0 };
    std::array<float, body::AudioBridge::maxBlockSamples> preview {}, words {};
};

struct AppController::BodyMicSender final : juce::Thread
{
    BodyMicSender (body::AudioBridge& b, body::BodyServer& s, BodyAudioCallback& c)
        : juce::Thread ("AURORA BodyLink microphone"), bridge (b), server (s), callback (c) { startThread (Priority::high); }
    ~BodyMicSender() override { stopThread (2000); }
    void run() override
    {
        body::AudioBridge::AudioBlock block;
        while (! threadShouldExit())
        {
            if (bridge.popMicrophone (block))
            {
                body::Microphone message;
                message.position = block.position;
                message.sampleRate = (std::uint32_t) callback.sampleRate.load (std::memory_order_relaxed);
                message.samples.assign (block.samples.begin(), block.samples.begin() + block.count);
                (void) server.sendMicrophone (message);
            }
            else wait (5);
        }
    }
    body::AudioBridge& bridge;
    body::BodyServer& server;
    BodyAudioCallback& callback;
};

AppController::AppController (project::ProjectDocument& doc, engine::EditSession& editSession, MainComponent& mainView,
                              project::Autosave* autosaveSlot, bool autoApprove)
    : document (doc), session (editSession), view (mainView), autosave (autosaveSlot), playtestAutoApprove (autoApprove)
{
    audioBridge = std::make_unique<body::AudioBridge>();

    body::BodyServer::Callbacks bodyCallbacks;   // these run on the connection thread
    bodyCallbacks.scheduledNote = [this] (const body::ScheduledNote& note) { audioBridge->schedule (note); };
    bodyCallbacks.cancelFuture = [this] (const body::CancelFuture&) { audioBridge->cancelFuture(); };
    bodyCallbacks.state = [this] (const body::State& s) { bodyState.store (s.value, std::memory_order_relaxed); };
    bodyCallbacks.beat = [this] (const body::Beat& b) { bodyAudio->drummer.beatReceived (b); };
    bodyCallbacks.disconnected = [this]
    {
        bodyAudio->drummer.brainDisconnected();
        audioBridge->disconnected();
        bodyState.store (body::AiState::resting, std::memory_order_relaxed);
    };
    bodyServer = std::make_unique<body::BodyServer> (std::move (bodyCallbacks));
    bodyAudio = std::make_unique<BodyAudioCallback> (session.getEngineHost(), *audioBridge, *bodyServer, view.getLightInstrument(), voiceOut);
    session.getEngineHost().getAudioDeviceManager().addAudioCallback (bodyAudio.get());
    view.getLightView().onAskInput = [this]
    {
        auto* device = session.getEngineHost().getAudioDeviceManager().getCurrentAudioDevice();
        if (device == nullptr || bodyAudio->openInputs.load (std::memory_order_relaxed) == 0)
            return juce::String();
        const auto name = session.getEngineHost().getAudioDeviceManager().getAudioDeviceSetup().inputDeviceName;
        return name.isNotEmpty() ? name : device->getName();
    };
    view.getLightView().onGuitarOver = [this] (const juce::String& input, double seconds, float peak, std::uint32_t notes, std::optional<double> bpm)
    {
        operations.jammed (input.toStdString(), seconds, peak, notes, bpm);
    };
    bodyMicSender = std::make_unique<BodyMicSender> (*audioBridge, *bodyServer, *bodyAudio);

    view.setPlaytestAutoApproveBannerVisible (playtestAutoApprove);

    auto& home = view.getHomeScreen();
    home.onNew = [this] { createNewProject(); };
    home.onOpen = [this] { openProjectWithChooser(); };
    home.onSettings = [this] { openAudioSettings(); };
    home.onClaude = [this] { commandManager.invokeDirectly (letAiAct, true); };
    home.onConnect = [this] { connectBand(); };
    home.onLight = [this] { view.showLightView (true); commandManager.commandStatusChanged(); };
    view.getLightView().onClose = [this] { view.showLightView (false); commandManager.commandStatusChanged(); };
    view.getWorkspaces().onJam = [this] { commandManager.invokeDirectly (lightInstrument, false); };
    view.getLightView().onTake = [this] (const jam::Take& take) { return keepTake (take).wasOk(); };
    view.getLightView().onPlayProject = [this] { togglePlayPause(); };
    view.getLightView().onCamera = [this] { commandManager.invokeDirectly (handControl, true); };
    home.onAgent = [this] (const juce::String& id) { talkTo (id, false); };   // its settings are in AI Studio
    home.getOrb().onClick = [this]
    {
        if (view.getAssistantPopup().isVisible() && talkingTo.isEmpty())
            return view.showAssistantPopup (false);
        talkTo ({}, false);
    };
    view.getLightView().onPlanet = [this] (const juce::String& id) { talkTo (id, true); };
    view.getAssistantPopup().onMicrophone = [this]
    {
        if (voiceChat.getState() == VoiceChat::State::listening && session.isPlaying())
            return togglePlayPause();   // the music stops, and it listens again
        voiceChat.press();
    };
    view.getAssistantPopup().onClosed = [this] { voiceChat.stop(); view.getLightView().setTalkingTo ({}, false); };
    voiceChat.onSaid = [this] (const juce::String& words) { view.getAssistantPopup().submit (words); };
    voiceChat.isMusicPlaying = [this] { return session.isPlaying(); };
    voiceChat.getOutputRate = [this] { return bodyAudio->sampleRate.load (std::memory_order_relaxed); };
    voiceChat.getWords = [this]
    {
        juce::StringArray names;
        for (const auto& t : session.getAudioTracks())
            names.addIfNotAlreadyThere (juce::String::fromUTF8 (t.name.c_str()).substring (0, 40));
        return names;
    };
    voiceChat.onChanged = [this]
    {
        const bool speaks = voiceChat.getState() == VoiceChat::State::speaking;
        view.getAssistantPopup().setVoice (voiceChat.isThere(), voiceChat.isOn(), voiceChat.getLevel(), voiceChat.getStatus());
        view.getLightView().setTalkingTo (voiceChat.isOn() ? talkingTo : juce::String(), voiceChat.isOn(), speaks);
    };
    home.onResume = [this] { view.showHomeScreen (false); commandManager.commandStatusChanged(); };
    home.onRecent = [this] (const juce::File& folder)
    {
        confirmDiscardChanges ([this, folder] { (void) openProjectFolder (folder); });
    };
    view.onOrbPreferencesChanged = [this]
    {
        if (! homeSettingsPersist)
            return;
        juce::PropertiesFile settings (homeSettingsOptions());
        settings.setValue (orbHiddenKey, view.isOrbHidden());
        settings.setValue (reducedMotionKey, view.isMotionReduced());
        settings.saveIfNeeded();
    };

    analyser = std::make_unique<ClipAnalyser> (analysisStore);
    analysisStore.onChange = [this] { refreshAnalysisPanel(); };

    auto& analysisPanel = view.getWorkspaces().getAIStudio().getAnalysisPanel();
    analysisPanel.onAnalyse = [this] (juce::uint64 clip) { (void) analyseClip (clip); };
    analysisPanel.onAnalyseAll = [this] { (void) analyseAllClips(); };
    analysisPanel.onUseTempo = [this] (double bpm) { (void) useAnalysedTempo (bpm); };

    auto& drummerStrip = view.getWorkspaces().getAIStudio().getDrummerStrip();
    drummerStrip.onEnabled = [this] (bool on) { setDrummerEnabled (on); };
    drummerStrip.onSourceChosen = [this] (bool external) { (void) setDrummerSource (external); };

    auto& transport = view.getTransportBar();
    transport.onHomeClicked = [this] { goHome(); };
    transport.onPlayClicked = [this] { togglePlayPause(); };
    transport.onStopClicked = [this] { stopTransport(); };
    transport.onRecordClicked = [this] { (void) toggleRecording(); };
    transport.onMixerClicked = [this] { view.getWorkspaces().toggleMixer(); commandManager.commandStatusChanged(); };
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
    arrange.onClipClicked = [this] (juce::uint64 clip)
    {
        // The piano roll shows what is selected, so nobody edits another clip by mistake.
        if (clip == openMidiClipId || ! session.findMidiClip (clip))
            return;
        openMidiClipId = clip;
        view.getWorkspaces().getPianoRoll().setContent (makePianoRollContent());
    };
    arrange.onTrackSelected = [this] (juce::uint64 track) { view.getWorkspaces().getMixView().setHighlightedTrack (track); };

    auto& pianoRoll = view.getWorkspaces().getPianoRoll();
    pianoRoll.onAddNote = [this] (juce::uint64 clip, PianoRollNote n) { (void) addNote (clip, n); };
    pianoRoll.onChangeNotes = [this] (juce::uint64 clip, std::vector<PianoRollNote> from, std::vector<PianoRollNote> to)
    {
        (void) changeNotes (clip, from, to);
    };
    pianoRoll.onDeleteNotes = [this] (juce::uint64 clip, std::vector<PianoRollNote> notes) { (void) deleteNotes (clip, notes); };
    pianoRoll.onQuantize = [this] (juce::uint64 clip, std::vector<PianoRollNote> notes, double grid) { (void) quantizeNotes (clip, notes, grid); };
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
    // Track selection and the displayed record indicator are view state. Recording
    // targets the selected track directly in toggleRecording(); do not mutate Edit here.
    arrange.onMoveClip = [this] (juce::uint64 clip, juce::uint64 track, double start) { (void) moveClip (clip, track, start); };
    arrange.onMoveClips = [this] (std::vector<ClipMoveRequest> moves) { (void) moveClips (std::move (moves)); };
    arrange.onTrimClip = [this] (juce::uint64 clip, double start, double length) { (void) trimClip (clip, start, length); };
    arrange.onFilesDropped = [this] (const juce::StringArray& files, juce::uint64 track, double start) { (void) importFiles (files, track, start); };
    arrange.onPositionClicked = [this] (double seconds)
    {
        if (session.isRecording())
            return;   // the recording keeps its own position
        session.setPositionSeconds (seconds);
        refreshPosition();
    };

    // M6b: the AI assistant in AI Studio. Its tools build the same commands as the UI.
    agent::ProjectActions projectActions;
    projectActions.createNew = [this]
    {
        if (document.hasUnsavedChanges()) return core::Result::fail ("Cannot create a project while there are unsaved changes");
        startNewProject(); return core::Result::ok();
    };
    projectActions.open = [this] (const std::filesystem::path& path)
    {
        if (document.hasUnsavedChanges()) return core::Result::fail ("Cannot open a project while there are unsaved changes");
        return openProjectFolder (toFile (path));
    };
    projectActions.save = [this] (const std::optional<std::filesystem::path>& path)
    {
        finishPendingEdit();
        const auto result = path ? document.saveAs (*path) : document.save();
        if (result.wasOk()) updateRecordingFolder();
        return result;
    };
    if (auto r = agent::registerDawTools (aiTools, session, document, std::move (projectActions)); r.failed())
        jassertfalse;   // a tool spec is broken: a programming error, caught by the tests
    registerBodyTools();
    aiAgent = std::make_unique<agent::Agent> (aiTools, document.getCommandBus());
    mcpServer = std::make_unique<agent::McpServer> (*aiAgent, static_cast<agent::ApprovalHandler&> (*this), core::getBuildInfo().version.toString());
    mcpServer->getRoom().onMessage = [this] (const agent::StudioRoom::Message& m)
    {
        view.getLightView().addMessage (juce::String::fromUTF8 ((m.byUser ? m.from : agent::McpServer::displayName (m.from)).c_str()), juce::String::fromUTF8 (m.text.c_str()), m.byUser);
        mcpServer->answerListeners();
        if (! m.byUser && mcpServer->getRoom().getRemaining() == 0)
            view.showStatusMessage (juce::String::fromUTF8 ("AI 们聊很多了，先停一下：你说一句，他们就能继续"));
    };
    mcpSocket = std::make_unique<agent::McpSocketServer> (*mcpServer, [] (std::function<void()> f)
    {
        juce::MessageManager::callAsync (std::move (f));
    });
    mcpConnectionFile = agent::McpSocketServer::connectionFile();
    feedbackFile = mcpConnectionFile.getSiblingFile ("Feedback.txt");
    {
        auto& panel = view.getWorkspaces().getAssistantPanel();
        // Deferred: the change refreshes the panel whose control is still busy with this click.
        std::weak_ptr<bool> alive = aliveToken;
        const auto later = [alive] (std::function<void()> f)
        {
            juce::MessageManager::callAsync ([alive, f = std::move (f)] { if (! alive.expired()) f(); });
        };
        panel.onPlanetNamed = [this] (const juce::String& id, const juce::String& name)
        {
            if (const auto* p = planets.find (id); p != nullptr && p->name != name.trim())
            {
                planets.rename (id, name);
                planetsChanged();
            }
        };
        panel.onPlanetAiChosen = [this] (const juce::String& id, const juce::String& ai) { planets.putIn (id, ai); planetsChanged(); };
        panel.onPlanetRemoved = [this, later] (const juce::String& id) { later ([this, id] { planets.remove (id); planetsChanged(); }); };
        view.getWorkspaces().getAIStudio().getSky().onCreate = [this] { (void) createPlanet(); };
        panel.onPreview = [this] (const juce::String& text)
        {
            // In the studio the big planet leads everybody: they all hear what is said to it.
            // Except when it is not about music at all: that goes to nobody.
            const bool toAll = view.getLightView().isOpen() && talkingTo.isEmpty()
                            && agent::SmallTalk::classify (text.toStdString()) != agent::TalkKind::distress;
            if (! (toAll && tellTheRoom (text)))
                view.getLightView().addMessage ({}, text, true);
            aloud = {};
            standInAnswered = false;
            answerIsOpen = true;
            if (! conduct (text))
                (void) previewAiRequest (text);
        };
        panel.onApply = [this] { answerIsOpen = true; (void) applyAiChange(); };
        panel.onCancel = [this] { cancelAiChange(); };
        panel.onUndo = [this] { (void) undoAiChange(); };
        panel.onMcpToggled = [this] (bool on) { (void) setMcpEnabled (on, true); };
        panel.onAutoApplyToggled = [this] (bool on) { setAiActsUnasked (on, true); };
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
        view.getTransportBar().setMixerOpen (w == Workspace::mix);
        view.showStatusMessage (getWorkspaceName (w) + " workspace");
        // The effects the user installed are to be in "+ FX" without having to look for them.
        if (w == Workspace::mix && homeSettingsPersist && ! pluginsLookedFor)
            startPluginScan (true);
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
    historyListener = document.getCommandBus().addListener ([this] { operations.historyMoved (document.getCommandBus(), [this] { return readForRecord(); }); });
    updateRecordingFolder();

    session.getEngineHost().getAudioDeviceManager().addChangeListener (this);
    view.setBuildStatus (describeStatus (session.getEngineHost()));

    commandManager.registerAllCommandsForTarget (this);
    commandManager.registerAllCommandsForTarget (juce::JUCEApplication::getInstance());   // Quit
    commandManager.setFirstCommandTarget (this);
    view.addKeyListener (commandManager.getKeyMappings());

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

AppController::~AppController()
{
    *alive = false;
    document.getCommandBus().removeListener (historyListener);
   #if AURORA_HAND_VISION
    handCamera.reset();
   #endif
    band.reset();         // ends the players it started
    pluginScan.reset();   // stops a running scan first
    analyser.reset();     // cancels a running analysis and joins its thread
    stopTimer();
    if (aiThinkingCancel != nullptr)
        *aiThinkingCancel = true;
    modelDownload.reset();                       // cancels and waits for the download thread
    aiWorker.removeAllJobs (true, 60000);        // a model answer in progress stops at the next token
    if (mcpSocket != nullptr)
        mcpSocket->stop();   // no MCP message arrives after this
    bodyMicSender.reset();
    bodyServer->stop();
    session.getEngineHost().getAudioDeviceManager().removeAudioCallback (bodyAudio.get());
    bodyAudio.reset();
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
    shownAsPlaying = session.isPlaying() && ! session.isRecording();
    transport.setPlaying (shownAsPlaying);
    shownAsRecording = session.isRecording();
    transport.setRecording (shownAsRecording);
    if (! masterDragOpen)
        transport.setMasterVolumeDb (session.getMasterVolumeDb());   // after undo/redo/open

    view.getWorkspaces().getArrangeView().setContent (makeTimelineContent());
    view.getWorkspaces().getArrangeView().setAutomationContent (makeAutomationContent());
    if (! session.getAudioTracks().empty())
        view.getHomeScreen().setCanResume (true);   // e.g. an AI wrote something while the start screen was open
    view.getWorkspaces().getPianoRoll().setContent (makePianoRollContent());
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
        content.tracks.push_back ({ t.trackId, juce::String::fromUTF8 (t.name.c_str()), t.muted, t.solo, t.recordArmed,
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
    projectChords = agent::findProjectChords (session, s).chords;
    for (const auto& c : projectChords)
        content.chords.push_back ({ session.beatsToSeconds (c.startBeat), session.beatsToSeconds (c.endBeat), juce::String (c.name) });
    content.tempoBpm = s.tempoBpm;
    content.beatsPerBar = s.timeSignature.numerator;
    content.beatUnit = s.timeSignature.denominator;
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
    content.songStartBeat = clip->startBeat;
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
    content.scanning = isScanningPlugins();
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
        operations.left ("The project changed after the preview");
        aiPending = {};
        declineMcpRequest ("The project changed before the user approved it; read the project again and propose the change again");
        panel.clearPreview();
        panel.showMessage (juce::String::fromUTF8 ("工程在预览之后变过了，请再说一次。"), true);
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

void AppController::showAiPreview (const juce::String& from, const juce::String& plain)
{
    AssistantPreview preview;
    preview.from = from;
    preview.plain = plain;
    preview.summary = (from.isNotEmpty() ? "[" + from + "]  " : juce::String())
                    + juce::String::fromUTF8 (aiPending.getPlan().summary.c_str());
    operations.proposed (aiPending.getPlan().toJson());
    const auto lines = aiPending.describeSteps();
    for (std::size_t i = 0; i < lines.size(); ++i)
        preview.steps.push_back ({ juce::String::fromUTF8 (lines[i].c_str()), aiPending.isCheckedWhenRun (i),
                                   juce::String::fromUTF8 (aiPending.getExplanation (i).c_str()) });

    auto& panel = view.getWorkspaces().getAssistantPanel();
    panel.showPreview (preview);
    panel.showMessage (juce::String::fromUTF8 ("先看看步骤，没问题再按「套用」。"), false);
}

core::Result AppController::previewAiRequest (const juce::String& request)
{
    auto& panel = view.getWorkspaces().getAssistantPanel();
    const bool wasShown = ! aiPending.isEmpty();
    // "Yes" to what is shown. An AI app's proposal still needs the press: the word may have been meant for somebody else.
    if (wasShown && ! mcpAnswer && agent::brain::saysDoIt (request.toStdString()))
        return applyAiChange();
    playAfterApply = false;
    declineMcpRequest ("The user typed another request in AURORA instead");
    operations.left (wasShown && agent::brain::saysLeaveIt (request.toStdString()) ? "The user did not want it" : "The user said something else instead");
    operations.setTurn ("aurora", request.toStdString());
    aiPending = {};
    panel.clearPreview();

    stopThinking();

    // "Leave it" is about what is shown, not about the change before that.
    if (wasShown && agent::brain::saysLeaveIt (request.toStdString()))
    {
        brainTalk().lastWasNotDone();
        panel.showAnswer (request, juce::String::fromUTF8 ("好，先不改。"));
        return core::Result::ok();
    }

    // Talk before anything else: "hello" is not a command AURORA cannot do, and
    // what a user in distress writes goes to no model and no cloud.
    const bool brainTalks = canBrainTalk();
    if (brainTalks)
        wakeBrain();   // it may have gone to sleep; written answers do not wait for it
    const bool standsIn = brainTalks && isStandingIn();
    if (const auto talk = agent::SmallTalk::classify (request.toStdString());
        talk != agent::TalkKind::none && ! (brainTalks && answering().isAwake() && agent::brain::mayAnswer (talk))
        && ! (standsIn && talkingTo.isNotEmpty() && talk != agent::TalkKind::distress))   // the written lines are Aurora's
    {
        panel.showAnswer (request, juce::String::fromUTF8 (agent::SmallTalk::answer (talk).c_str()));
        return core::Result::ok();
    }
    // Looking something up goes online only when the user asks for it.
    // A stand-in that is online anyway can look up everything, not only the encyclopedia.
    if (const bool gptLooksUp = standsIn && webLookupAllowed && answering().getSetup().online && answering().getSetup().tools;
        ! standsIn && brainTalks && webLookupAllowed && mayAskHelper()
        && (agent::WebLookup::isAskedFor (request.toStdString()) || agent::brain::needsToday (request.toStdString())))
    {
        askBrain (request, true);
        return core::Result::ok();
    }
    else if (! gptLooksUp && agent::WebLookup::isAskedFor (request.toStdString()))
    {
        lookUp (request);
        return core::Result::ok();
    }
    if (const auto button = agent::brain::buttonFor (request.toStdString()))
        return pressButton (*button, request);

    const bool aboutWork = agent::SmallTalk::isAboutWork (request.toStdString());

    // A brain with tools understands a whole wish; the rules would do the part they know
    // and drop the rest. They only keep what is short and plain, and what AURORA's buttons do.
    if (standsIn && answering().getSetup().tools)
    {
        agent::HelpAnswer known;
        const auto text = request.toStdString();
        const bool aboutButtons = agent::HelpKnowledge::asksHow (text) && agent::HelpKnowledge::answer (text, known);
        agent::Plan plan;
        bool notUnderstood = false;
        const bool plain = request.length() <= 16 && ! agent::SmallTalk::isNotAnOrder (text)
                        && agent::RuleBasedIntentParser().parse (text, aiTools, plan, notUnderstood).wasOk() && agent::brain::isPlain (plan);
        if (! aboutButtons && ! plain)
        {
            askBrain (request);
            return core::Result::ok();
        }
    }

    // "Write four bars of C G Am F with drums": Aurora does it, checks it and tries again.
    if (agent::Json project; aiAgent->read ("get_project", agent::Json::object(), project).wasOk())
        if (const auto wish = agent::parts::read (request.toStdString(), project); ! standsIn && wish.isForMe())
        {
            if (! wish.goal)
            {
                panel.showAnswer (request, juce::String::fromUTF8 (wish.question.c_str()));
                return core::Result::ok();
            }
            const auto work = agent::parts::plan (*wish.goal, project, 0);
            if (const auto r = aiAgent->prepare (work, aiPending); r.failed())
            {
                operations.refused (work.toJson(), r.getError());
                panel.showMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
                return r;
            }
            aiGoal = wish.goal;
            aiGoalPlan = aiPending.getPlan().toJson();
            showAiPreview ({}, juce::String::fromUTF8 (agent::parts::describe (*wish.goal).c_str()));
            return core::Result::ok();
        }

    // A question nobody here can answer: offer to look it up, and wait for the user's press.
    const auto lookUpCommand = webLookupAllowed ? juce::String::fromUTF8 (agent::WebLookup::commandFor (request.toStdString()).c_str()) : juce::String();
    const auto offer = lookUpCommand.isEmpty() ? juce::String()
                                               : juce::String::fromUTF8 ("\n\n要我上网查吗？按「上网查」，我只把这句话送给维基百科。");

    if (agent::HelpKnowledge::classify (request.toStdString()) == agent::AssistantIntent::question)
    {
        if (agent::HelpAnswer known; brainTalks && ! (agent::HelpKnowledge::asksHow (request.toStdString()) && agent::HelpKnowledge::answer (request.toStdString(), known)))
        {
            askBrain (request);
            return core::Result::ok();
        }
        if (cloudSettings.isUsable() && ! brainTalks)
            return askCloudModel (request, "Answering a DAW question");
        agent::HelpAnswer answer;
        if (agent::HelpKnowledge::answer (request.toStdString(), answer))
            panel.showAnswer (request, juce::String::fromUTF8 (answer.answer.c_str()), juce::String::fromUTF8 (answer.suggestedCommand.c_str()));
        else if (! aboutWork)
            panel.showAnswer (request, juce::String::fromUTF8 (agent::SmallTalk::cannotChatYet().c_str()) + offer, lookUpCommand);
        else
        {
            juce::StringArray available;
            for (const auto& topic : agent::HelpKnowledge::topics())
                available.add (juce::String::fromUTF8 (topic.c_str()));
            panel.showAnswer (request, juce::String::fromUTF8 ("我暂时找不到相关说明。你可以问：") + available.joinIntoString (juce::String::fromUTF8 ("、")) + juce::String::fromUTF8 ("。") + offer, lookUpCommand);
        }
        return core::Result::ok();
    }

    // "What happens if I delete the piano?" and "I deleted the piano yesterday" change nothing.
    if (aboutWork && agent::SmallTalk::isNotAnOrder (request.toStdString()))
    {
        if (brainTalks)   // it may talk about it; Talk::read lets nothing happen
        {
            askBrain (request);
            return core::Result::ok();
        }
        panel.showAnswer (request, juce::String::fromUTF8 (agent::SmallTalk::didNothing().c_str()));
        return core::Result::ok();
    }

    agent::Plan plan;
    bool notUnderstood = false;
    auto result = agent::RuleBasedIntentParser().parse (request.toStdString(), aiTools, plan, notUnderstood);

    if (result.failed() && notUnderstood && brainTalks)
    {
        askBrain (request);
        return core::Result::ok();
    }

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

    agent::Json project;
    if (aiAgent->read ("get_project", agent::Json::object(), project).failed())
        project = nullptr;
    if (result.wasOk())
    {
        agent::brain::finishRulePlan (plan, request.toStdString(), project);
        result = aiAgent->prepare (plan, aiPending);
        if (result.wasOk())
            brainTalk().remember (request.toStdString(), plan, project);
    }

    if (result.failed())
    {
        if (! notUnderstood)
            operations.refused (plan.toJson(), result.getError());
        if (! notUnderstood)
            brainTalk().rememberQuestion (request.toStdString(), result.getError());   // "速度要多少？" - "120"
        if (notUnderstood && ! aboutWork)
        {
            panel.showAnswer (request, juce::String::fromUTF8 (agent::SmallTalk::cannotChatYet().c_str()));
            return core::Result::ok();
        }
        panel.showMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        return result;
    }

    showAiPreview ({});
    return result;
}

/** The notes about what is asked, for whoever answers. */
agent::Json AppController::notesFor (const juce::String& request) const
{
    auto found = agent::Json::array();
    if (notebookOn)
        for (const auto& n : learned.find (request.toStdString()))
            found.push_back ({ { "asked", n.asked }, { "text", n.text }, { "date", n.date } });
    return found;
}

void AppController::takeNote (const agent::brain::Reply& reply, const char* by)
{
    if (! notebookOn)
        return;
    notebook::Note n { 0, reply.lookedUp, reply.text, juce::Time::getCurrentTime().formatted ("%Y-%m-%d").toStdString(), by, {} };
    for (const auto& s : reply.sources)
        n.sources.push_back ({ s.title, s.url });
    if (learned.add (std::move (n)) != 0)
        storeNotes();
}

void AppController::storeNotes()
{
    if (notebookFile == juce::File())
        return;   // no settings are kept (self-check)
    if (notebookFile.getParentDirectory().createDirectory().failed() || ! notebookFile.replaceWithText (juce::String::fromUTF8 (learned.toJson().c_str()), false, false, "\n"))
        view.showStatusMessage (juce::String::fromUTF8 ("学习笔记本存不进去：") + notebookFile.getFullPathName(), true);
}

void AppController::showNotebook()
{
    NotebookView::show (learned, notebookOn,
                        { [this] (int id) { if (learned.remove (id)) storeNotes(); },
                          [this] { learned.clear(); storeNotes(); },
                          [this] (bool on) { setNotebookOn (on); } }, &view);
}

void AppController::lookUp (const juce::String& request)
{
    auto& panel = view.getWorkspaces().getAssistantPanel();
    const auto show = [&] (const std::string& text) { panel.showAnswer (request, juce::String::fromUTF8 (text.c_str())); };
    if (! webLookupAllowed)
        return show (agent::WebLookup::switchedOff());
    const auto query = agent::WebLookup::queryFrom (request.toStdString());
    if (query.empty())
        return show (agent::WebLookup::whatToLookUp());
    if (agent::WebLookup::isTooLong (query))
        return show (agent::WebLookup::tooLong());

    const auto serial = ++aiRequestSerial;
    auto cancelFlag = std::make_shared<std::atomic<bool>> (false);
    aiThinkingCancel = cancelFlag;
    panel.setThinking (true);
    panel.showMessage (juce::String::fromUTF8 ("正在维基百科查「") + juce::String::fromUTF8 (query.c_str()) + juce::String::fromUTF8 ("」……"), false);

    std::weak_ptr<bool> stillThere = aliveToken;
    aiWorker.addJob ([this, stillThere, serial, cancelFlag, request, query, web = agent::WebLookup::request (query, webLookupSite)]
    {
        int status = 0;
        std::string body;
        const auto sent = agent::cloud::getText (web, 15000, cancelFlag.get(), status, body);
        const auto found = agent::WebLookup::answer (query, sent.failed() ? 0 : status, body);
        juce::MessageManager::callAsync ([this, stillThere, serial, request, found]
        {
            if (stillThere.expired() || serial != aiRequestSerial)
                return;
            aiThinkingCancel = nullptr;
            auto& p = view.getWorkspaces().getAssistantPanel();
            p.setThinking (false);
            p.showAnswer (request, juce::String::fromUTF8 (found.text.c_str()), {}, juce::String::fromUTF8 (found.source.c_str()));
        });
    });
}

//==============================================================================
// Local model (M6d)

bool AppController::isLocalModelAvailable() const
{
   #if AURORA_HAS_LOCAL_LLM
    return localModelAllowed && (agent::findAssistantBrain().isValid() || agent::isLocalModelInstalled (agent::defaultLocalModel()));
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
    panel.showMessage (juce::String::fromUTF8 (localPlannerLoaded ? "Aurora 在想……" : "Aurora 在想……第一次要等久一点。"), false);

    const auto text = request.toStdString();
    // The project's own assistant first, else the general model.
    const auto ownBrain = agent::findAssistantBrain();
    const auto modelFile = ownBrain.isValid() ? ownBrain.base : agent::localModelFile (agent::defaultLocalModel());
    agent::LocalLlmPlanner::Options options;
    if (ownBrain.isValid())
    {
        options.contextTokens = 1536;
        options.maxOutputTokens = 160;
        options.adapterFile = std::filesystem::path (ownBrain.adapter.getFullPathName().toWideCharPointer());
        options.adapterPrompt = ownBrain.systemPrompt;
    }
    const juce::String who ("Aurora");   // whichever model answers, to the user it is Aurora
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
            result = agent::LocalLlmPlanner::load (std::filesystem::path (modelFile.getFullPathName().toWideCharPointer()), loaded, options);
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

        juce::MessageManager::callAsync ([this, alive, serial, result, plan, text, loadFailed, modelFile, who, own = ownBrain.isValid()]
        {
            if (alive.expired())
                return;

            if (loadFailed && ! own)
            {
                // A file that does not load is offered for download again.
                agent::forgetLocalModel (modelFile);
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
                if (! own && cloudSettings.isUsable())   // its own questions are for the user
                {
                    (void) askCloudModel (juce::String::fromUTF8 (text.c_str()),
                                   "Aurora could not (" + juce::String::fromUTF8 (r.getError().c_str()) + ")");
                    return;
                }

                if (! loadFailed && ! agent::SmallTalk::isAboutWork (text))
                {
                    p.showAnswer (juce::String::fromUTF8 (text.c_str()), juce::String::fromUTF8 (agent::SmallTalk::cannotChatYet().c_str()));
                    return;
                }

                p.showMessage (who + ": " + juce::String::fromUTF8 (r.getError().c_str())
                                   + (loadFailed && ! own ? juce::String::fromUTF8 (" 请在 View 菜单重新下载 Aurora 的小助手。") : juce::String()), true);
                return;
            }

            operations.setTurn (who.toStdString(), text);
            showAiPreview (who);
        });
    });
   #else
    juce::ignoreUnused (request);
   #endif
}

void AppController::downloadOrCancelLocalModel()
{
    if (modelDownload != nullptr && modelDownload->isRunning())
    {
        modelDownload->cancel();
        return;
    }

    const auto zh = [] (const char* utf8) { return juce::String::fromUTF8 (utf8); };
    const auto& info = agent::defaultLocalModel();
    modelDownload = std::make_unique<agent::LocalModelDownload> (info, agent::localModelFile (info),
                                                                [] (std::function<void()> f) { juce::MessageManager::callAsync (std::move (f)); });
    std::weak_ptr<bool> alive = aliveToken;
    view.showStatusMessage (zh ("正在下载 Aurora 的小助手……"));

    modelDownload->start ([this, alive, zh] (double progress)
                          {
                              if (! alive.expired() && progress >= 0.0)
                                  view.showStatusMessage (zh ("正在下载 Aurora 的小助手：") + juce::String (juce::roundToInt (progress * 100.0)) + "%");
                          },
                          [this, alive, zh] (core::Result result)
                          {
                              if (alive.expired())
                                  return;
                              view.showStatusMessage (result.wasOk() ? zh ("Aurora 的小助手好了，现在听得懂更多说法。")
                                                                     : zh ("Aurora 的小助手没有下载好：") + juce::String::fromUTF8 (result.getError().c_str()),
                                                      result.failed());
                              refreshAgents();
                          });
}

void AppController::requestApproval (std::uint64_t ticket, agent::PendingChange change, const std::string& clientName,
                                     std::function<void (const agent::ExecutionReport&)> done)
{
    // One request at a time: a newer one replaces the one still waiting.
    declineMcpRequest ("Another request replaced it before the user decided");
    playAfterApply = false;
    stopThinking();

    aiPending = std::move (change);
    mcpAnswer = std::move (done);
    mcpTicket = ticket;

    const auto client = juce::String::fromUTF8 (clientName.c_str());
    operations.left ("Another request came first");
    operations.setTurn (clientName, {});
    showAiPreview (client);
    if (aiActsUnasked && ! playtestAutoApprove && agent::mayRunUnasked (aiPending.getPlan(), aiTools))
    {
        // The same path as Apply; the status bar says what was done.
        if (auto r = applyAiChange(); r.failed() && mcpAnswer)
        {
            operations.left (r.getError());
            aiPending = {};
            view.getWorkspaces().getAssistantPanel().clearPreview();
            declineMcpRequest (r.getError());   // e.g. recording: it must not wait for a press nobody was asked for
        }
    }
    else if (playtestAutoApprove)
    {
        view.showStatusMessage (client + " proposes a change: applying automatically for playtest");
        (void) applyAiChange();   // follows the same validation, stale-project and CommandBus path as Apply
    }
    else
    {
        view.showAssistantPopup (true);   // the question shows wherever the user is
        view.showStatusMessage (client + " proposes a change: apply it or not, in the conversation");
    }
}

void AppController::withdrawApproval (std::uint64_t ticket, const std::string& reason)
{
    if (! mcpAnswer || ticket != mcpTicket)
        return;   // already decided, or replaced by a newer request

    operations.left (reason);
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

    const auto plan = aiPending.getPlan();
    auto& bus = document.getCommandBus();
    const auto positionBefore = bus.getHistoryPosition();
    const auto stateBefore = operations.isOpen() ? readForRecord() : agent::Json();
    operations.begins();
    if (const auto goal = std::exchange (aiGoal, std::nullopt); goal && ! mcpAnswer && plan.toJson() == aiGoalPlan)
    {
        const auto listen = [this] (int track, double fromBeat, double toBeat) -> double
        {
            const auto tracks = session.getAudioTracks();
            if (session.isPlaying())   // listening would stop the music
                return -1.0;
            if (track < 1 || track > static_cast<int> (tracks.size()))
                return -1.0;
            return session.measureTrackPeak (tracks[static_cast<std::size_t> (track) - 1].trackId,
                                             session.beatsToSeconds (fromBeat), session.beatsToSeconds (toBeat));
        };
        const auto outcome = agent::parts::workUntilRight (*aiAgent, *goal, std::move (aiPending), listen);
        aiPending = {};
        if (operations.isOpen())
        {
            agent::ExecutionReport done;
            done.succeeded = outcome.good;
            done.error = outcome.good ? std::string() : outcome.text;
            done.stepsApplied = outcome.good ? plan.steps.size() : 0;
            operations.ran (done, stateBefore, readForRecord(), positionBefore, bus.getHistoryPosition());
        }
        panel.clearPreview();
        refreshViews();
        const auto text = juce::String::fromUTF8 (outcome.text.c_str());
        brainTalk().remember (goal->request, outcome.text);
        panel.showAnswer (juce::String::fromUTF8 (goal->request.c_str()), text);
        panel.showMessage (juce::String::fromUTF8 (outcome.good ? "写好了，检查过了。" : "没做成，看上面的说明。"), ! outcome.good);
        view.showStatusMessage (juce::String::fromUTF8 (outcome.good ? "写好了，检查过了" : "没做成，看 Aurora 的说明"), ! outcome.good);
        return outcome.good ? core::Result::ok() : core::Result::fail (outcome.text);
    }

    const auto report = aiAgent->approve (std::move (aiPending));
    aiPending = {};
    if (operations.isOpen())
        operations.ran (report, stateBefore, readForRecord(), positionBefore, bus.getHistoryPosition());
    auto answer = std::exchange (mcpAnswer, nullptr);
    panel.clearPreview();
    refreshViews();

    if (answer)
        answer (report);
    else if (report.succeeded)
        brainTalk().lastWasDone();

    aloud = juce::String::fromUTF8 (report.succeeded ? "好了。" : "没做成，什么都没有改。");
    if (std::exchange (playAfterApply, false) && report.succeeded && ! session.isPlaying())
    {
        session.setPositionSeconds (session.beatsToSeconds (playFromBeat));
        togglePlayPause();
    }

    if (! report.succeeded)
    {
        const auto text = juce::String::fromUTF8 ("没有改动任何东西。") + juce::String::fromUTF8 (report.error.c_str());
        panel.showMessage (text, true);
        view.showStatusMessage (text, true);
        return core::Result::fail (report.error);
    }

    // Look again instead of believing it: does the project now say what was asked?
    // (Only the last step: an earlier one may have been changed on purpose by it.)
    if (agent::Json after; ! plan.steps.empty() && aiAgent->read ("get_project", agent::Json::object(), after).wasOk())
    {
        std::string found;
        if (const auto r = agent::adapter::lookBack (plan.steps.back(), after, found); r.failed())
        {
            const auto text = juce::String::fromUTF8 ("改了，但回头一看不对：") + juce::String::fromUTF8 (r.getError().c_str())
                            + juce::String::fromUTF8 ("。可以按 Ctrl+Z 撤销。");
            panel.showMessage (text, true);
            view.showStatusMessage (text, true);
            return core::Result::ok();
        }
        if (! found.empty() && plan.steps.size() == 1)
        {
            panel.showMessage (juce::String::fromUTF8 ("改好了，我回头看过：") + juce::String::fromUTF8 (found.c_str())
                                   + juce::String::fromUTF8 ("。不满意可以按 Ctrl+Z 撤销。"), false);
            view.showStatusMessage (juce::String::fromUTF8 (report.undoDescription.c_str()));
            return core::Result::ok();
        }
    }

    const auto text = juce::String::fromUTF8 ("改好了，一共 ") + juce::String (report.stepsApplied)
                    + juce::String::fromUTF8 (" 步。不满意可以按 Ctrl+Z 全部撤销。");
    panel.showMessage (text, false);
    view.showStatusMessage (juce::String::fromUTF8 (report.undoDescription.c_str()));
    return core::Result::ok();
}

void AppController::cancelAiChange()
{
    const bool wasThinking = view.getWorkspaces().getAssistantPanel().isThinking();
    if (! aiPending.isEmpty() && ! mcpAnswer)
        brainTalk().lastWasNotDone();
    stopThinking();
    operations.left ("The user did not want it");
    aiPending = {};
    playAfterApply = false;
    declineMcpRequest ("The user pressed Cancel");
    auto& panel = view.getWorkspaces().getAssistantPanel();
    panel.clearPreview();
    panel.showMessage (juce::String::fromUTF8 (wasThinking ? "停下了，没有改动任何东西。" : "好，先不改。"), false);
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
    panel.showMessage (result.wasOk() ? juce::String::fromUTF8 ("刚才的 AI 改动已经撤销。")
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

    const bool helpQuestion = agent::HelpKnowledge::classify (request.toStdString()) == agent::AssistantIntent::question;
    const auto systemPrompt = helpQuestion
        ? std::string ("You are AURORA, a digital audio workstation assistant. Answer the user's DAW question clearly and concisely in the user's language. Explain steps, but never claim to have changed the project. Project summary (JSON; no audio or file paths): ")
            + project.dump (-1, ' ', false, agent::Json::error_handler_t::replace)
        : agent::llm::buildSystemPrompt (aiTools, project);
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

        juce::MessageManager::callAsync ([this, alive, serial, result, answer, text, helpQuestion]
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

            if (helpQuestion)
            {
                if (result.failed())
                    p.showMessage ("Cloud model: " + juce::String::fromUTF8 (result.getError().c_str()), true);
                else
                    p.showAnswer (juce::String::fromUTF8 (text.c_str()), juce::String::fromUTF8 (answer.text.c_str()));
                return;
            }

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

            operations.setTurn ("Cloud model", text);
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
    refreshAgents();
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
    constexpr const char* aiActsKey = "mcpActsUnasked";
    constexpr const char* planetsKey = "planets";
    constexpr const char* webLookupKey = "webLookupAllowed";
    constexpr const char* notebookKey = "learningNotebook";
    constexpr const char* askHelperKey = "auroraAsksGpt";
    constexpr const char* newBrainKey = "newBrain";
    constexpr const char* standInKey = "standIn";
    constexpr const char* cloudEnabledKey = "cloudEnabled";
    constexpr const char* cloudApiKeyKey = "cloudApiKey";
    constexpr const char* cloudModelKey = "cloudModel";
    constexpr const char* cloudLimitKey = "cloudMonthlyRequestLimit";
}

void AppController::setNotebookOn (bool on)
{
    notebookOn = on;
    if (cloudSettingsPersist)
    {
        juce::PropertiesFile settings (assistantSettingsOptions());
        settings.setValue (notebookKey, on);
        (void) settings.saveIfNeeded();
    }
}

void AppController::setHelperAllowed (bool allowed)
{
    helperAllowed = allowed;
    if (! allowed && ! isStandingIn())
    {
        cancelAiChange();   // a question on its way is stopped too
        standIn.sleep();
    }
    if (cloudSettingsPersist)
    {
        juce::PropertiesFile settings (assistantSettingsOptions());
        settings.setValue (askHelperKey, allowed);
        (void) settings.saveIfNeeded();
    }
}

void AppController::setWebLookupAllowed (bool allowed)
{
    webLookupAllowed = allowed;
    if (! allowed)
        cancelAiChange();   // one on its way is stopped too
    if (cloudSettingsPersist)
    {
        juce::PropertiesFile settings (assistantSettingsOptions());
        settings.setValue (webLookupKey, allowed);
        (void) settings.saveIfNeeded();
    }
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
        mcpServer->forgetClients();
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

void AppController::setAiActsUnasked (bool on, bool remember)
{
    aiActsUnasked = on;
    if (remember)
    {
        juce::PropertiesFile settings (assistantSettingsOptions());
        settings.setValue (aiActsKey, on);
        settings.saveIfNeeded();
    }
    view.getWorkspaces().getAssistantPanel().setAutoApplyState (on);
    refreshMcpState();
    commandManager.commandStatusChanged();
}

void AppController::registerBodyTools()
{
    const auto add = [this] (std::string name, std::string description, std::vector<agent::ToolParameter> parameters,
                             std::function<core::Result (const agent::Json&, std::string&)> act)
    {
        agent::Tool t;
        t.spec.name = std::move (name);
        t.spec.description = std::move (description);
        t.spec.parameters = std::move (parameters);
        t.spec.modifiesProject = false;
        t.spec.requiresApproval = true;
        t.act = std::move (act);
        if (aiTools.add (std::move (t)).failed())
            jassertfalse;
    };
    using Type = agent::ParameterType;

    add ("transport", "Play or stop the project, or move the playhead.",
         { { "action", Type::string, "play, stop, or locate (only move)", true, std::nullopt, std::nullopt, { "play", "stop", "locate" } },
           { "beat", Type::number, "Move the playhead to this project beat first, 0 = the beginning", false, 0.0, 1000000.0, {} } },
         [this] (const agent::Json& args, std::string& result)
         {
             if (session.isRecording())
                 return core::Result::fail ("Recording: only the user stops a recording");
             const auto action = args.at ("action").get<std::string>();
             if (action == "locate" && ! args.contains ("beat"))
                 return core::Result::fail ("locate needs a beat");
             if (action == "stop" && session.isPlaying())
                 togglePlayPause();
             if (args.contains ("beat"))
             {
                 session.setPositionSeconds (session.beatsToSeconds (args.at ("beat").get<double>()));
                 refreshPosition();
             }
             if (action == "play")
             {
                 if (! view.getLightView().isOpen())   // there the players join in with it
                     view.showHomeScreen (false);
                 if (! session.isPlaying())
                     togglePlayPause();
             }
             result = action == "play" ? "Playing" : action == "stop" ? "Stopped" : "Moved the playhead";
             return core::Result::ok();
         });

    using Player = jam::Player;
    std::vector<agent::ToolParameter> light {
        { "open", Type::boolean, "Show the light instrument, or close it", false, std::nullopt, std::nullopt, {} },
        { "band", Type::string, "start or stop the four players", false, std::nullopt, std::nullopt, { "start", "stop" } },
        { "key", Type::string, "Tonic: C, C#, D, ... B", false, std::nullopt, std::nullopt, { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" } },
        { "minor", Type::boolean, "Minor instead of major", false, std::nullopt, std::nullopt, {} },
        { "energy", Type::integer, "How hard the players play, 0-100; 50 = their own way", false, 0.0, 100.0, {} },
        { "style", Type::string, "How all of them play. own = freely, by what the user plays; a style brings its own chords (blues: twelve bars of seventh chords) unless you name some", false, std::nullopt, std::nullopt,
          { "own", "blues", "jazz", "rock", "funk", "bossa", "lofi", "house", "ballad" } },
        { "chords", Type::string, "One chord per bar, up to 32, round and round: names (\"C7 F7 G7\") or degrees (\"1 5 6 4\"); \"listen\" = the style's own, or they follow the user", false, std::nullopt, std::nullopt, {} } };
    constexpr std::array<const char*, jam::numPlayers> playerNames { "drums", "bass", "piano", "strings" };
    for (const auto* n : playerNames)
        light.push_back ({ n, Type::boolean, "This player plays (true) or rests (false)", false, std::nullopt, std::nullopt, {} });
    light.push_back ({ "manner", Type::string, "mixed = a new way every few bars, together = all at once, turns = one phrase each", false, std::nullopt, std::nullopt, { "mixed", "together", "turns" } });
    add ("light_instrument", "The improvisation studio: the user plays in the air. An optional rule-based accompaniment of four parts listens and answers; it is off until started. Direct it: which parts play, key, chords, energy.",
         std::move (light), [this, playerNames] (const agent::Json& args, std::string& result)
         {
             auto& instrument = view.getLightInstrument();
             if (args.contains ("chords") && args.at ("chords").get<std::string>() != "listen")
             {
                 auto test = instrument.getSong();   // nothing changes when they cannot be read
                 if (const auto why = jam::readChords (args.at ("chords").get<std::string>(), instrument.getKey(), test); ! why.empty())
                     return core::Result::fail (why);
             }
             if (args.contains ("open") || args.contains ("band"))
             {
                 const bool open = args.value ("open", true);
                 if (open && session.isRecording())
                     return core::Result::fail ("Recording: not now");
                 view.showLightView (open);
             }
             if (args.contains ("key") || args.contains ("minor"))
             {
                 auto key = instrument.getKey();
                 if (args.contains ("key"))
                 {
                     const juce::StringArray names { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
                     key.tonic = juce::jmax (0, names.indexOf (juce::String (args.at ("key").get<std::string>())));
                 }
                 key.minor = args.value ("minor", key.minor);
                 instrument.setKey (key);
             }
             if (args.contains ("style"))
                 instrument.setStyle (jam::parseStyle (args.at ("style").get<std::string>()).value_or (jam::Style::own));
             if (args.contains ("chords"))
                 if (const auto text = args.at ("chords").get<std::string>(); true)
                     (void) instrument.setChords (text == "listen" ? std::string() : text);
             if (args.contains ("manner"))
             {
                 const auto m = args.at ("manner").get<std::string>();
                 instrument.setManner (m == "together" ? jam::Manner::together : m == "turns" ? jam::Manner::turns : jam::Manner::mixed);
             }
             if (args.contains ("energy"))
                 instrument.setMood ((float) args.at ("energy").get<int>() / 100.0f);
             for (std::size_t i = 0; i < jam::numPlayers; ++i)
                 if (args.contains (playerNames[i]))
                     instrument.setPlayer ((Player) i, args.at (playerNames[i]).get<bool>());
             if (args.contains ("band"))
                 args.at ("band").get<std::string>() == "start" ? instrument.startBand() : instrument.stopBand();
             view.getLightView().settingsChanged();
             commandManager.commandStatusChanged();
             result = "The light instrument is " + std::string (instrument.isOpen() ? "open" : "closed") + ". " + describeBand().toStdString();
             return core::Result::ok();
         });

    // For a player with a model of its own. The user's invitation is the permission:
    // no tool can give it, and all these two do is hear and sound.
    agent::Tool hear;
    hear.spec.name = "hear_light_instrument";
    hear.spec.description = "What the user just played on the light instrument, as phrases since your last call. Answers at once: call it again every quarter of a second. "
                            "Only while invited is true; the user invites in the improvisation studio.";
    hear.spec.modifiesProject = false;
    hear.read = [this] (const agent::Json&, agent::Json& answer)
    {
        auto& instrument = view.getLightInstrument();
        const auto shown = instrument.getShown();
        answer = { { "invited", instrument.getGuest().isInvited() }, { "open", instrument.isOpen() }, { "playing", shown.playing },
                   { "now_beat", shown.step / 4.0 }, { "follows_project", instrument.isFollowing() }, { "bpm", juce::roundToInt (shown.playing ? shown.bpm : instrument.getBpm()) }, { "phrases", agent::Json::array() },
                   { "hears_guitar", instrument.hasGuitarEar() }, { "guitar_note", shown.heardNote }, { "speaker", shown.speaker } };
        while (const auto p = instrument.getGuest().takeYours())
        {
            answer["phrases"].push_back ({ { "count", p->count }, { "notes", jam::phraseToText (p->phrase) }, { "ended_at_beat", p->endStep / 4.0 },
                                           { "bpm", p->bpm }, { "key", keyName (p->key) },
                                           { "chord_degree", p->degree }, { "style", jam::styleId (p->style) } });
            if (p->chord)
                answer["phrases"].back()["chord"] = jam::chordName (*p->chord);
        }
        return core::Result::ok();
    };
    if (aiTools.add (std::move (hear)).failed())
        jassertfalse;

    agent::Tool answerIt;
    answerIt.spec.name = "answer_light_instrument";
    answerIt.spec.description = "Plays your phrase in the improvisation studio from the next beat on, when the user leaves room. Sound only, nothing is written into the project. Works only while the user has invited you.";
    answerIt.spec.modifiesProject = false;
    answerIt.spec.parameters = { { "notes", Type::string, "pitch:start:length in beats, separated by spaces; at most 24 notes and 16 beats", true, std::nullopt, std::nullopt, {} } };
    answerIt.read = [this] (const agent::Json& args, agent::Json& answer)
    {
        auto& instrument = view.getLightInstrument();
        if (! instrument.getGuest().isInvited())
            return core::Result::fail ("Not invited: the user turns this on in the improvisation studio");
        if (! instrument.isOpen() || ! instrument.getShown().playing)
            return core::Result::fail ("Nobody is improvising at the moment");
        std::string error;
        auto phrase = jam::phraseFromText (args.at ("notes").get<std::string>(), error);
        if (phrase.empty())
            return core::Result::fail (error);
        // On a recording everybody gets a track of his own.
        const auto name = juce::String::fromUTF8 (agent::McpServer::displayName (mcpServer->getCaller()).c_str());
        guestNames.addIfNotAlreadyThere (name);
        phrase.guest = guestNames.indexOf (name) + 1;
        if (! instrument.getGuest().answer (phrase))
            return core::Result::fail ("Too many phrases are waiting");
        answer = { { "ok", true }, { "notes", phrase.count } };
        return core::Result::ok();
    };
    if (aiTools.add (std::move (answerIt)).failed())
        jassertfalse;

    // What the user wants changed in AURORA itself. Stays on this computer.
    add ("write_down_feedback", "Write down what the user finds hard, wrong or missing in AURORA itself, in their words, for the developer to read later.",
         { { "text", Type::string, "One wish or complaint", true, std::nullopt, std::nullopt, {} } },
         [this] (const agent::Json& args, std::string& result)
         {
             const auto text = juce::String::fromUTF8 (args.at ("text").get<std::string>().c_str()).replaceCharacters ("\r\n", "  ").trim().substring (0, 1000);
             if (text.isEmpty())
                 return core::Result::fail ("Nothing to write down");
             if (feedbackFile.getParentDirectory().createDirectory().failed()
                 || ! feedbackFile.appendText (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M  ") + text + "\n", false, false, "\n"))
                 return core::Result::fail ("Could not write " + feedbackFile.getFullPathName().toStdString());
             result = "Written down";
             return core::Result::ok();
         });
    agent::Tool read;
    read.spec.name = "get_feedback";
    read.spec.description = "Read the wishes and complaints about AURORA written down so far, oldest first.";
    read.spec.modifiesProject = false;
    read.read = [this] (const agent::Json&, agent::Json& answer)
    {
        juce::StringArray lines;
        if (feedbackFile.existsAsFile())
            lines.addLines (feedbackFile.loadFileAsString().trim());
        answer = agent::Json::array();
        for (int i = juce::jmax (0, lines.size() - 200); i < lines.size(); ++i)
            if (lines[i].isNotEmpty())
                answer.push_back (lines[i].toStdString());
        return core::Result::ok();
    };
    if (aiTools.add (std::move (read)).failed())
        jassertfalse;
}

void AppController::restoreAssistantSettings()
{
    juce::PropertiesFile settings (assistantSettingsOptions());
    planets = PlanetList::fromJson (settings.getValue (planetsKey));
    if (settings.getBoolValue (mcpEnabledKey, false))
        (void) setMcpEnabled (true, false);
    setAiActsUnasked (settings.getBoolValue (aiActsKey, false), false);

    webLookupAllowed = settings.getBoolValue (webLookupKey, true);
    helperAllowed = settings.getBoolValue (askHelperKey, true);
    notebookFile = settings.getFile().getSiblingFile ("Notebook.json");
    notebookOn = settings.getBoolValue (notebookKey, true);
    if (notebookFile.existsAsFile() && ! learned.fromJson (notebookFile.loadFileAsString().toStdString()))
        (void) notebookFile.moveFileTo (notebookFile.getNonexistentSibling());   // unreadable: kept beside it, never overwritten
    keepOperations (settings.getFile().getSiblingFile ("Operations.jsonl"));
    newBrainOn = settings.getBoolValue (newBrainKey, true);
    standInOn = settings.getBoolValue (standInKey, true);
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

//==============================================================================
// Aurora's talking brain (BrainTalk.h)

void AppController::enableBrain (const juce::File& setupFile)
{
    if (const auto r = brain.load (setupFile); r.failed())
        view.showStatusMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
    view.onAssistantOpened = [this] { if (canBrainTalk()) wakeBrain(); };   // it needs a while: start before the first word
}

void AppController::enableStandIn (const juce::File& setupFile)
{
    if (const auto r = standIn.load (setupFile); r.failed())
        view.showStatusMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
    showWhoAnswers();
}

void AppController::setStandIn (bool on)
{
    cancelAiChange();
    voiceChat.stop();
    talks.clear();   // what was said to one brain is not told to the other
    if (! on)
        standIn.sleep();
    else
        brain.sleep();
    standInOn = on;
    brainFailedMs = 0;
    if (cloudSettingsPersist)
    {
        juce::PropertiesFile settings (assistantSettingsOptions());
        settings.setValue (standInKey, on);
        (void) settings.saveIfNeeded();
    }
    showWhoAnswers();
    view.showStatusMessage (juce::String::fromUTF8 (on ? "先由 GPT 代答，你说的话会变成文字送到网上" : "换回 Aurora 自己回答"));
}

void AppController::enableVoice (const juce::File& setupFile)
{
    if (const auto r = voiceChat.load (setupFile); r.failed())
        view.showStatusMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
    view.getAssistantPopup().setVoice (voiceChat.isThere(), false, 0.0f, {});
}

juce::String AppController::getTalkingName() const
{
    for (const auto& p : view.getHomeScreen().getPlanets())
        if (p->getInfo().id == talkingTo)
            return p->getInfo().name;
    return "Aurora";
}

/** Always on the screen: who really answers, and whether words leave this computer. */
void AppController::showWhoAnswers()
{
    auto& popup = view.getAssistantPopup();
    popup.setWho (getTalkingName());
    if (isStandingIn())
        popup.setStatus (juce::String::fromUTF8 (answering().getSetup().online ? "GPT 代答，文字会送到网上" : "GPT 代答"));
    else if (talkingTo.isNotEmpty())
        popup.setStatus (juce::String::fromUTF8 ("Aurora 代答"));
    else
        popup.setStatus (juce::String::fromUTF8 (brain.isAwake() ? "醒着" : brainIsWaking ? "正在醒来，大约 20 秒，可以先打字" : ""));
}

void AppController::talkTo (const juce::String& planetId, bool byVoice)
{
    if (talkingTo != planetId)
    {
        cancelAiChange();
        voiceChat.stop();
        talkingTo = planetId;
        view.getAssistantPopup().startOver();
    }
    view.showAssistantPopup (true);
    showWhoAnswers();
    if (byVoice)
        view.getAssistantPopup().onMicrophone();
}

/** "A minor", as the players and the brains read it. */
std::string AppController::keyName (jam::Key key)
{
    constexpr std::array names { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return std::string (names[(std::size_t) key.tonic]) + (key.minor ? " minor" : " major");
}

/** The other AIs hear it too and may answer by themselves; who cannot is said once,
    so that nobody waits for him. @return whether it is in the conversation now */
bool AppController::tellTheRoom (const juce::String& text)
{
    if (! mcpServer->getRoom().sayAsUser (text.toStdString()))
        return false;
    if (band != nullptr)
        band->userSaid (text.toStdString());   // the user's own words only; AIs cannot call programs

    juce::StringArray deaf;
    for (const auto& [client, activity] : mcpServer->getActivities())
        if (! activity.listening && ! (band != nullptr && band->isPlayer (client)))
            deaf.addIfNotAlreadyThere (juce::String::fromUTF8 (agent::McpServer::displayName (client).c_str()));
    const auto who = deaf.isEmpty() ? juce::String() : deaf.joinIntoString (juce::String::fromUTF8 ("、")) + juce::String::fromUTF8 (" 连着，但现在没在听");
    if (who != std::exchange (whoIsSilent, who) && who.isNotEmpty())
        view.getLightView().addMessage ("AURORA", who, false);
    return true;
}

/** The AI players that ask for what is played here, and those that are connected but do not. */
std::pair<juce::StringArray, juce::StringArray> AppController::getAiPlayers() const
{
    std::pair<juce::StringArray, juce::StringArray> all;
    for (const auto& [client, activity] : mcpServer->getActivities())
        if (band != nullptr && band->isPlayer (client))
            (activity.tool.ends_with ("_light_instrument") && activity.secondsAgo < 10.0 ? all.first : all.second)
                .addIfNotAlreadyThere (juce::String::fromUTF8 (agent::McpServer::displayName (client).c_str()));
    return all;
}

/** Who follows, and who does not: from what is so, not from what was asked. */
juce::String AppController::describeBand() const
{
    const auto zh = [] (const char* text) { return juce::String::fromUTF8 (text); };
    const auto comma = zh ("、");
    const auto& instrument = view.getLightInstrument();
    juce::StringArray playing, lines;
    constexpr std::array<const char*, jam::numPlayers> names { "鼓", "贝斯", "钢琴", "弦乐" };
    for (std::size_t i = 0; i < jam::numPlayers; ++i)
        if (instrument.getPlayer ((jam::Player) i))
            playing.add (zh (names[i]));
    const auto chords = juce::String (jam::chordsInWords (instrument.getSong()));
    lines.add (zh ("伴奏（") + playing.joinIntoString (comma) + zh ("）：") + zh (jam::styleName (instrument.getStyle()))
               + (chords.isEmpty() ? zh ("，和弦跟着你弹的走") : zh ("，和弦 ") + chords) + zh ("，每分钟 ") + juce::String (juce::roundToInt (instrument.getBpm())) + zh (" 拍"));
    const auto [here, deaf] = getAiPlayers();
    if (instrument.getGuest().isInvited())
    {
        if (! here.isEmpty())
            lines.add (here.joinIntoString (comma) + zh ("：进来了，调、和弦和速度会跟，曲风他自己不会换"));
        if (! deaf.isEmpty())
            lines.add (deaf.joinIntoString (comma) + zh ("：连着，但他的程式还没来听，这次跟不上"));
        if (here.isEmpty() && deaf.isEmpty())
            lines.add (zh ("AI 乐手：一个都没连上"));
    }
    else if (! (here.isEmpty() && deaf.isEmpty()))
        lines.add ((here.isEmpty() ? deaf : here).joinIntoString (comma) + zh ("：没请进来，说「请乐手进来」就会来"));
    return lines.joinIntoString ("\n");
}

/** The user's plain orders to the players are done at once, by AURORA itself. It is
    also the only way to let an AI player in: the user's own words, never an AI's.
    @return true when that was all; otherwise the brain gets the words too */
bool AppController::conduct (const juce::String& text)
{
    auto& light = view.getLightView();
    auto& instrument = view.getLightInstrument();
    const auto order = jam::orderIn (text.toStdString());
    if (talkingTo.isNotEmpty())
        return false;   // a small planet is one player: he does not lead the others
    if (order.empty() || (! light.isOpen() && ! order.guests && ! order.band) || agent::SmallTalk::classify (text.toStdString()) == agent::TalkKind::distress)
        return false;
    if (session.isRecording())
        return false;

    if (! light.isOpen() && (order.guests.value_or (false) || order.band.value_or (false)))
    {
        view.showLightView (true);
        commandManager.commandStatusChanged();
    }
    if (order.style)
        instrument.setStyle (*order.style);
    if (order.band)
        *order.band ? instrument.startBand() : instrument.stopBand();
    else if (order.style && order.isWhole && ! instrument.getShown().playing)
        instrument.startBand();   // asked for a style: he wants to hear it
    if (order.guests)
        light.inviteGuest (*order.guests);
    light.settingsChanged();
    if (! order.isWhole)
        return false;
    operations.setTurn ("aurora", text.toStdString());
    operations.pressed ("players", core::Result::ok());
    // The band and the players need a moment; the answer says what is really so then.
    auto& panel = view.getWorkspaces().getAssistantPanel();
    const bool ends = order.band == false || order.guests == false;
    panel.showAnswer (text, ends && ! order.style ? juce::String::fromUTF8 (order.band == false && order.guests == false ? "好，大家都停了。" : order.band == false ? "好，伴奏停了。" : "好，AI 乐手离开了，听不到你弹的了。")
                                                  : juce::String::fromUTF8 ("好，大家听好：\n") + describeBand());
    aloud = juce::String::fromUTF8 (ends ? "好，停了。" : "好，大家一起换了。");
    return true;
}

/** The players share the project's tempo, and while it plays also its bars and chords. */
void AppController::updateJam()
{
    auto& light = view.getLightView();
    auto& instrument = view.getLightInstrument();
    const auto& s = document.getSettings();
    instrument.setBpm (s.tempoBpm);
    if (! light.isOpen())
        return instrument.stopFollowing();
    light.setProjectPlays (session.isPlaying());
    light.setListening (getAiPlayers().first.joinIntoString (juce::String::fromUTF8 ("、")));
    if (! session.isPlaying() || s.timeSignature.numerator != 4 || s.timeSignature.denominator != 4)
        return instrument.stopFollowing();

    const auto beat = session.secondsToBeats (session.getPositionSeconds());
    jam::Song chords;
    chords.goesRound = false;
    chords.firstBar = (int) (beat / 4.0) / 32 * 32;   // a window that moves on before it ends
    for (const auto& c : projectChords)
        for (int bar = std::max (chords.firstBar, (int) std::floor (c.startBeat / 4.0 + 0.5)); bar * 4.0 + 1.0 < c.endBeat && bar < chords.firstBar + (int) jam::Song::maxBars; ++bar)
        {
            auto& place = chords.bars[(std::size_t) (bar - chords.firstBar)];
            if (! place)
                place = jam::ChordOf { c.root, (jam::ChordOf::Kind) (int) c.quality };
            chords.count = std::max (chords.count, (std::size_t) (bar - chords.firstBar) + 1);
        }
    instrument.follow (beat, chords);
}

void AppController::passOnAnswer()
{
    auto& panel = view.getWorkspaces().getAssistantPanel();
    if (! answerIsOpen || panel.isThinking())
        return;
    answerIsOpen = false;
    auto text = view.getAssistantPopup().getReplyText();
    if (const auto early = std::exchange (saidEarly, {}); early.isNotEmpty() && text.startsWith (early) && text.length() > early.length())
        text = text.substring (early.length()).trimStart();   // that sentence is in the conversation already
    view.getLightView().addMessage (getTalkingName() + juce::String::fromUTF8 (standInAnswered ? "（GPT 代答）" : ""), text, false);
    voiceChat.answer (aloud.isNotEmpty() ? std::exchange (aloud, {}) : text);
    if (panel.hasPreview() && ! view.getAssistantPopup().isVisible())
        view.showAssistantPopup (true);   // asked in the studio: the button to say yes is there
}

void AppController::wakeBrain()
{
    if (answering().isAwake() || brainIsWaking)
        return showWhoAnswers();
    brainIsWaking = true;
    showWhoAnswers();
    answering().whenAwake ([this, alive = std::weak_ptr<bool> (aliveToken)] (const agent::brain::Hello&)
    {
        if (alive.expired())
            return;
        brainIsWaking = false;
        showWhoAnswers();
    });
}

bool AppController::canBrainTalk() const
{
    if (isStandingIn())
        return true;
    return newBrainOn && brain.isThere() && (brainFailedMs == 0 || juce::Time::getMillisecondCounter() - brainFailedMs > 60000);
}

void AppController::setNewBrain (bool on)
{
    cancelAiChange();
    newBrainOn = on;
    brainFailedMs = 0;
    if (! on)
    {
        brain.sleep();   // frees its memory
    }
    if (cloudSettingsPersist)
    {
        juce::PropertiesFile settings (assistantSettingsOptions());
        settings.setValue (newBrainKey, on);
        (void) settings.saveIfNeeded();
    }
    showWhoAnswers();
    view.showStatusMessage (juce::String::fromUTF8 (on ? "Aurora 换上新大脑了" : "Aurora 换回之前的大脑了"));
}

void AppController::askBrain (const juce::String& request, bool lookItUp)
{
    auto& panel = view.getWorkspaces().getAssistantPanel();
    const auto serial = ++aiRequestSerial;
    saidEarly = {};
    auto cancelFlag = std::make_shared<std::atomic<bool>> (false);
    aiThinkingCancel = cancelFlag;
    panel.showMessage (juce::String::fromUTF8 (answering().isAwake() ? "让我想一下……" : isStandingIn() ? "正在叫 GPT 过来……" : "我正在醒来，大概要几十秒，醒了就回你……"), false);
    panel.setThinking (true);

    std::weak_ptr<bool> alive = aliveToken;
    answering().whenAwake ([=, this] (const agent::brain::Hello& hello)
    {
        if (alive.expired() || serial != aiRequestSerial)
            return;
        if (! hello.error.empty())
            return answerWithoutBrain (request, hello.error);
        operations.setBrain (answering().describeProgram().toStdString());
        letBrainListen (hello, cancelFlag);   // on the same worker, so it is done before she gets the words

        agent::Json project;
        if (aiAgent->read ("get_project", agent::Json::object(), project).failed())
            project = nullptr;
        const auto selected = view.getWorkspaces().getArrangeView().getSelectedTrackId();
        const auto tracks = session.getAudioTracks();
        const auto at = std::find_if (tracks.begin(), tracks.end(), [selected] (const auto& t) { return t.trackId == selected; });
        const auto chosen = at == tracks.end() ? 0 : static_cast<int> (at - tracks.begin()) + 1;
        std::string line;
        if (answering().getSetup().tools)
        {
            agent::Json notes;
            if (aiAgent->read ("get_notes", { { "from_beat", 0.0 }, { "to_beat", 1000000.0 } }, notes).failed())
                notes = nullptr;
            // The big planet leads the players; a small one is one player and cannot.
            const bool leads = talkingTo.isEmpty();
            if (project.is_object())
                project["studio"] = { { "you_lead", leads }, { "open", view.getLightView().isOpen() },
                                      { "accompaniment_plays", view.getLightInstrument().getShown().playing },
                                      { "key", keyName (view.getLightInstrument().getKey()) }, { "players", describeBand().toStdString() } };
            line = brainTalk().request (hello.token, request.toStdString(), project, chosen, notes, agent::brain::toolsFor (aiTools, leads), getTalkingName().toStdString(),
                                         webLookupAllowed && answering().getSetup().online, notesFor (request));
        }
        else
            line = brainTalk().request (hello.token, request.toStdString(), project, chosen);
        Errand errand { request, line, {}, hello.port, serial, {}, cancelFlag };
        if (lookItUp)
            return askHelper (std::move (errand), request.substring (0, 200).toStdString());
        sendToBrain (std::move (errand));
    });
}

namespace
{
    juce::String siteNames (const agent::brain::Reply& reply)
    {
        juce::StringArray names;
        for (const auto& s : reply.sources)
        {
            const auto site = juce::URL (juce::String::fromUTF8 (s.url.c_str())).getDomain();
            names.addIfNotAlreadyThere (site.startsWith ("www.") ? site.substring (4) : site);
        }
        return names.joinIntoString (juce::String::fromUTF8 ("、"));
    }
}

//==============================================================================
// What she hears, and the record of what was done (T-001)

void AppController::keepOperations (const juce::File& file)
{
    operationsFile = file;
    if (file == juce::File())
        return operations.open ({}, {}, {}, {});
    operations.open ([this, told = false] (const std::string& line) mutable
                     {
                         juce::FileOutputStream out (operationsFile);   // goes on at the end of the file
                         bool good = out.openedOk();
                         if (good)
                         {
                             good = out.write (line.data(), line.size()) && out.writeByte ('\n');
                             out.flush();
                             good = good && out.getStatus().wasOk();
                         }
                         if (! good && ! std::exchange (told, true))
                             view.showStatusMessage (juce::String::fromUTF8 ("操作记录写不进去：") + operationsFile.getFullPathName(), true);
                     },
                     [] { return juce::Time::getCurrentTime().toISO8601 (true).toStdString(); },
                     juce::Uuid().toString().substring (0, 8).toStdString(),
                     core::getBuildInfo().version.toString() + " of "
                         + juce::File::getSpecialLocation (juce::File::currentExecutableFile).getLastModificationTime().toISO8601 (true).toStdString(),
                     AURORA_COMMIT);
    (void) operationsFile.getParentDirectory().createDirectory();
}

agent::Json AppController::readForRecord() const
{
    agent::Json project, notes;
    if (aiAgent == nullptr || aiAgent->read ("get_project", agent::Json::object(), project).failed())
        return nullptr;
    if (aiAgent->read ("get_notes", { { "from_beat", 0.0 }, { "to_beat", 1000000.0 } }, notes).failed())
        notes = nullptr;
    return agent::OperationLog::reading (std::move (project), std::move (notes));
}

void AppController::noticeSound()
{
    const auto now = juce::jmax (juce::uint32 { 1 }, juce::Time::getMillisecondCounter());
    const auto look = [now] (Ear& ear, std::uint64_t samples)
    {
        if (std::exchange (ear.samples, samples) != samples)
            ear.lastMs = now;
    };
    look (handsEar, view.getLightInstrument().getYourSound().getHeardSamples());
    look (projectEar, session.getEngineHost().getOutputHistory().getHeardSamples());
}

void AppController::letBrainListen (const agent::brain::Hello& hello, std::shared_ptr<std::atomic<bool>> cancel)
{
    if (isStandingIn())
        return;   // that one is online: sound never leaves this computer
    noticeSound();

    // What the user's own hands played comes first, also when the project ran along.
    const auto now = juce::Time::getMillisecondCounter();
    const auto isRecent = [now] (const Ear& e) { return e.lastMs != 0 && now - e.lastMs < 10 * 60 * 1000; };
    const bool hands = isRecent (handsEar) && (! isRecent (projectEar) || (juce::int64) projectEar.lastMs - (juce::int64) handsEar.lastMs < 20000);
    if (! hands && ! isRecent (projectEar))
        return;
    const auto key = juce::String (hands ? "hands " : "project ") + juce::String ((juce::int64) (hands ? handsEar : projectEar).samples) + " " + juce::String (hello.token.c_str());
    if (std::exchange (lastListened, key) == key)
        return;   // she heard it already

    const std::string source = hands ? "hands" : "project";
    const auto& history = hands ? view.getLightInstrument().getYourSound() : session.getEngineHost().getOutputHistory();
    const auto sound = history.read (30.0);
    auto phrase = std::make_shared<std::vector<float>> (analysis::lastPhrase (sound, hands ? jam::LightInstrument::pauseSeconds : 1.9, agent::brain::longestListen));
    const auto seconds = sound.sampleRate > 0.0 ? std::round ((double) phrase->size() / sound.sampleRate * 10.0) / 10.0 : 0.0;
    if (seconds < agent::brain::shortestListen)
        return operations.listened (source, seconds, core::Result::fail ("Too short to judge: 16 seconds are needed"), {});

    aiWorker.addJob ([this, alive = std::weak_ptr<bool> (aliveToken), phrase, cancel, source, seconds, rate = sound.sampleRate, port = hello.port, token = hello.token]
    {
        std::string answer, heard;
        const auto began = juce::Time::getMillisecondCounterHiRes();
        auto r = agent::brain::ask (port, agent::brain::listenRequest (token, *phrase, rate), 6000, cancel.get(), answer);
        if (r.wasOk())
            r = agent::brain::readHeard (answer, heard);
        juce::MessageManager::callAsync ([this, alive, source, seconds, r, heard, took = juce::Time::getMillisecondCounterHiRes() - began]
        {
            if (! alive.expired())
                operations.listened (source, seconds, r, heard, took);
        });
    });
}

void AppController::sendToBrain (Errand errand)
{
    if (! isStandingIn())
        errand.line = agent::brain::withHelp (errand.line, errand.helped, mayAskHelper(), notesFor (errand.request));
    aiWorker.addJob ([this, alive = std::weak_ptr<bool> (aliveToken), errand]
    {
        const auto serial = errand.serial;
        const auto& line = errand.line;
        std::string answer;
        const auto result = agent::brain::ask (errand.port, line, 120000, errand.cancel.get(), answer, 256 * 1024, [this, alive, serial] (const std::string& words)
        {
            juce::MessageManager::callAsync ([this, alive, serial, words = juce::String::fromUTF8 (words.c_str()).trim()]
            {
                if (alive.expired() || serial != aiRequestSerial || words.isEmpty())
                    return;
                saidEarly = words;
                view.getWorkspaces().getAssistantPanel().showMessage (words + juce::String::fromUTF8 (words.contains (juce::String::fromUTF8 ("上网查")) ? "\n正在查……" : "\n正在写，写好会先给你看……"), false);
                view.getLightView().addMessage (getTalkingName() + juce::String::fromUTF8 (isStandingIn() ? "（GPT 代答）" : ""), words, false);
            });
        });
        juce::MessageManager::callAsync ([this, alive, errand, result, answer]
        {
            if (alive.expired() || errand.serial != aiRequestSerial)
                return;
            if (result.failed() && errand.helped.empty())
                return answerWithoutBrain (errand.request, result.getError());
            if (mayAskHelper())
                if (const auto question = agent::brain::wantsHelp (answer, errand.request.toStdString(), errand.helped))
                {
                    auto next = errand;
                    if (next.firstAnswer.empty())
                        next.firstAnswer = answer;
                    return askHelper (std::move (next), *question);
                }
            aiThinkingCancel = nullptr;
            view.getWorkspaces().getAssistantPanel().setThinking (false);
            if (! errand.helped.empty())
                return hearHelped (errand, answer);
            (void) hearBrain (answer, errand.request);
        });
    });
}

void AppController::askHelper (Errand errand, const std::string& question)
{
    view.getWorkspaces().getAssistantPanel().showMessage (juce::String::fromUTF8 (errand.helped.empty() ? "我去问一下 GPT……\n送到网上的只有这一句：" : "还差一点，我再问 GPT……\n送到网上的只有这一句：")
                                                          + juce::String::fromUTF8 (question.c_str()), false);
    if (errand.helped.empty())
        view.getLightView().addMessage (getTalkingName(), juce::String::fromUTF8 ("我去问一下 GPT。"), false);
    standIn.whenAwake ([this, alive = std::weak_ptr<bool> (aliveToken), errand, question] (const agent::brain::Hello& hello)
    {
        if (alive.expired() || errand.serial != aiRequestSerial)
            return;
        const auto line = agent::brain::helperRequest (hello.token, question, errand.helped, webLookupAllowed);
        aiWorker.addJob ([this, alive, errand, question, line, port = hello.port, why = hello.error]
        {
            std::string answer;
            agent::brain::Helped got;
            auto result = why.empty() ? agent::brain::ask (port, line, 120000, errand.cancel.get(), answer) : core::Result::fail (why);
            if (result.wasOk())
                result = agent::brain::readHelper (answer, question, got);
            juce::MessageManager::callAsync ([this, alive, errand, result, got]
            {
                if (alive.expired() || errand.serial != aiRequestSerial)
                    return;
                if (result.wasOk())
                {
                    auto next = errand;
                    next.helped.push_back (got);
                    return sendToBrain (std::move (next));
                }
                aiThinkingCancel = nullptr;
                view.getWorkspaces().getAssistantPanel().setThinking (false);
                if (! errand.helped.empty())
                    return hearHelped (errand, {});
                // Nobody could help: her own first answer, and why there is no better one.
                const auto own = agent::Json::parse (errand.firstAnswer, nullptr, false);
                const auto words = juce::String::fromUTF8 (own.is_object() && own.contains ("reply") && own["reply"].is_string() ? own["reply"].get<std::string>().c_str() : "这个我不知道。");
                brainTalk().remember (errand.request.toStdString(), words.toStdString());
                standInAnswered = false;
                view.getWorkspaces().getAssistantPanel().showAnswer (errand.request, words + juce::String::fromUTF8 ("\n\n想问 GPT，但没问成：") + juce::String::fromUTF8 (result.getError().c_str()));
                aloud = words;
            });
        });
    });
}

void AppController::hearHelped (const Errand& errand, const std::string& answerLine)
{
    for (const auto& h : errand.helped)
        if (h.isWorthKeeping)
        {
            agent::brain::Reply found;
            found.lookedUp = h.question;
            found.text = h.answer;
            found.sources = h.sources;
            takeNote (found, "GPT 上网查的");
        }
    operations.setTurn ("brain", {}, agent::Json::parse (answerLine, nullptr, false));
    operations.talked();
    const auto reply = brainTalk().readHelped (answerLine, errand.request.toStdString(), errand.helped);
    standInAnswered = false;
    aloud = juce::String::fromUTF8 (reply.text.c_str());
    auto text = aloud + juce::String::fromUTF8 ("\n\n问过 GPT");
    if (reply.timesHelped > 1)
        text << juce::String::fromUTF8 ("（") << reply.timesHelped << juce::String::fromUTF8 (" 次）");
    if (! reply.sources.empty())
        text << juce::String::fromUTF8 ("，它上网查的，来源：") << siteNames (reply);
    view.getWorkspaces().getAssistantPanel().showAnswer (errand.request, text, {}, reply.sources.empty() ? juce::String() : juce::String::fromUTF8 (reply.sources.front().url.c_str()));
}

void AppController::answerWithoutBrain (const juce::String& request, const std::string& why)
{
    if (isStandingIn())   // the user chose who answers: nobody else is woken for it
    {
        operations.setTurn ("GPT", {});
        operations.broke (why);
        standIn.sleep();
        aiThinkingCancel = nullptr;
        auto& panel = view.getWorkspaces().getAssistantPanel();
        panel.setThinking (false);
        panel.showAnswer (request, juce::String::fromUTF8 (why.c_str()) + juce::String::fromUTF8 ("。再说一次就会重新叫它；要换回 Aurora 自己回答，在上面 View 选单里取消「先由 GPT 代答」。"));
        aloud = juce::String::fromUTF8 ("GPT 没接上，原因写在画面上。");
        return showWhoAnswers();
    }
    operations.setTurn ("brain", {});
    operations.broke (why);
    brain.sleep();   // one that hangs is ended; it starts afresh next time
    showWhoAnswers();
    brainFailedMs = juce::jmax (juce::uint32 { 1 }, juce::Time::getMillisecondCounter());
    view.showStatusMessage (juce::String::fromUTF8 (why.c_str()) + juce::String::fromUTF8 ("，先用之前的大脑回答"), true);
    (void) previewAiRequest (request);
}

core::Result AppController::hearBrain (const std::string& answerLine, const juce::String& request)
{
    auto& panel = view.getWorkspaces().getAssistantPanel();
    standInAnswered = isStandingIn();
    agent::Json project;
    if (aiAgent->read ("get_project", agent::Json::object(), project).failed())
        project = nullptr;

    const auto reply = brainTalk().read (answerLine, request.toStdString(), aiTools, project);
    using Kind = agent::brain::Reply::Kind;
    const auto raw = agent::Json::parse (answerLine, nullptr, false);
    operations.setTurn (isStandingIn() ? "GPT" : "brain", request.toStdString(), raw);
    if (reply.kind == Kind::say)
    {
        const auto action = raw.is_object() && raw.contains ("action") && raw["action"].is_string() ? raw["action"].get<std::string>() : std::string();
        if (action.empty())                                       operations.broke ("The answer could not be read");
        else if (action == "chat" || action == "ask_helper")      operations.talked();
        else if (action == "ask")                                 operations.refused (nullptr, "She asked back: " + reply.text);
        else                                                      operations.refused (nullptr, "Not done: " + reply.text);
    }
    if (reply.kind == Kind::say && ! reply.sources.empty())
    {
        const auto text = juce::String::fromUTF8 (reply.text.c_str());
        panel.showAnswer (request, text + juce::String::fromUTF8 ("\n\n上网查的，来源：") + siteNames (reply)
                                       + (reply.isWorthKeeping && notebookOn ? juce::String::fromUTF8 ("\n记进学习笔记本了。") : juce::String()), {},
                          juce::String::fromUTF8 (reply.sources.front().url.c_str()));
        if (reply.isWorthKeeping)
            takeNote (reply, isStandingIn() ? "GPT 上网查的" : "上网查的");
        aloud = text;   // nobody wants to hear addresses
        return core::Result::ok();
    }
    if (reply.kind == Kind::say)
    {
        // Where it does not know, the encyclopedia may: only after the user's press.
        const bool unsure = reply.text.find ("不知道") != std::string::npos;
        panel.showAnswer (request, juce::String::fromUTF8 (reply.text.c_str()),
                          unsure && webLookupAllowed ? juce::String::fromUTF8 (agent::WebLookup::commandFor (request.toStdString()).c_str()) : juce::String());
        return core::Result::ok();
    }
    if (reply.kind != Kind::change)
        return pressButton (reply.kind, request);

    if (const auto r = aiAgent->prepare (reply.plan, aiPending); r.failed())
    {
        operations.refused (reply.plan.toJson(), r.getError());
        aiPending = {};
        brainTalk().lastWasNotDone();
        panel.showAnswer (request, juce::String::fromUTF8 ("这个我做不了：") + juce::String::fromUTF8 (r.getError().c_str()));
        return r;
    }
    if (reply.playAfter)
    {
        playAfterApply = true;
        playFromBeat = std::numeric_limits<double>::max();
        for (const auto& step : reply.plan.steps)
            if (step.arguments.contains ("start_beat") && step.arguments.at ("start_beat").is_number())
                playFromBeat = std::min (playFromBeat, step.arguments.at ("start_beat").get<double>());
        if (playFromBeat == std::numeric_limits<double>::max())
            playFromBeat = 0.0;
    }
    // Each step's words are written by Talk::read from the very values that run, not by the model.
    const auto sentence = juce::String::fromUTF8 (reply.text.c_str()).trim();
    auto plain = (sentence.isEmpty() ? juce::String() : sentence + "\n") + juce::String::fromUTF8 ("我打算这样改：");
    for (const auto& step : reply.plan.steps)
        plain << "\n" << juce::String::fromUTF8 ("・") << juce::String::fromUTF8 (step.explanation.c_str());
    showAiPreview ({}, plain);
    if (sentence.isNotEmpty())
        aloud = sentence + juce::String::fromUTF8 (" 要的话说，好。");
    // Leading the players changes nothing in the project: no need to ask.
    if (reply.plan.steps.size() == 1 && reply.plan.steps.front().tool == "light_instrument")
    {
        const auto r = applyAiChange();
        if (r.wasOk())
        {
            panel.showAnswer (request, (sentence.isEmpty() ? juce::String::fromUTF8 ("好。") : sentence) + "\n" + describeBand());
            aloud = sentence;
        }
        return r;
    }
    if (aiActsUnasked && isStandingIn() && agent::mayRunUnasked (aiPending.getPlan(), aiTools))   // the user's switch: the same path as Apply
        return applyAiChange();
    return core::Result::ok();
}

core::Result AppController::pressButton (agent::brain::Reply::Kind kind, const juce::String& request)
{
    using Kind = agent::brain::Reply::Kind;
    auto& panel = view.getWorkspaces().getAssistantPanel();
    constexpr std::array<const char*, 7> names { "say", "change", "undo", "redo", "play", "stop", "save" };
    const auto answer = [&] (const char* words, bool done = true)
    {
        operations.pressed (names[(std::size_t) kind], done ? core::Result::ok() : core::Result::fail (words));
        panel.showAnswer (request, juce::String::fromUTF8 (words));
        return core::Result::ok();
    };
    if (session.isRecording())
        return answer ("正在录音，先按 R 停下来再说。", false);   // only the user ends a take

    auto& bus = document.getCommandBus();
    switch (kind)
    {
        case Kind::undo:
            if (! bus.canUndo()) return answer ("没有可以退的步骤。", false);
            endMasterVolumeDrag();
            reportResult (bus.undo(), "Undo");   // not through the command: that leaves the start screen and this conversation
            return answer ("好，退回上一步了。想要回来就说「重做」。");
        case Kind::redo:
            if (! bus.canRedo()) return answer ("没有可以重做的步骤。", false);
            endMasterVolumeDrag();
            reportResult (bus.redo(), "Redo");
            return answer ("好，又做回去了。");
        case Kind::play:
            if (! session.isPlaying()) togglePlayPause();
            return answer (session.isPlaying() ? "放给你听。" : "现在放不出来，看看声音设定。", session.isPlaying());
        case Kind::stop:
            if (session.isPlaying()) togglePlayPause();
            return answer ("停了。");
        case Kind::save:
            if (document.hasFile())
            {
                saveProjectThen ({});
                return answer (document.hasUnsavedChanges() ? "没存成，看下面那行字。" : "存好了。", ! document.hasUnsavedChanges());
            }
            (void) answer ("这首还没存过，选一个地方，取个名字就好。", false);
            saveProjectThen ({});
            return core::Result::ok();
        case Kind::say:
        case Kind::change:
            break;
    }
    return core::Result::ok();
}

//==============================================================================
void AppController::refreshMcpState()
{
    const bool on = isMcpEnabled();
    view.getWorkspaces().getAssistantPanel().setMcpState (on,
        on && aiActsUnasked ? "On: AI apps connect through aurora-mcp (local only) and act by themselves. Ctrl+Z undoes any step."
        : on ? "On: AI apps connect through aurora-mcp (local only). Every change needs your Apply."
           : "Off: no AI app can reach AURORA.");
    view.getHomeScreen().setClaudeActing (on && aiActsUnasked);
    refreshAgents();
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
    }
    return result;
}

void AppController::openMidiClip (engine::ClipId clip)
{
    if (! session.findMidiClip (clip))
        return;

    openMidiClipId = clip;
    view.getWorkspaces().getPianoRoll().setContent (makePianoRollContent());
    view.getWorkspaces().showPianoRoll();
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

core::Result AppController::quantizeNotes (engine::ClipId clip, const std::vector<PianoRollNote>& notes, double gridBeats)
{
    return executeTrackCommand (std::make_unique<engine::QuantizeNotesCommand> (session, clip, gridBeats, toEngine (notes)),
                                notes.empty() ? "All notes quantized" : juce::String ((int) notes.size()) + " notes quantized");
}

void AppController::previewNote (int pitch, int velocity)
{
    if (session.isRecording())
        return;
    if (const auto clip = session.findMidiClip (openMidiClipId))
        (void) session.startNotePreview (clip->trackId, pitch, velocity);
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
    if (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose)
    {
        const auto& roll = view.getWorkspaces().getPianoRoll();
        const auto& selected = roll.getSelectedNotes();
        if (selected.empty())
        {
            const auto result = core::Result::fail ("Select one or more notes first");
            view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
            return result;
        }

        noteClipboard = selected;
        noteClipboardFirstBeat = std::min_element (selected.begin(), selected.end(),
                                                   [] (const auto& a, const auto& b) { return a.startBeat < b.startBeat; })->startBeat;
        clipClipboard.clear();
        editClipboardKind = EditClipboardKind::notes;
        view.showStatusMessage ("Copied " + juce::String ((int) selected.size()) + " notes");
        return core::Result::ok();
    }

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
    noteClipboard.clear();
    editClipboardKind = EditClipboardKind::clips;
    view.showStatusMessage ("Copied " + juce::String ((int) clipClipboard.size()) + " clips");
    return core::Result::ok();
}

core::Result AppController::cutSelection()
{
    if (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose)
    {
        auto& roll = view.getWorkspaces().getPianoRoll();
        const auto selected = roll.getSelectedNotes();
        if (selected.empty() || roll.getContent().clipId == 0)
        {
            const auto result = core::Result::fail ("Select one or more notes first");
            view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
            return result;
        }

        auto clipboard = selected;
        double first = std::min_element (selected.begin(), selected.end(),
                                         [] (const auto& a, const auto& b) { return a.startBeat < b.startBeat; })->startBeat;
        const auto result = deleteNotes (roll.getContent().clipId, selected);
        if (result.wasOk())
        {
            noteClipboard = std::move (clipboard);
            noteClipboardFirstBeat = first;
            clipClipboard.clear();
            editClipboardKind = EditClipboardKind::notes;
        }
        return result;
    }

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
        noteClipboard.clear();
        editClipboardKind = EditClipboardKind::clips;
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

        auto& roll = view.getWorkspaces().getPianoRoll();
        const auto clipId = roll.getContent().clipId;
        const auto clip = session.findMidiClip (clipId);
        if (! clip)
        {
            const auto result = core::Result::fail ("Open a MIDI clip before pasting notes");
            view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
            return result;
        }

        const auto playheadBeat = session.secondsToBeats (session.getPositionSeconds());
        const auto targetStart = clip->contentStartBeat + playheadBeat - clip->startBeat;
        std::vector<PianoRollNote> pasted;
        for (auto note : noteClipboard)
        {
            note.startBeat = targetStart + note.startBeat - noteClipboardFirstBeat;
            pasted.push_back (note);
        }

        const auto result = executeTrackCommand (std::make_unique<engine::AddNotesCommand> (session, clipId, toEngine (pasted)),
                                                 "Pasted " + juce::String ((int) pasted.size()) + " notes");
        if (result.wasOk())
            roll.setSelectedNotes (std::move (pasted));
        return result;
    }

    if (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose)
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
    else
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

    endMasterVolumeDrag();
    auto& bus = document.getCommandBus();
    auto result = bus.beginTransaction (paths.size() == 1 ? "Import Audio \"" + juce::File (paths[0]).getFileName().toStdString() + "\""
                                                          : std::string ("Import Audio"));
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
    else if (bus.isInTransaction())
        bus.rollbackTransaction();

    refreshViews();
    reportResult (result, paths.size() == 1 ? "Imported " + juce::File (paths[0]).getFileName()
                                            : "Imported " + juce::String (paths.size()) + " files");
    return result;
}

//==============================================================================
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
    {
        recordingPaused = true;
        return finishRecording();
    }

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
    if (! recordingPaused)
        transportStartSeconds = session.getPositionSeconds();
    recordingStartSeconds = session.getPositionSeconds();
    if (recordingTargetTrack != 0 && session.getTrackIndex (recordingTargetTrack) < 0)
        recordingTargetTrack = 0;
    const auto selectedTrack = view.getWorkspaces().getArrangeView().getSelectedTrackId();
    const auto selectedClip = session.findAudioClip (view.getWorkspaces().getArrangeView().getSelectedClipId());
    const auto tracks = session.getAudioTracks();
    const auto selectedIsRecordable = std::any_of (tracks.begin(), tracks.end(), [selectedTrack] (const auto& track)
    {
        return track.trackId == selectedTrack && ! track.bus;
    });
    recordingTargetTrack = selectedIsRecordable ? selectedTrack : engine::chooseRecordingTargetTrack (
        tracks, 0, recordingTargetTrack, selectedClip ? selectedClip->trackId : 0);
    const auto result = session.startRecording (recordingInput, recordingTargetTrack);
    if (result.failed())
        recordingTargetTrack = 0;
    refreshViews();
    if (result.wasOk())
        recordingPaused = false;
    reportResult (result, "Recording from " + juce::String::fromUTF8 (inputs[(size_t) recordingInput].name.c_str())
                              + "... (R to pause)");
    return result;
}

core::Result AppController::finishRecording()
{
    const auto takes = session.stopRecording();
    const auto stoppedAt = session.getPositionSeconds();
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
        result = document.execute (std::make_unique<engine::ImportAudioClipCommand> (
            session, take.file, recordingStartSeconds, recordingTargetTrack));
    }

    if (result.wasOk() && recordingTargetTrack == 0)
    {
        const auto tracks = session.getAudioTracks();
        if (! tracks.empty())
            recordingTargetTrack = tracks.back().trackId;   // ImportAudioClipCommand appended the new track.
    }

    if (result.wasOk())
        result = bus.commitTransaction();
    else if (bus.isInTransaction())
        bus.rollbackTransaction();

    refreshViews();
    session.setPositionSeconds (stoppedAt);
    refreshPosition();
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

void AppController::startPluginScan (bool unasked)
{
    if (pluginScan != nullptr)
    {
        if (! unasked)
            view.showStatusMessage (juce::String::fromUTF8 ("正在找外挂……"));
        return;
    }

    pluginsLookedFor = true;
    pluginScanUnasked = unasked;
    if (! unasked)
        view.showStatusMessage (juce::String::fromUTF8 ("正在找你装的外挂，可以继续做别的"));
    pluginScan = std::make_unique<PluginScanThread> (session.getEngineHost(), [this, token = alive] (engine::PluginScanResult r)
    {
        juce::MessageManager::callAsync ([this, token, r]
        {
            if (! *token)
                return;
            pluginScan.reset();
            finishPluginScan (r);
        });
    });
    pluginScan->startThread();
    refreshViews();
}

engine::PluginScanResult AppController::scanPluginsNow (const std::vector<juce::File>& folders)
{
    const auto result = session.getEngineHost().scanForPlugins (folders);
    finishPluginScan (result);
    return result;
}

void AppController::finishPluginScan (const engine::PluginScanResult& r)
{
    const auto zh = [] (const char* utf8) { return juce::String::fromUTF8 (utf8); };
    const bool unasked = std::exchange (pluginScanUnasked, false);
    refreshViews();
    if (! r.error.empty())
    {
        view.showStatusMessage (zh ("找外挂的程序开不起来，可能被防毒软件挡住了"), true);
        return;
    }
    if (unasked && r.numNew == 0)
        return;
    auto message = zh ("找到 ") + juce::String (r.numPlugins) + zh (" 个外挂，新的 ") + juce::String (r.numNew) + zh (" 个。在混音器按「+ FX」就能用");
    if (! r.failedFiles.empty())
        message << zh ("；有 ") << (int) r.failedFiles.size() << zh (" 个打不开");
    view.showStatusMessage (message, ! unasked && ! r.failedFiles.empty());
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
    if (auto r = engine::readMidiFile (file, tracks); r.failed())
    {
        reportResult (r, {});
        return r;
    }

    endMasterVolumeDrag();
    const auto& sig = document.getSettings().timeSignature;
    const auto barBeats = sig.numerator * 4.0 / std::max (1, sig.denominator);
    const auto startBeat = std::floor (std::max (0.0, session.secondsToBeats (std::max (0.0, startSeconds))) / barBeats + 1.0e-9) * barBeats;

    auto& bus = document.getCommandBus();
    auto result = bus.beginTransaction ("Import MIDI \"" + file.getFileName().toStdString() + "\"");
    const bool opened = result.wasOk();   // only roll back a transaction this import opened
    engine::ClipId firstClip = 0;

    for (const auto& t : tracks)
    {
        if (result.failed())
            break;

        auto add = std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::instrument);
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
            end = std::max (end, n.startBeat + n.lengthBeats);
        const auto length = std::max (1.0, std::ceil (end / barBeats - 1.0e-9)) * barBeats;

        const auto name = t.name.empty() ? file.getFileNameWithoutExtension().toStdString() : t.name;
        auto create = std::make_unique<engine::CreateMidiClipCommand> (session, addRaw->getTrackId(), startBeat, length, name);
        auto* createRaw = create.get();
        result = document.execute (std::move (create));
        if (result.wasOk())
            result = document.execute (std::make_unique<engine::AddNotesCommand> (session, createRaw->getClipId(), t.notes));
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
    reportResult (result, "Imported " + file.getFileName() + " (" + juce::String ((int) tracks.size())
                              + (tracks.size() == 1 ? " track)" : " tracks)"));
    return result;
}

core::Result AppController::keepTake (const jam::Take& take)
{
    const auto zh = [] (const char* utf8) { return juce::String::fromUTF8 (utf8); };
    if (session.isRecording())
        return executeTrackCommand ({}, {});   // reports "stop recording first"
    if (take.empty())
        return core::Result::fail ("Nothing was played");

    capturePluginWindowEdits();
    endMasterVolumeDrag();
    const auto& settings = document.getSettings();
    const auto barBeats = settings.timeSignature.numerator * 4.0 / std::max (1, settings.timeSignature.denominator);
    const bool emptyProject = session.getAudioClips().empty() && session.getMidiClips().empty();

    auto& bus = document.getCommandBus();
    auto result = bus.beginTransaction ("Keep Improvisation");
    const bool opened = result.wasOk();
    if (result.wasOk() && emptyProject && take.bpm > 0.0 && ! juce::exactlyEqual (take.bpm, settings.tempoBpm))
        result = document.execute (std::make_unique<project::SetTempoCommand> (document.getSettingsForCommands(), take.bpm));

    const auto startBeat = emptyProject ? 0.0 : std::ceil (session.secondsToBeats (session.getContentEndSeconds()) / barBeats - 1.0e-6) * barBeats;
    // With players there is a beat: it goes on the project's beats and bars, also when
    // the project is faster or slower. (The new tempo reaches the session only with the
    // commit, so the session must not be asked here.)
    const auto toBeats = [&] (double seconds) { return take.bpm > 0.0 ? seconds * take.bpm / 60.0 : session.secondsToBeats (seconds); };
    engine::ClipId firstClip = 0;
    for (const auto& part : take.parts)
    {
        juce::String name;
        // The studio's own sounds, as loud as they were there.
        auto preset = engine::InstrumentPreset::studioStrings;
        switch (part.who)
        {
            case jam::TakePart::Who::yourHand:
            {
                struct Voice { const char* name; engine::InstrumentPreset preset; };
                constexpr std::array<Voice, jam::numVoiceKinds + 1> voices { { { "人声", engine::InstrumentPreset::studioVoice },
                    { "小提琴", engine::InstrumentPreset::studioViolin }, { "贝斯", engine::InstrumentPreset::studioLowVoice },
                    { "吉他", engine::InstrumentPreset::studioGuitar } } };
                const auto& v = voices[(size_t) juce::jlimit (0, jam::numVoiceKinds, part.index)];
                name = zh ("你 · ") + zh (v.name);
                preset = v.preset;
                break;
            }
            case jam::TakePart::Who::player:
            {
                struct Track { const char* name; engine::InstrumentPreset preset; };
                constexpr std::array<Track, jam::numPlayers + 1> players { { { "鼓", engine::InstrumentPreset::studioDrums }, { "贝斯", engine::InstrumentPreset::studioBass },
                    { "钢琴", engine::InstrumentPreset::studioPiano }, { "弦乐", engine::InstrumentPreset::studioStrings },
                    { "吉他手", engine::InstrumentPreset::studioGuitar } } };
                const auto& p = players[(size_t) juce::jlimit (0, (int) jam::numPlayers, part.index)];
                name = zh (p.name);
                preset = p.preset;
                break;
            }
            case jam::TakePart::Who::guest:
                name = guestNames[part.index - 1];
                if (name.isEmpty())
                    name = zh ("AI 乐手");
                break;
        }

        std::vector<engine::MidiNoteInfo> notes;
        double end = 0.0;
        for (const auto& n : part.notes)
        {
            const auto start = toBeats (n.start);
            const auto length = std::max (engine::EditSession::minNoteBeats, toBeats (n.length));
            notes.push_back ({ n.pitch, start, length, n.velocity });
            end = std::max (end, start + length);
        }

        auto add = std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::instrument);
        auto* added = add.get();
        if (result.wasOk())
            result = document.execute (std::move (add));
        if (result.failed())
            break;
        const auto track = added->getTrackId();
        result = document.execute (std::make_unique<engine::SetInstrumentCommand> (session, track, preset));
        if (result.wasOk())
            result = document.execute (std::make_unique<engine::RenameTrackCommand> (session, track, name.toStdString()));
        if (result.wasOk() && part.who == jam::TakePart::Who::yourHand && part.index != jam::TakePart::yourGuitar)
        {
            // The echo of the studio, as an effect of the track: the user can take it off.
            auto addEcho = std::make_unique<engine::AddEffectCommand> (session, track, engine::EffectKind::delay);
            auto* echo = addEcho.get();
            result = document.execute (std::move (addEcho));
            const auto wanted = jam::studioEcho();
            for (const auto& [id, value] : { std::pair { "length", wanted.milliseconds }, { "feedback", wanted.feedbackDb }, { "mix proportion", wanted.mix } })
                if (result.wasOk())
                    result = document.execute (std::make_unique<engine::SetEffectParameterCommand> (session, track, echo->getEffectId(), id, value));
        }
        if (result.failed())
            break;

        auto create = std::make_unique<engine::CreateMidiClipCommand> (session, track, startBeat,
                                                                      std::max (1.0, std::ceil (end / barBeats - 1.0e-6)) * barBeats, zh ("即兴").toStdString());
        auto* created = create.get();
        result = document.execute (std::move (create));
        if (result.wasOk())
            result = document.execute (std::make_unique<engine::AddNotesCommand> (session, created->getClipId(), std::move (notes)));
        if (result.failed())
            break;
        if (firstClip == 0)
            firstClip = created->getClipId();
    }

    if (result.wasOk())
        result = bus.commitTransaction();
    else if (opened && bus.isInTransaction())
        bus.rollbackTransaction();

    if (result.wasOk())
    {
        openMidiClipId = firstClip;
        view.showLightView (false);
        view.showHomeScreen (false);
        view.getWorkspaces().showWorkspace (Workspace::arrange);
        session.setPositionSeconds (session.beatsToSeconds (startBeat));   // Space plays it
    }
    refreshViews();
    reportResult (result, zh ("即兴放进来了，") + juce::String ((int) take.parts.size()) + zh (" 轨") + (take.bpm > 0.0 && std::abs (take.bpm - document.getSettings().tempoBpm) > 0.05
                                   ? zh ("，跟着这首歌的速度") : juce::String()) + zh ("。按空白键听，Ctrl+Z 拿掉"));
    return result;
}

core::Result AppController::exportMidiFile (const juce::File& target)
{
    const auto& s = document.getSettings();
    const auto result = engine::writeMidiFile (session, target, s.tempoBpm, s.timeSignature.numerator, s.timeSignature.denominator);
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

void AppController::togglePlayPause()
{
    if (session.isRecording())
    {
        view.showStatusMessage ("Use R to pause recording");
        return;
    }

    if (session.isPlaying())
    {
        session.stop();
        view.showStatusMessage ("Paused at " + formatPosition (session.getPositionSeconds()));
    }
    else
    {
        const auto end = session.getContentEndSeconds();
        if (end > 0.0 && session.getPositionSeconds() >= end)
            session.setPositionSeconds (0.0);
        transportStartSeconds = session.getPositionSeconds();
        session.play();
        view.showStatusMessage (session.getNumAudioTracks() == 0 ? "Playing (the project is empty: File > Import Audio adds a clip)"
                                                                 : "Playing");
    }
    refreshViews();
}

void AppController::stopTransport()
{
    if (session.isRecording())
        (void) finishRecording();
    else if (session.isPlaying())
        session.stop();

    recordingPaused = false;
    session.setPositionSeconds (transportStartSeconds);
    refreshViews();
    view.showStatusMessage ("Stopped at " + formatPosition (transportStartSeconds));
}

void AppController::refreshPosition()
{
    const auto position = session.getPositionSeconds();
    const auto recordStart = session.getRecordingStartSeconds();
    view.getTransportBar().setPositionText (recordStart >= 0.0
        ? formatPosition (position) + "  REC " + formatPosition (position - recordStart)
        : formatPosition (position));
    auto& arrange = view.getWorkspaces().getArrangeView();
    arrange.setRecordingStartSeconds (recordStart, session.isRecording() ? recordingTargetTrack : 0);
    arrange.setRecordingPeaks (session.getRecordingWaveform().peaks);
    arrange.setPlayheadSeconds (position, session.isPlaying() || session.isRecording());
}

/** Tells the brain and the audio thread where the playhead is, and the orbs what to show. */
void AppController::updateBody()
{
    const auto bpm = session.getTempoBpm();
    const auto beat = juce::jmax (0.0, session.secondsToBeats (session.getPositionSeconds()));
    const auto playing = session.isPlaying();
    bodyAudio->clock.publish (beat, bpm, playing);
    const auto connected = bodyServer->isConnected();
    if (connected)
        (void) bodyServer->sendTransport ({ beat, bpm, playing });

    using Orb = ParticleOrb::State;
    auto shown = view.getWorkspaces().getAssistantPanel().isThinking() ? Orb::think
               : session.isRecording() ? Orb::listen
               : playing || getDrummerBpm() > 0.0 ? Orb::play : Orb::rest;
    if (connected)
    {
        switch (bodyState.load (std::memory_order_relaxed))
        {
            case body::AiState::listening: shown = Orb::listen; break;
            case body::AiState::thinking:  shown = Orb::think; break;
            case body::AiState::speaking:  shown = Orb::speak; break;
            case body::AiState::playing:   shown = Orb::play; break;
            case body::AiState::resting:   break;   // then it shows what AURORA does
        }
    }

    // RMS of speech and playing is small: scale it so the orb visibly follows.
    const auto level = juce::jmin (1.0f, 4.0f * juce::jmax (connected ? audioBridge->inputRms() : 0.0f, audioBridge->outputRms()));
    view.setBodyState (shown, level, beat, playing, connected ? AuroraPresence::here : presenceWithoutBrain);
}

void AppController::setDrummerEnabled (bool shouldPlay)
{
    bodyAudio->drummer.setStartBpm (session.getTempoBpm());
    bodyAudio->drummer.setEnabled (shouldPlay);
    updateDrummerStrip();
}

bool AppController::setDrummerSource (bool external)
{
    const bool possible = ! external || bodyServer->isConnected();
    bodyAudio->drummer.setSource (external && possible ? body::Drummer::Source::externalBrain : body::Drummer::Source::fakeBrain);
    updateDrummerStrip();
    if (! possible)
        view.getWorkspaces().getAIStudio().getDrummerStrip().setNotice (juce::String::fromUTF8 ("外部大脑还没连上，先用内建鼓手"));
    return possible;
}

bool AppController::isDrummerEnabled() const noexcept { return bodyAudio->drummer.isEnabled(); }
double AppController::getDrummerBpm() const noexcept { return bodyAudio->drummer.getCurrentBpm(); }

void AppController::updateDrummerStrip()
{
    auto& strip = view.getWorkspaces().getAIStudio().getDrummerStrip();
    const auto& drummer = bodyAudio->drummer;
    strip.setState ({ drummer.isEnabled(), drummer.getSource() == body::Drummer::Source::externalBrain,
                      bodyServer->isConnected(), std::round (drummer.getCurrentBpm() * 10.0) / 10.0 });

    if (const auto failovers = drummer.failoverCount(); failovers != shownFailovers)
    {
        shownFailovers = failovers;
        strip.setNotice (juce::String::fromUTF8 ("外部大脑断了，已换成内建鼓手，鼓没有停"));
    }
}

void AppController::connectBand()
{
    if (band == nullptr)
        return;
    if (! isMcpEnabled())
        (void) setMcpEnabled (true, true);   // the players come in through it; it says so itself when it cannot
    band->connectNow();
    refreshAgents();
}

void AppController::enableBand (const juce::File& list)
{
    band = std::make_unique<BandCaller> ([this] (const agent::BandMember& m)
    {
        if (m.brain)
            return bodyServer->isConnected();
        if (m.stays)
        {
            const auto here = mcpServer->getConnectedClients();
            return std::find (here.begin(), here.end(), m.client) != here.end();
        }
        // An app can be connected and still not hear anything: only who listens, or works, is here.
        const auto activities = mcpServer->getActivities();
        const auto found = activities.find (m.client);
        return found != activities.end() && (found->second.listening || (! found->second.tool.empty() && found->second.secondsAgo < 20.0));
    });
    band->onNews = [this] (const juce::String& news)
    {
        view.getLightView().addMessage ("AURORA", news, false);
        view.showStatusMessage (news);
    };
    if (const auto r = band->load (list); r.failed())
    {
        view.showStatusMessage (juce::String::fromUTF8 (r.getError().c_str()), true);
        return;
    }

    // Players that were started by hand reconnect by themselves within seconds: they are not started twice.
    std::weak_ptr<bool> stillThere = aliveToken;
    juce::Timer::callAfterDelay (5000, [this, stillThere]
    {
        if (! stillThere.expired() && band != nullptr)
            band->keepThoseWithAurora ([this] { return isMcpEnabled(); });
    });
}

core::Result AppController::startBodyLink (const juce::File& connectionFile)
{
    return bodyServer->start (connectionFile) ? core::Result::ok()
                                              : core::Result::fail ("Could not open the local connection for the brain");
}

void AppController::rememberRecentProject (const juce::File& folder)
{
    recentProjects.removeString (folder.getFullPathName());
    recentProjects.insert (0, folder.getFullPathName());
    recentProjects.removeRange (maxRecentProjects, recentProjects.size());
    view.getHomeScreen().setRecentProjects (recentProjects);

    if (homeSettingsPersist)
    {
        juce::PropertiesFile settings (homeSettingsOptions());
        settings.setValue (recentProjectsKey, recentProjects.joinIntoString ("\n"));
        settings.saveIfNeeded();
    }
}

void AppController::restoreHomeSettings()
{
    homeSettingsPersist = true;
    juce::PropertiesFile settings (homeSettingsOptions());
    recentProjects.clear();
    for (const auto& path : juce::StringArray::fromLines (settings.getValue (recentProjectsKey)))
        if (path.isNotEmpty() && juce::File::isAbsolutePath (path) && juce::File (path).getChildFile ("project.json").existsAsFile())
            recentProjects.add (path);
    view.getHomeScreen().setRecentProjects (recentProjects);
    view.setOrbPreferences (settings.getBoolValue (orbHiddenKey, false), settings.getBoolValue (reducedMotionKey, false));
}

void AppController::timerCallback()
{
    passOnAnswer();
    noticeSound();
    updateJam();
    updateBody();
    updateDrummerStrip();
    updateTransport();
    updateMeters();
    deliverAnalysisResults();

    const auto now = juce::Time::getMillisecondCounter();
    if (now - lastPluginWindowCheckMs >= 1000)
    {
        lastPluginWindowCheckMs = now;
        capturePluginWindowEdits();
        refreshAgents();
       #if AURORA_HAND_VISION
        if (handCamera != nullptr && handCamera->getSilence() > 5.0)
        {
            setHandControl (false);
            view.showStatusMessage (juce::String::fromUTF8 ("相机没有画面，手势已关掉"), true);
        }
       #endif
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
    if (autosave == nullptr || recoveryAsked || document.getCommandBus().isInTransaction() || session.isRecording())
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
    if (recoveryAsked)
        return;   // AURORA is closed or a project opened before the user has answered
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

    setRecoveryAsked (true);
    const auto original = autosave->getRecoveryOriginalFolder();
    const auto what = original ? "\"" + toFile (*original).getFileName() + "\"" : juce::String ("an unsaved project");

    juce::NativeMessageBox::showYesNoBox (juce::MessageBoxIconType::QuestionIcon,
                                          "Restore unsaved work?",
                                          "AURORA did not close normally last time. Restore the unsaved work on " + what + "?\n\n"
                                          "No deletes it.",
                                          &view,
                                          juce::ModalCallbackFunction::create ([this] (int yes)
    {
        setRecoveryAsked (false);
        if (yes != 0)
            (void) recoverAutosave();   // reports its own result
        else
            discardAutosave();
    }));
}

juce::String AppController::getStatusLine() const  { return view.getStatusMessage(); }
juce::String AppController::getCommit()            { return AURORA_COMMIT; }

/** The playhead only moves while the sound device asks for sound. If a device
    hangs (a remote-desktop speaker whose connection went away), open it again
    and go on; if that does not help, say so instead of standing still. */
void AppController::watchSoundDevice()
{
    const auto now = juce::Time::getMillisecondCounter();
    const auto zh = [] (const char* utf8) { return juce::String::fromUTF8 (utf8); };
    auto& host = session.getEngineHost();
    if (host.isSoundRunningAway())
    {
        // The loudspeaker is gone. The playhead stands still already.
        const auto at = session.getPositionSeconds();
        const auto wasPlaying = session.isPlaying();
        if (session.isRecording())
            (void) toggleRecording();   // keeps what was recorded so far
        else if (wasPlaying)
            session.stop();
        const bool again = lastRunAwayMs != 0 && now - lastRunAwayMs < 10000;
        lastRunAwayMs = juce::jmax (1u, now);
        const bool back = host.reopenSoundDevice();
        session.setPositionSeconds (at);
        if (back && ! again)
        {
            if (wasPlaying)
                session.play();
            view.showStatusMessage (zh ("声音输出断了一下，已经重新打开"));
        }
        else
            view.showStatusMessage (zh ("声音输出断了，可能被别的程序占用。关掉那个程序再按播放，或到 File → Audio Settings 换一个输出"), true);
        refreshViews();
        return;
    }
    const auto position = session.getPositionSeconds();
    if (! session.isPlaying() || session.isRecording() || ! juce::approximatelyEqual (position, watchedPosition))
    {
        if (session.isPlaying() && ! juce::approximatelyEqual (position, watchedPosition))
            soundRestarts = 0;
        watchedPosition = position;
        watchedSinceMs = now;
        return;
    }
    if (now - watchedSinceMs < 2000)
        return;
    watchedSinceMs = now;

    if (soundRestarts >= 1)
    {
        session.stop();
        soundRestarts = 0;
        view.showStatusMessage (zh ("声音设备没有反应，放不出来。请到 File → Audio Settings 换一个输出"), true);
        return;
    }
    ++soundRestarts;
    (void) host.reopenSoundDevice();
    if (! session.isPlaying())
        session.play();
    view.showStatusMessage (zh ("声音设备卡住了，已经重新打开"));
}

void AppController::updateTransport()
{
    watchSoundDevice();
    if (! session.wasCutOff())
        cutOffs = session.isPlaying() ? cutOffs : 0;
    else if (++cutOffs <= 60)       // about two seconds: the device is being opened
        session.play();
    else
        session.stop();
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

namespace
{
    /** AI apps introduce themselves with technical names; people know them by these. */
    juce::String appName (const juce::String& client)
    {
        return juce::String::fromUTF8 (agent::McpServer::displayName (client.toStdString()).c_str());
    }

    /** What an AI app is doing, short enough for its planet. */
    juce::String describeActivity (const agent::McpServer::Activity& a)
    {
        const auto zh = [] (const char* utf8) { return juce::String::fromUTF8 (utf8); };
        if (a.waitsForUser)
            return zh ("等你按 Apply");
        if (a.tool == "write_midi_clip" && a.secondsAgo < 20.0)
            return (a.track > 0 ? zh ("第 ") + juce::String (a.track) + zh (" 轨") : juce::String())
                 + zh ("写到 ") + juce::String (juce::roundToInt (a.untilBeat)) + zh (" 拍");
        if (a.tool.ends_with ("_light_instrument") && a.secondsAgo < 20.0)
            return zh (a.tool.starts_with ("hear") ? "在听你弹" : "在接你的话");
        if (a.listening || (a.tool == "studio_talk" && a.secondsAgo < 5.0))   // it asks again and again
            return zh ("在等人打字");   // it reads the conversation; it cannot hear the light instrument
        if (a.secondsAgo < 20.0)
            return zh (a.tool.empty() ? "刚进来" : a.tool.starts_with ("get_") ? "在看谱" : "在动手");
        if (a.tool.empty())
            return juce::String::fromUTF8 ("进来了，还没动");   // it never asked for anything: no time to show
        const auto minutes = static_cast<int> (a.secondsAgo / 60.0);
        return minutes < 1 ? zh ("在想") : zh ("闲着 ") + juce::String (minutes) + zh (" 分钟");
    }
}

void AppController::refreshAgents()
{
    if (mcpServer == nullptr || bodyServer == nullptr)
        return;   // still starting up
    mcpServer->tick (juce::Time::getMillisecondCounterHiRes() * 0.001);

    const auto zh = [] (const char* utf8) { return juce::String::fromUTF8 (utf8); };
    juce::StringArray connected;
    // Aurora's helper and its brain are the big planet, not one of these.
    presenceWithoutBrain = auroraPresence (false, band != nullptr && band->isBrainWaking(), canBrainTalk() || isLocalModelAvailable());
    if (cloudSettings.enabled && ! cloudSettings.apiKey.empty())
        connected.add ("cloud");
    if (isMcpEnabled())
        for (const auto& name : mcpServer->getConnectedClients())
            connected.addIfNotAlreadyThere ("app:" + juce::String::fromUTF8 (name.c_str()).substring (0, 40));

    if (planets.settle (connected))
        savePlanets();
    const auto activities = isMcpEnabled() ? mcpServer->getActivities() : std::map<std::string, agent::McpServer::Activity>();

    std::vector<AssistantPanel::AiChoice> choices { { {}, zh ("空着") } };
    choices.push_back ({ "cloud", zh ("云端 Claude") });
    choices.push_back ({ "apps", zh ("AI 应用（MCP）") });
    const auto addApp = [&choices] (const juce::String& ai)
    {
        if (ai.startsWith ("app:") && std::none_of (choices.begin(), choices.end(), [&] (const auto& c) { return c.ai == ai; }))
            choices.push_back ({ ai, appName (ai.substring (4)) });
    };
    for (const auto& ai : connected)
        addApp (ai);
    for (const auto& p : planets.get())
        addApp (p.ai);

    std::vector<AgentInfo> agents;
    for (const auto& p : planets.get())
    {
        const bool on = p.ai.isNotEmpty() && connected.contains (p.ai);
        // Planets that came by themselves go when their AI goes; those the user named stay.
        if (! on && p.name.isEmpty() && p.ai.startsWith ("app:"))
            continue;
        const auto choice = std::find_if (choices.begin(), choices.end(), [&] (const auto& c) { return c.ai == p.ai; });
        const auto aiName = p.ai.isEmpty() ? zh ("空星球") : choice != choices.end() ? choice->name : p.ai;
        agents.push_back ({ p.id, p.ai, p.name.isNotEmpty() ? p.name : aiName,
                            p.ai.isEmpty() ? zh ("还没有放 AI") : aiName + zh (on ? "，已接上" : "，还没接上"), on, {} });
        if (on && p.ai.startsWith ("app:"))
            for (const auto& [name, activity] : activities)
                if (juce::String::fromUTF8 (name.c_str()).substring (0, 40) == p.ai.substring (4))
                    agents.back().doing = describeActivity (activity);
        if (! on && p.ai.startsWith ("app:"))
            agents.back().doing = zh (isMcpEnabled() ? "没接上，在即兴工作室喊它的名字" : "AI 连线关着");
    }
    const auto states = band != nullptr ? band->getStates() : std::vector<agent::BandState>();
    view.getHomeScreen().setConnections (juce::String::fromUTF8 (agent::describeBand (states).c_str()),
                                         std::any_of (states.begin(), states.end(), [] (const auto& s) { return s.state != agent::StayConnected::State::here; }));
    view.getHomeScreen().setAgents (agents);
    view.getLightView().setAgents (agents);
    view.getWorkspaces().getAIStudio().setAgents (std::move (agents), std::move (choices), [this] (const juce::String& id)
    {
        const auto* p = planets.find (id);
        return p != nullptr ? p->name : juce::String();
    });
}

void AppController::savePlanets()
{
    if (! cloudSettingsPersist)
        return;
    juce::PropertiesFile settings (assistantSettingsOptions());
    settings.setValue (planetsKey, planets.toJson());
    settings.saveIfNeeded();
}

void AppController::planetsChanged()
{
    savePlanets();
    refreshAgents();
}

juce::String AppController::createPlanet()
{
    const auto id = planets.create();
    if (id.isEmpty())
    {
        view.showStatusMessage (juce::String::fromUTF8 ("星空放满了，先移除一颗星球。"), true);
        return {};
    }
    planetsChanged();
    view.getWorkspaces().getAIStudio().pickAgent (id);
    return id;
}

void AppController::setHandControl (bool on)
{
   #if AURORA_HAND_VISION
    handCamera.reset();
    view.getHandControl().setEnabled (false);
    view.getLightView().setCameraOn (false);
    if (on)
    {
        juce::String error;
        handCamera = HandCamera::open ([this] (const hand::HandPair& hands) { view.getHandControl().posesArrived (hands); }, error);
        if (handCamera == nullptr)
        {
            view.showStatusMessage (error, true);
            commandManager.commandStatusChanged();
            return;
        }
        view.getHandControl().setEnabled (true);
        view.getLightView().setCameraOn (true);
    }
    view.showStatusMessage (juce::String::fromUTF8 (on ? "手势已打开：手放到相机前。捏一下是点，捏住是拖，张开是放。画面不会存也不会上传。" : "手势和相机已关掉"));
    commandManager.commandStatusChanged();
   #else
    juce::ignoreUnused (on);
   #endif
}

void AppController::goHome()
{
    if (session.isRecording())
    {
        view.showStatusMessage ("Stop recording first (R or Space)", true);
        return;
    }
    finishPendingEdit();
    if (isPlaying())
        togglePlayPause();   // the start screen has no Stop button
    view.showHomeScreen (true);
    commandManager.commandStatusChanged();
}

void AppController::afterProjectReplaced()
{
    view.showHomeScreen (false);   // New, Open and recovery all lead to the workspace
    // ProjectDocument has already replaced the Edit's content (cleared or loaded).
    session.setPositionSeconds (0.0);
    session.applySettings (document.getSettings());
    updateRecordingFolder();
    openMidiClipId = 0;   // ids of another project mean nothing here
    editClipboardKind = EditClipboardKind::empty;
    clipClipboard.clear();
    noteClipboard.clear();
    view.getWorkspaces().getArrangeView().clearSelection();
    view.getWorkspaces().getPianoRoll().setSelectedNotes ({});
    automationTrackId = 0;
    analyser->cancelAll();   // clip ids of another project mean nothing here either
    analysisStore.clear();
    refreshViews();
}

core::Result AppController::importAudioFile (const juce::File& file)
{
    const auto result = document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, file));
    refreshViews();
    return result;
}

void AppController::importAudioWithChooser()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Import audio file",
                                                       juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                       "*.wav;*.aif;*.aiff;*.flac;*.ogg");

    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& chooser)
    {
        const auto file = chooser.getResult();
        if (file == juce::File())
            return;   // cancelled

        reportResult (importAudioFile (file), "Imported " + file.getFileName());
    });
}

void AppController::openAudioSettings()
{
    showAudioSettings (session.getEngineHost().getAudioDeviceManager(), &view);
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
    rememberRecentProject (folder);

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
    if (result.wasOk() && document.hasFile()) rememberRecentProject (toFile (*document.getFolder()));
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
            if (result.wasOk() && document.hasFile()) rememberRecentProject (toFile (*document.getFolder()));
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
                         quantizeNotesCommand, selectAllNotesCommand, copySelectionCommand, cutSelectionCommand,
                         pasteClipboardCommand, duplicateSelectionCommand, clearSelectionCommand,
                         importMidiCommand, exportMidiCommand,
                         analyseClipsCommand, showHome, handControl, lightInstrument, letAiAct });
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
            info.setInfo (session.isPlaying() ? "Pause" : "Play", "Start or pause playback", "Transport", 0);
            info.addDefaultKeypress (juce::KeyPress::spaceKey, 0);
            break;
        case recordToggle:
            info.setInfo (session.isRecording() ? "Stop Recording" : "Record", "Record from the chosen audio input onto a new track", "Transport", 0);
            info.addDefaultKeypress ('r', 0);
            break;
        case goToStart:
            info.setInfo ("Go to Start", "Move the playback position to the beginning", "Transport", 0);
            info.addDefaultKeypress (juce::KeyPress::homeKey, 0);
            info.addDefaultKeypress (juce::KeyPress::returnKey, 0);
            break;
        case importAudio:
            info.setInfo ("Import Audio...", "Add an audio file (WAV, AIFF, FLAC, Ogg) on a new track", "File", 0);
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
        case selectAllNotesCommand:
            if (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose)
            {
                info.setInfo ("Select All Notes", "Select every note of the clip in the piano roll", "Edit", 0);
                info.setActive (! view.getWorkspaces().getPianoRoll().getContent().notes.empty());
            }
            else
            {
                info.setInfo ("Select All Clips", "Select every clip in Arrange", "Edit", 0);
                info.setActive (! view.getWorkspaces().getArrangeView().getContent().clips.empty());
            }
            info.addDefaultKeypress ('a', cmd);
            break;
        case copySelectionCommand:
        case cutSelectionCommand:
        {
            const bool notes = view.getWorkspaces().getCurrentWorkspace() == Workspace::compose;
            const bool hasSelection = notes ? ! view.getWorkspaces().getPianoRoll().getSelectedNotes().empty()
                                            : ! view.getWorkspaces().getArrangeView().getSelectedClipIds().empty();
            const bool copy = id == copySelectionCommand;
            info.setInfo (copy ? "Copy" : "Cut", copy ? "Copy the selected notes or clips into AURORA's clipboard"
                                                       : "Cut the selected notes or clips into AURORA's clipboard", "Edit", 0);
            info.setActive (hasSelection);
            info.addDefaultKeypress (copy ? 'c' : 'x', cmd);
            break;
        }
        case pasteClipboardCommand:
            info.setInfo ("Paste", "Paste AURORA clipboard contents at the playback position", "Edit", 0);
            info.setActive (editClipboardKind != EditClipboardKind::empty);
            info.addDefaultKeypress ('v', cmd);
            break;
        case duplicateSelectionCommand:
            info.setInfo ("Duplicate", "Repeat the selected notes or clips", "Edit", 0);
            info.setActive (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose
                                ? ! view.getWorkspaces().getPianoRoll().getSelectedNotes().empty()
                                : ! view.getWorkspaces().getArrangeView().getSelectedClipIds().empty());
            info.addDefaultKeypress ('d', cmd);
            break;
        case clearSelectionCommand:
            info.setInfo ("Clear Selection", "Clear the current selection", "Edit", 0);
            info.setActive (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose
                                ? ! view.getWorkspaces().getPianoRoll().getSelectedNotes().empty()
                                : ! view.getWorkspaces().getArrangeView().getSelectedClipIds().empty());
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
        case handControl:
            info.setInfo ("Hand Control (Camera, Experimental)", "Work AURORA with your hand in front of the camera", "View", 0);
            info.setTicked (view.getHandControl().isEnabled());
           #if AURORA_HAND_VISION
            info.setActive (HandCamera::isSupported());
           #else
            info.setActive (false);
           #endif
            info.addDefaultKeypress ('h', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier);
            break;
        case lightInstrument:
            info.setInfo ("Improvisation Studio", "Play in the air, together with Aurora and the connected AIs", "View", 0);
            info.setTicked (view.getLightView().isOpen());
            info.addDefaultKeypress ('l', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier);
            break;
        case letAiAct:
            info.setInfo ("Let Claude Act", "AI apps (Claude Desktop, ...) may change this project, play and stop by themselves; every step can be undone", "View", 0);
            info.setTicked (aiActsUnasked && isMcpEnabled());
            break;
        case showHome:
            info.setInfo ("Home", "Back to the start screen; the project stays open", "View", 0);
            info.setActive (! view.isHomeScreenVisible());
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
            if (id == showMix) info.addDefaultKeypress ('x', 0);
            else if (id == showCompose) info.setActive (false);
            else info.addDefaultKeypress ('1' + (int) w, cmd);
            break;
        }
        default:
            break;
    }
}

bool AppController::perform (const InvocationInfo& info)
{
    if (info.commandID == lightInstrument)
    {
        view.showLightView (! view.getLightView().isOpen());
        commandManager.commandStatusChanged();
        return true;
    }
    if (info.commandID == letAiAct)
    {
        // Taking the permission back disconnects nobody: from then on every change is asked for.
        const bool on = ! (aiActsUnasked && isMcpEnabled());
        const auto result = on ? setMcpEnabled (true, true) : core::Result::ok();
        setAiActsUnasked (on && result.wasOk(), true);
        if (result.failed())
            view.showStatusMessage (juce::String::fromUTF8 (result.getError().c_str()), true);
        else
            view.showStatusMessage (juce::String::fromUTF8 (on ? "Claude 现在可以直接动手了。每一步都能按 Ctrl+Z 撤销。" : "收回来了：AI 要改东西会先问你。连线没有断。"));
        return true;
    }
    if (info.commandID != handControl && info.commandID != audioSettings && info.commandID != playStop && info.commandID != goToStart)
        view.showLightView (false);   // nor behind the light instrument

    // Nothing happens behind the start screen: a shortcut that is not about
    // files shows the workspace it works on first.
    if (view.isHomeScreenVisible() && info.commandID != newProject && info.commandID != openProject && info.commandID != audioSettings
        && info.commandID != showHome && info.commandID != handControl)
        view.showHomeScreen (false);

    // These two start or stop a recording themselves.
    if (info.commandID == recordToggle)  { (void) toggleRecording(); return true; }
    if (info.commandID == showHome)      { goHome(); return true; }
    if (info.commandID == handControl)
    {
        // Later, not now: it may be the hand itself that chose this, and then the
        // camera is still busy reporting that very hand.
        juce::MessageManager::callAsync ([this, stillThere = std::weak_ptr<bool> (alive)]
        {
            if (! stillThere.expired())
                setHandControl (! view.getHandControl().isEnabled());
        });
        return true;
    }
    if (info.commandID == playStop)      { endMasterVolumeDrag(); togglePlayPause(); return true; }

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

        case playStop:      togglePlayPause(); return true;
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
            (void) quantizeNotes (roll.getContent().clipId, roll.getSelectedNotes(), roll.getGridBeats());
            return true;
        }
        case selectAllNotesCommand:
            if (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose)
                view.getWorkspaces().getPianoRoll().selectAll();
            else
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
            if (info.commandID == showMix) view.getWorkspaces().toggleMixer();
            else view.getWorkspaces().showWorkspace (workspaceForCommand (info.commandID));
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
            menu.addCommandItem (&commandManager, showHome);
            menu.addCommandItem (&commandManager, handControl);
            menu.addCommandItem (&commandManager, lightInstrument);
            menu.addCommandItem (&commandManager, letAiAct);
            menu.addItem (webLookupMenuId, juce::String::fromUTF8 ("允许上网查资料（GPT 代答时什么都能查；Aurora 自己只查维基百科）"), true, webLookupAllowed);
            menu.addItem (notebookMenuId, juce::String::fromUTF8 ("学习笔记本……"), true, false);
            menu.addItem (operationsMenuId, juce::String::fromUTF8 ("操作记录（她做过的每件事，只存在这台电脑）……"), operationsFile.existsAsFile(), false);
            if (standIn.isThere())
                menu.addItem (standInMenuId, juce::String::fromUTF8 ("先由 GPT 代答（文字会送到网上；不勾就换回 Aurora 自己）"), true, standInOn);
            if (standIn.isThere() && brain.isThere())
                menu.addItem (askHelperMenuId, juce::String::fromUTF8 ("Aurora 不会的可以自己去问 GPT（只送出那一句问题）"), true, helperAllowed);
            if (brain.isThere())
                menu.addItem (newBrainMenuId, juce::String::fromUTF8 ("Aurora 用新大脑（不勾就换回之前的）"), true, newBrainOn);
           #if AURORA_HAS_LOCAL_LLM
            if (modelDownload != nullptr && modelDownload->isRunning())
                menu.addItem (helperMenuId, juce::String::fromUTF8 ("停止下载 Aurora 的小助手"));
            else if (! isLocalModelAvailable())
                menu.addItem (helperMenuId, juce::String::fromUTF8 ("下载 Aurora 的小助手（")
                                              + juce::String (static_cast<double> (agent::defaultLocalModel().approxBytes) / 1.0e9, 1) + juce::String::fromUTF8 (" GB，免费，离线能用）"));
           #endif
            menu.addSeparator();
            for (auto id : { showArrange, showMix, showAIStudio })
                menu.addCommandItem (&commandManager, id);
            menu.addSeparator();
            for (auto id : { zoomIn, zoomOut, zoomToFit })
                menu.addCommandItem (&commandManager, id);
            break;
        case 3:
            menu.addCommandItem (&commandManager, playStop);
            menu.addCommandItem (&commandManager, recordToggle);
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
            break;
        default:
            break;
    }

    return menu;
}

void AppController::menuItemSelected (int menuItemID, int)
{
    if (menuItemID == helperMenuId)
        downloadOrCancelLocalModel();
    if (menuItemID == notebookMenuId)
        showNotebook();
    if (menuItemID == operationsMenuId)
        operationsFile.revealToUser();
    if (menuItemID == standInMenuId)
        setStandIn (! standInOn);
    if (menuItemID == askHelperMenuId)
        setHelperAllowed (! helperAllowed);
    if (menuItemID == newBrainMenuId)
        setNewBrain (! newBrainOn);
    if (menuItemID == webLookupMenuId)
        setWebLookupAllowed (! webLookupAllowed);
    if (menuItemID >= recordingInputMenuBase && menuItemID < recordingInputMenuBase + 256)
    {
        setRecordingInput (menuItemID - recordingInputMenuBase);
        const auto inputs = session.getAudioInputs();
        if (recordingInput < (int) inputs.size())
            view.showStatusMessage ("Recording input: " + juce::String::fromUTF8 (inputs[(size_t) recordingInput].name.c_str()));
    }
}

} // namespace aurora::desktop
