// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/hand/SamplePoses.h"
#include "AppController.h"
#include "NotebookView.h"
#include "MainComponent.h"
#include "MainWindow.h"
#include "SmokeTest.h"
#include "SoundCheck.h"
#include "Theme.h"

#include "aurora/analysis/ClipAnalysisStore.h"
#include "aurora/core/BuildInfo.h"
#include "aurora/core/LaunchOptions.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/EngineHost.h"
#include "aurora/engine/testing/HostedAudio.h"
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectDocument.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <iostream>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#if JUCE_WINDOWS
 #define WIN32_LEAN_AND_MEAN
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace aurora::desktop
{
namespace
{
    juce::File smokeLogFile;
    juce::String smokeLastStep { "startup" };

    void writeSmokeLogLine (const juce::String& line, bool truncate = false)
    {
        smokeLastStep = line;
        if (smokeLogFile == juce::File()) return;
        juce::FileOutputStream stream (smokeLogFile);
        if (! stream.openedOk()) return;
        if (truncate)
        {
            stream.setPosition (0);
            stream.truncate();
        }
        stream.writeText (line + "\n", false, false, nullptr);
        stream.flush();
    }

    void smokeTerminateHandler()
    {
        juce::String message = "terminate";
        if (const auto error = std::current_exception())
            try { std::rethrow_exception (error); }
            catch (const std::exception& e) { message += ": "; message += e.what(); }
            catch (...) { message += ": non-std exception"; }
        writeSmokeLogLine (message);
        std::abort();
    }
}

class AuroraApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    /** A second start only brings the first window back: two AURORAs would fight
        over the AI connection and the players. Starts with arguments (smoke test,
        plug-in scan, playtest) are their own thing. */
    bool moreThanOneInstanceAllowed() override          { return getCommandLineParameters().trim().isNotEmpty(); }

    void initialise (const juce::String& commandLine) override
    {
        const bool smoke = SmokeTest::isRequested (commandLine);
        smokeMode = smoke;
        if (smoke)
        {
           #if JUCE_WINDOWS
            // Long steps keep the message thread busy. After 5 s Windows would lay a "not responding"
            // stand-in over the window, and the presses in the check would land on that.
            DisableProcessWindowsGhosting();
           #endif
            smokeLogFile = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_LOG", {});
            writeSmokeLogLine ("AURORA smoke test: starting", true);
            std::set_terminate (smokeTerminateHandler);
        }
        // M4d: started by AURORA itself to scan plug-ins in a separate process:
        // no window, no project; it quits when the scanning AURORA goes away.
        if (engine::EngineHost::runPluginScanProcess (commandLine))
            return;

        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);

        const auto words = juce::JUCEApplicationBase::getCommandLineParameterArray();
        const bool soundCheckMode = ! smoke && SoundCheck::isRequested (words);
        if (soundCheckMode)
            SoundCheck::copySettings();

        engine::EngineHost::Options options;
        options.scanPluginsInSeparateProcess = true;
        if (soundCheckMode)
            options.applicationName = SoundCheck::applicationName;
        if (smoke)
            options.applicationName = "AURORA Smoke Test";   // own settings: never adds to the user's plug-in list
        engineHost = std::make_unique<engine::EngineHost> (options);
        editSession = std::make_unique<engine::EditSession> (*engineHost);
        document = std::make_unique<project::ProjectDocument>();
        document->setContent (editSession.get());   // project.json + the Edit are saved and opened together

        const auto status = juce::String (core::describeBuild (core::getBuildInfo()))
                          + "  |  Audio: " + engineHost->describeAudioDevice();

        // Autosave: one slot per user. Only the first running AURORA uses it, so two
        // windows never overwrite each other's snapshot. The smoke test uses its own slot.
        if (smoke || soundCheckMode)
            autosave = std::make_unique<project::Autosave> (toPath (getSmokeTestFolder().getChildFile ("Autosave.aurora")));
        else if (autosaveLock.enter (0))
            autosave = std::make_unique<project::Autosave> (toPath (juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                                                       .getChildFile ("AURORA/Autosave/Current.aurora")));

        const auto commandLineArguments = juce::JUCEApplicationBase::getCommandLineParameterArray();
        std::vector<std::string> argumentStorage;
        std::vector<std::string_view> argumentViews;
        argumentStorage.reserve (static_cast<std::size_t> (commandLineArguments.size()));
        for (const auto& argument : commandLineArguments)
            argumentStorage.push_back (argument.toStdString());
        argumentViews.reserve (argumentStorage.size());
        for (const auto& argument : argumentStorage)
            argumentViews.emplace_back (argument);
        const bool playtestAutoApprove = core::hasPlaytestAutoApproveArgument (argumentViews);

        auto content = std::make_unique<MainComponent> (status);
        auto& mainComponent = *content;
        controller = std::make_unique<AppController> (*document, *editSession, mainComponent, autosave.get(), playtestAutoApprove);

        mainWindow = std::make_unique<MainWindow> (controller->getWindowTitle(), std::move (content), ! smoke);
        controller->onTitleChanged = [this] (const juce::String& title) { if (mainWindow) mainWindow->setName (title); };

       #if JUCE_MAC
        juce::MenuBarModel::setMacMainMenu (controller.get());
       #else
        mainWindow->setMenuBar (controller.get());
       #endif

        mainComponent.grabKeyboardFocus();   // so shortcuts work right away

        if (smoke)
        {
            controller->localModelAllowed = false;
            (void) controller->startBodyLink (getSmokeTestFolder().getChildFile ("body-link.json"));
            startSmokeTest (status, mainComponent);
        }
        else if (soundCheckMode)
        {
            controller->localModelAllowed = false;
            soundCheck = std::make_unique<SoundCheck> (words, *controller, *engineHost, *editSession, *document, getSmokeTestFolder(), [this] (bool ok)
            {
                setApplicationReturnValue (ok ? 0 : 1);
                quit();
            });
        }
        else
        {
            if (const auto r = controller->startBodyLink(); r.failed())
                juce::Logger::writeToLog ("Body link: " + juce::String (r.getError()));
            controller->restoreHomeSettings();
            controller->offerRecovery();
            controller->restoreAssistantSettings();   // MCP on, if the user left it on
            controller->enableBand (BandCaller::findList());
            controller->enableBrain (BrainCaller().findSetup());
            controller->enableStandIn (BrainCaller ("GPT", "aurora-gpt.json").findSetup());
            controller->enableVoice (controller->getVoiceChat().findSetup());
        }
    }

    void shutdown() override
    {
        if (smokeMode) writeSmokeLogLine ("shutdown: begin");
        writeSmokeLogLine ("shutdown: destroy smoke timer");
        smokeTest.reset();
        soundCheck.reset();

       #if JUCE_MAC
        juce::MenuBarModel::setMacMainMenu (nullptr);
       #else
        if (mainWindow != nullptr)
            mainWindow->setMenuBar (nullptr);
       #endif

        if (controller != nullptr)
        {
            writeSmokeLogLine ("shutdown: discard autosave");
            controller->discardAutosave();   // normal quit: nothing to recover next time
        }

        writeSmokeLogLine ("shutdown: destroy controller");
        controller.reset();   // refers to the window content, the document and the Edit
        writeSmokeLogLine ("shutdown: destroy main window");
        mainWindow.reset();
        writeSmokeLogLine ("shutdown: destroy document");
        document.reset();     // its undo history holds commands that refer to the Edit
        writeSmokeLogLine ("shutdown: destroy edit session");
        editSession.reset();
        writeSmokeLogLine ("shutdown: destroy engine host");
        engineHost.reset();
        writeSmokeLogLine ("shutdown: destroy autosave");
        autosave.reset();
        writeSmokeLogLine ("shutdown: release autosave lock");
        autosaveLock.exit();

        writeSmokeLogLine ("shutdown: cleanup smoke folder");
        if (smokeTestFolder != juce::File())
            smokeTestFolder.deleteRecursively();

        writeSmokeLogLine ("shutdown: clear look and feel");
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    void systemRequestedQuit() override
    {
        if (controller == nullptr)
        {
            quit();
            return;
        }

        controller->confirmDiscardChanges ([] { juce::JUCEApplication::quit(); });
    }

    void anotherInstanceStarted (const juce::String&) override
    {
        if (mainWindow == nullptr)
            return;
        if (mainWindow->isMinimised())
            mainWindow->setMinimised (false);
        mainWindow->toFront (true);
    }

private:
    /** Temporary folder for everything the smoke test writes; deleted at shutdown. */
    juce::File getSmokeTestFolder()
    {
        if (smokeTestFolder == juce::File())
        {
            smokeTestFolder = juce::File::createTempFile ("aurora-smoke");
            smokeTestFolder.createDirectory();
        }
        return smokeTestFolder;
    }

    /** One second of a 440 Hz sine, 44.1 kHz stereo, in the smoke test folder. */
    juce::File writeSmokeTestWav()
    {
        auto file = getSmokeTestFolder().getChildFile ("smoke-sine.wav");

        constexpr double sampleRate = 44100.0;
        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto v = 0.25f * (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * i / sampleRate);
            buffer.setSample (0, i, v);
            buffer.setSample (1, i, v);
        }

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
        if (stream == nullptr)
            return {};

        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sampleRate, 2, 16, {}, 0));
        if (writer == nullptr)
            return {};

        stream.release();   // the writer owns the stream now
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        return file;
    }

    /** M5b: 10 s of clicks at 120 BPM over a quiet A minor chord, 44.1 kHz mono. */
    juce::File writeSmokeTestBeatWav()
    {
        auto file = getSmokeTestFolder().getChildFile ("smoke-beat.wav");

        constexpr double sampleRate = 44100.0;
        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 10.0));
        juce::Random random (42);
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const double t = i / sampleRate;
            const double sinceBeat = std::fmod (t, 0.5);
            double v = 0.6 * std::exp (-sinceBeat / 0.01) * (random.nextFloat() * 2.0f - 1.0f);
            for (const double hz : { 220.0, 261.63, 329.63 })
                v += 0.05 * std::sin (juce::MathConstants<double>::twoPi * hz * t);
            buffer.setSample (0, i, (float) v);
        }

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());
        if (stream == nullptr)
            return {};

        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sampleRate, 1, 16, {}, 0));
        if (writer == nullptr)
            return {};

        stream.release();
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        return file;
    }

    /** Exercises the main UI paths through the same commands a user triggers,
        then quits with exit code 0 (pass) or 1 (fail). See SmokeTest.h. */
    void startSmokeTest (const juce::String& status, MainComponent& view)
    {
        juce::Logger::writeToLog ("AURORA smoke test: started. " + status);

        smokeTest = std::make_unique<SmokeTest> (2000, [this, &view]
        {
            auto& commands = controller->getCommandManager();
            juce::StringArray failures;
            auto check = [this, &failures] (bool ok, const juce::String& what)
            {
                writeSmokeLogLine ("check: " + what);
                if (ok)
                    return;

                juce::String diagnostic = what + " [tracks=" + juce::String (editSession->getNumAudioTracks())
                    + ", clips=" + juce::String ((int) editSession->getAudioClips().size())
                    + ", isRecording=" + juce::String (controller->isRecording() ? "true" : "false")
                    + ", canRedo=" + juce::String (document->getCommandBus().canRedo() ? "true" : "false")
                    + ", undo=\"" + juce::String (document->getCommandBus().getUndoDescription().c_str())
                    + "\", redo=\"" + juce::String (document->getCommandBus().getRedoDescription().c_str()) + "\"]";
                failures.add (diagnostic);
                writeSmokeLogLine ("  not ok: " + diagnostic);
            };
            check (controller->isBodyServerListening() && ! controller->isBodyClientConnected(),
                   "BodyServer listens on loopback and starts disconnected");

            const auto saveShot = [&view] (const juce::String& suffix)
            {
                const auto shot = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_SCREENSHOT", {});
                if (shot.isEmpty())
                    return;
                const juce::File target (shot);
                const auto file = target.getSiblingFile (target.getFileNameWithoutExtension() + suffix + ".png");
                file.deleteFile();
                juce::FileOutputStream out (file);
                if (out.openedOk())
                    juce::PNGImageFormat().writeImageToStream (view.createComponentSnapshot (view.getLocalBounds()), out);
            };

            auto& home = view.getHomeScreen();
            check (view.isHomeScreenVisible() && ! view.getAssistantOrb().isVisible(), "start screen appears at launch");
            check (! home.getResumeButton().isVisible(), "nothing to go back to at launch");
            check (home.getSpokenLine().isNotEmpty() && home.getOrb().isShowing(), "start screen shows the orb and its line");
            saveShot ("-home");
            home.onNew();
            check (! view.isHomeScreenVisible(), "New enters the arrangement workspace");
            check (view.getWorkspaces().getCurrentWorkspace() == Workspace::arrange, "New opens Arrange");

            try
            {
            writeSmokeLogLine ("startup: inspect window");
            check (mainWindow != nullptr && mainWindow->isVisible(), "window visible");

            writeSmokeLogLine ("workspace: show Mix");
            check (commands.invokeDirectly (AppController::showMix, false), "invoke showMix");
            check (view.getWorkspaces().getCurrentWorkspace() == Workspace::mix
                     && view.getTransportBar().isShowingMixerOpen(), "Mix workspace shown");
            {
                // The corner orb: a conversation that changes nothing until Apply.
                auto& orb = view.getAssistantOrb();
                auto& popup = view.getAssistantPopup();
                check (orb.isVisible() && view.getLocalBounds().contains (orb.getBounds()), "assistant orb is in the workspace");
                orb.onClick();
                check (popup.isVisible() && ! popup.isOfferingChange(), "the orb opens the conversation");

                popup.submit (juce::String::fromUTF8 ("怎么录音？"));
                check (popup.getReplyText().isNotEmpty() && ! popup.isOfferingChange(), "a question is only answered");

                const auto tracks = editSession->getNumAudioTracks();
                popup.submit ("add a track");
                check (popup.isOfferingChange() && editSession->getNumAudioTracks() == tracks, "a request is shown first");
                saveShot ("-orb");
                popup.clickNotNow();
                check (! popup.isOfferingChange() && editSession->getNumAudioTracks() == tracks, "Not now changes nothing");
                popup.submit ("add a track");
                popup.clickApply();
                check (! popup.isOfferingChange() && editSession->getNumAudioTracks() == tracks + 1, "Apply makes the change");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == tracks, "undo the orb's change");
                popup.onClose();
                check (! popup.isVisible(), "the conversation closes");

                view.setOrbPreferences (true, true);
                check (! orb.isVisible(), "the orb can be hidden");
                view.setOrbPreferences (false, false);
                check (orb.isVisible(), "the orb comes back");
            }

            // M1a: import a generated WAV, play it, undo the import.
            writeSmokeLogLine ("audio: write test WAV");
            const auto wav = writeSmokeTestWav();
            check (wav.existsAsFile(), "write test WAV");
            check (controller->importAudioFile (wav).wasOk(), "import audio");
            check (editSession->getNumAudioTracks() == 1 && editSession->getAudioClips().size() == 1, "one track, one clip");
            check (view.getWorkspaces().getArrangeView().getContent().clips.size() == 1
                     && view.getWorkspaces().getArrangeView().getContent().tracks.size() == 1, "clip shown in Arrange");
            check (editSession->getContentEndSeconds() > 0.9, "clip length");

            // Home and back: the open project is untouched.
            check (commands.invokeDirectly (AppController::playStop, false) && controller->isPlaying(), "play before Home");
            view.getTransportBar().onHomeClicked();
            check (view.isHomeScreenVisible() && ! controller->isPlaying(), "Home shows the start screen and pauses");
            check (home.getResumeButton().isVisible(), "the start screen offers the way back");
            saveShot ("-home-again");
            home.onResume();
            check (! view.isHomeScreenVisible() && editSession->getAudioClips().size() == 1, "back in the same project");
            check (commands.invokeDirectly (AppController::showHome, false) && view.isHomeScreenVisible(), "View > Home");
            home.onResume();
            saveShot ("-home-button");

            check (commands.invokeDirectly (AppController::playStop, false) && controller->isPlaying(), "play");
            check (commands.invokeDirectly (AppController::playStop, false) && ! controller->isPlaying(), "stop");

            // Reaching the end stops playback; Play from there starts again at 0.
            const auto end = editSession->getContentEndSeconds();
            check (commands.invokeDirectly (AppController::playStop, false) && controller->isPlaying(), "play again");
            editSession->setPositionSeconds (end + 0.01);
            controller->updateTransport();
            check (! controller->isPlaying(), "auto-stop at end");
            check (view.getTransportBar().getPositionText() != "0:00.000", "position shown at end");
            check (commands.invokeDirectly (AppController::playStop, false) && controller->isPlaying()
                     && editSession->getPositionSeconds() < 0.5, "play from end restarts at 0");
            check (commands.invokeDirectly (AppController::playStop, false) && ! controller->isPlaying(), "stop again");

            {
                // M2a: tracks, mute/solo and the timeline, through the same paths as clicks.
                auto& arrange = view.getWorkspaces().getArrangeView();
                check (commands.invokeDirectly (AppController::showArrange, false), "show Arrange");
                check (commands.invokeDirectly (AppController::addTrackCommand, false) && arrange.getContent().tracks.size() == 2, "Add Track (Ctrl+T)");
                check (arrange.getContent().tracks[1].name == "Track 2", "new track named Track 2");
                const auto first = arrange.getContent().tracks[0].trackId;
                const auto second = arrange.getContent().tracks[1].trackId;

                arrange.onSetMute (first, true);
                check (arrange.getContent().tracks[0].muted && editSession->getAudioTracks()[0].muted, "mute shown");
                arrange.onSetSolo (second, true);
                check (arrange.getContent().tracks[1].solo, "solo shown");
                check (commands.invokeDirectly (AppController::undo, false) && ! arrange.getContent().tracks[1].solo, "undo solo");
                check (commands.invokeDirectly (AppController::undo, false) && ! arrange.getContent().tracks[0].muted, "undo mute");

                arrange.onDeleteTrack (first);
                check (arrange.getContent().tracks.size() == 1 && arrange.getContent().clips.empty(), "delete track with its clip");
                check (commands.invokeDirectly (AppController::undo, false) && arrange.getContent().clips.size() == 1
                         && arrange.getContent().tracks[0].trackId == first, "undo delete track");

                const auto zoom = arrange.getPixelsPerSecond();
                check (commands.invokeDirectly (AppController::zoomIn, false) && arrange.getPixelsPerSecond() > zoom, "zoom in");
                check (commands.invokeDirectly (AppController::zoomOut, false)
                         && std::abs (arrange.getPixelsPerSecond() - zoom) < 0.001, "zoom out");
                arrange.onPositionClicked (0.5);
                check (std::abs (editSession->getPositionSeconds() - 0.5) < 0.01, "click on the timeline moves the position");

                // Paint the timeline once (waveforms may still be loading), so drawing runs in the test.
                const auto image = arrange.createComponentSnapshot (arrange.getLocalBounds());
                check (image.isValid() && arrange.getWidth() > 300 && arrange.getHeight() > 200, "timeline painted");
                if (auto shot = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_SCREENSHOT", {}); shot.isNotEmpty())
                {
                    juce::Thread::sleep (500);   // the waveform is read on a background thread
                    juce::PNGImageFormat png;
                    juce::FileOutputStream out { juce::File (shot) };
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        png.writeImageToStream (mainWindow->createComponentSnapshot (mainWindow->getLocalBounds()), out);
                    }
                }

                {
                    // M2b: select, move to the other track, trim, split, delete, drop files; each undone again.
                    const auto clipId = arrange.getContent().clips.at (0).clipId;
                    arrange.setSelectedClipId (clipId);
                    {
                        const auto before = editSession->findAudioClip (clipId);
                        const auto originalLength = before ? before->lengthSeconds : 0.0;
                        check (before.has_value() && arrange.onTrimClip != nullptr, "prepare clip selection undo regression");
                        arrange.onTrimClip (clipId, 0.1, std::max (0.1, originalLength - 0.1));
                        const auto editedLength = editSession->findAudioClip (clipId)->lengthSeconds;
                        check (commands.invokeDirectly (AppController::undo, false), "undo clip edit before selecting another track");
                        const auto undoStepsAfterUndo = document->getCommandBus().getNumUndoSteps();
                        const auto dirtyAfterUndo = document->hasUnsavedChanges();
                        auto& lanesForSelection = arrange.getLaneComponentForTesting();
                        int secondTrackY = 0;
                        while (secondTrackY < lanesForSelection.getHeight()
                               && arrange.trackIndexAtLaneY (secondTrackY) != 1)
                            ++secondTrackY;
                        check (secondTrackY < lanesForSelection.getHeight(), "find Track 2 lane for selection undo regression");
                        const auto positionBeforeTrackSelection = editSession->getPositionSeconds();
                        auto source = juce::Desktop::getInstance().getMainMouseSource();
                        const auto now = juce::Time::getCurrentTime();
                        juce::MouseEvent selectOther (source, { 12.0f, (float) secondTrackY }, {}, juce::MouseInputSource::defaultPressure,
                            juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation,
                            juce::MouseInputSource::defaultTiltX, juce::MouseInputSource::defaultTiltY,
                            &lanesForSelection, &lanesForSelection, now, { 12.0f, (float) secondTrackY }, now, 1, false);
                        lanesForSelection.mouseDown (selectOther);
                        juce::MouseEvent releaseOther (source, { 12.0f, (float) secondTrackY }, {}, juce::MouseInputSource::defaultPressure,
                            juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation,
                            juce::MouseInputSource::defaultTiltX, juce::MouseInputSource::defaultTiltY,
                            &lanesForSelection, &lanesForSelection, now, { 12.0f, (float) secondTrackY }, now, 1, false);
                        lanesForSelection.mouseUp (releaseOther);
                        check (arrange.getSelectedTrackId() == second, "selecting another track targets Track 2");
                        editSession->setPositionSeconds (positionBeforeTrackSelection);
                        check (document->getCommandBus().getNumUndoSteps() == undoStepsAfterUndo
                                 && document->getCommandBus().canRedo() && document->hasUnsavedChanges() == dirtyAfterUndo,
                               "selecting another track preserves undo count, redo and dirty state");
                        check (commands.invokeDirectly (AppController::redo, false)
                                 && std::abs (editSession->findAudioClip (clipId)->lengthSeconds - editedLength) < 0.001
                                 && commands.invokeDirectly (AppController::undo, false)
                                 && std::abs (editSession->findAudioClip (clipId)->lengthSeconds - originalLength) < 0.001,
                               "undo after track selection still undoes the clip edit");
                    }
                    arrange.setSelectedClipId (clipId);
                    const auto steps = document->getCommandBus().getNumUndoSteps();
                    arrange.onMoveClip (clipId, second, 2.0);
                    auto clip = editSession->findAudioClip (clipId);
                    check (clip && clip->trackId == second && std::abs (clip->startSeconds - 2.0) < 0.001, "move clip to Track 2 at 2 s");
                    arrange.onTrimClip (clipId, 2.25, 0.5);
                    clip = editSession->findAudioClip (clipId);
                    check (clip && std::abs (clip->offsetSeconds - 0.25) < 0.001 && std::abs (clip->lengthSeconds - 0.5) < 0.001, "trim clip");
                    editSession->setPositionSeconds (2.5);
                    check (commands.invokeDirectly (AppController::splitAtPlayheadCommand, false)
                             && arrange.getContent().clips.size() == 2, "split at playhead (S)");
                    check (arrange.getSelectedClipId() == clipId
                             && commands.invokeDirectly (AppController::deleteClipCommand, false)
                             && arrange.getContent().clips.size() == 1 && arrange.getSelectedClipId() == 0, "delete selected clip");
                    arrange.onFilesDropped (juce::StringArray { wav.getFullPathName(), wav.getFullPathName() }, first, 4.0);
                    check (editSession->getAudioClips().size() == 3 && editSession->getNumAudioTracks() == 2, "drop two files onto Track 1");
                    arrange.onFilesDropped (juce::StringArray { wav.getFullPathName() }, 0, 0.0);
                    check (editSession->getNumAudioTracks() == 3, "drop below the tracks adds a track");
                    check (document->getCommandBus().getNumUndoSteps() == steps + 6, "each edit and each drop is one undo step");
                    {
                        controller->suppressDialogs = true;   // the failure is reported in the status bar only
                        const auto notAudio = smokeTestFolder.getChildFile ("not-audio.wav");
                        notAudio.replaceWithText ("this is not audio");
                        arrange.onFilesDropped (juce::StringArray { wav.getFullPathName(), notAudio.getFullPathName() }, first, 8.0);
                        check (editSession->getAudioClips().size() == 4 && editSession->getNumAudioTracks() == 3
                                 && document->getCommandBus().getNumUndoSteps() == steps + 6
                                 && ! document->getCommandBus().isInTransaction(), "a failed drop adds nothing, not even the good file");
                    }
                    for (int i = 0; i < 6; ++i)
                        check (commands.invokeDirectly (AppController::undo, false), "undo M2b edit");
                    clip = editSession->findAudioClip (clipId);
                    check (clip && clip->trackId == first && clip->startSeconds < 0.001 && editSession->getAudioClips().size() == 1
                             && editSession->getNumAudioTracks() == 2, "undo brings the clip back where it was");

                    // E: marquee-select two clips, copy them in-app, paste at the playhead, undo the paste.
                    arrange.onFilesDropped (juce::StringArray { wav.getFullPathName() }, second, 0.0);
                    const auto originals = editSession->getAudioClips();
                    check (originals.size() == 2, "prepare two clips for marquee copy");
                    const auto originalFirst = originals[0].clipId;
                    const auto originalSecond = originals[1].clipId;
                    auto& lanes = arrange.getLaneComponentForTesting();
                    auto gesture = [] (juce::Component& c, juce::Point<float> from, juce::Point<float> to)
                    {
                        auto source = juce::Desktop::getInstance().getMainMouseSource();
                        const auto now = juce::Time::getCurrentTime();
                        auto event = [&] (juce::Point<float> p, bool dragged)
                        {
                            return juce::MouseEvent (source, p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                                     juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                                                     juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                                                     juce::MouseInputSource::defaultTiltY, &c, &c, now, from, now, 1, dragged);
                        };
                        c.mouseDown (event (from, false));
                        for (int i = 1; i <= 8; ++i)
                            c.mouseDrag (event (from + (to - from) * ((float) i / 8.0f), true));
                        c.mouseUp (event (to, true));
                    };
                    arrange.clearSelection();
                    gesture (lanes, { 0.0f, 0.0f }, { 50.0f, 150.0f });
                    check (arrange.getSelectedClipIds().size() == 2, "marquee selects both clips");
                    check (commands.invokeDirectly (AppController::copySelectionCommand, false), "copy selected clips");
                    editSession->setPositionSeconds (5.0);
                    const auto beforePaste = document->getCommandBus().getNumUndoSteps();
                    check (commands.invokeDirectly (AppController::pasteClipboardCommand, false)
                             && editSession->getAudioClips().size() == 4
                             && document->getCommandBus().getNumUndoSteps() == beforePaste + 1,
                           "paste both clips in one undo step");
                    check (commands.invokeDirectly (AppController::undo, false) && editSession->getAudioClips().size() == 2
                             && editSession->findAudioClip (originalFirst).has_value()
                             && editSession->findAudioClip (originalSecond).has_value(),
                           "undo removes the pasted copies and keeps the original ids");
                    check (commands.invokeDirectly (AppController::undo, false) && editSession->getAudioClips().size() == 1,
                           "undo the second clip used by the clipboard smoke test");
                }

                check (commands.invokeDirectly (AppController::undo, false) && arrange.getContent().tracks.size() == 1, "undo Add Track");
            }

            check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 0, "undo import");
            check (! document->hasUnsavedChanges(), "clean after undoing import");

            // M3a: instrument track, MIDI clip, notes in the piano roll; every edit one undo step.
            {
                auto& arrange = view.getWorkspaces().getArrangeView();
                auto& pianoRoll = view.getWorkspaces().getPianoRoll();
                const auto steps = document->getCommandBus().getNumUndoSteps();

                check (commands.invokeDirectly (AppController::addInstrumentTrackCommand, false)
                         && arrange.getContent().tracks.size() == 1 && arrange.getContent().tracks[0].instrument, "Add Instrument Track (Ctrl+Shift+T)");
                const auto track = arrange.getContent().tracks.at (0).trackId;
                check (controller->setInstrument (track, engine::InstrumentPreset::bass).wasOk()
                         && arrange.getContent().tracks.at (0).instrumentPreset == "Bass", "switch the instrument preset");
                check (commands.invokeDirectly (AppController::undo, false)
                         && arrange.getContent().tracks.at (0).instrumentPreset == "Piano", "undo the instrument preset");
                arrange.onCreateMidiClip (track, 0.0);   // as a double-click in the first bar reports it
                check (editSession->getMidiClips().size() == 1 && editSession->getMidiClips()[0].startSeconds < 0.001
                         && arrange.getContent().clips.size() == 1 && arrange.getContent().clips[0].midi, "create a one-bar MIDI clip");
                const auto clip = controller->getOpenMidiClip();
                check (clip != 0, "new clip is the open one");

                arrange.onOpenMidiClip (clip);
                check (view.getWorkspaces().getCurrentWorkspace() == Workspace::compose && pianoRoll.getContent().clipId == clip,
                       "double-click opens the piano roll in the bottom panel");

                auto& workspaces = view.getWorkspaces();
                workspaces.setPanelHeight (360);
                check (workspaces.getRememberedPanelHeight() == 360, "bottom panel height is remembered");
                check (commands.invokeDirectly (AppController::showMix, false)
                         && workspaces.getCurrentWorkspace() == Workspace::mix, "X opens the mixer from the piano roll");
                check (commands.invokeDirectly (AppController::showMix, false)
                         && ! workspaces.isBottomPanelVisible(), "X closes the mixer");
                workspaces.showPianoRoll();

                pianoRoll.onAddNote (clip, { 60, 0.0, 1.0, 100 });
                pianoRoll.onAddNote (clip, { 64, 1.0, 1.0, 100 });
                pianoRoll.onAddNote (clip, { 67, 2.0, 2.0, 100 });
                check (pianoRoll.getContent().notes.size() == 3 && arrange.getContent().clips.at (0).notes.size() == 3, "add three notes");
                pianoRoll.onChangeNotes (clip, { { 60, 0.0, 1.0, 100 } }, { { 62, 0.5, 1.0, 100 } });
                check (pianoRoll.getContent().notes.at (0).pitch == 62, "move a note");
                check (editSession->measureOutputPeak (0.3, 0.6) > 0.05f, "the notes make sound");

                // M3b: velocity, rubber band, quantize, select all, preview, driven
                // like the user does it: mouse gestures on the piano roll itself.
                auto gesture = [] (juce::Component& c, juce::Point<float> from, juce::Point<float> to)
                {
                    auto source = juce::Desktop::getInstance().getMainMouseSource();
                    const auto now = juce::Time::getCurrentTime();
                    auto event = [&] (juce::Point<float> p, bool dragged)
                    {
                        return juce::MouseEvent (source, p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                                 juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                                                 juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                                                 juce::MouseInputSource::defaultTiltY, &c, &c, now, from, now, 1, dragged);
                    };
                    c.mouseDown (event (from, false));
                    for (int i = 1; i <= 8; ++i)
                        c.mouseDrag (event (from + (to - from) * ((float) i / 8.0f), true));
                    c.mouseUp (event (to, true));
                };

                const auto stepsBeforeVelocity = document->getCommandBus().getNumUndoSteps();
                auto& lane = pianoRoll.getVelocityComponent();
                const auto barX = pianoRoll.beatToX (2.0) + 2.0f;
                gesture (lane, { barX, 3.0f + (float) (lane.getHeight() - 6) * (1.0f - 100.0f / 127.0f) },
                               { barX, 3.0f + (float) (lane.getHeight() - 6) * (1.0f - 40.0f / 127.0f) });
                check (pianoRoll.getContent().notes.at (2).velocity == 40
                         && document->getCommandBus().getUndoDescription() == "Change Velocity"
                         && document->getCommandBus().getNumUndoSteps() == stepsBeforeVelocity + 1,
                       "drag a velocity bar down: one undo step");
                // Rubber band dragged from bottom right to top left over the first two notes.
                auto& gridArea = pianoRoll.getGridComponent();
                pianoRoll.setSelectedNotes ({});
                pianoRoll.centreOnPitch (63);
                gesture (gridArea, { pianoRoll.beatToX (1.9), pianoRoll.pitchToY (60) + 20.0f },
                                   { pianoRoll.beatToX (0.3), pianoRoll.pitchToY (64) - 4.0f });
                check (pianoRoll.getSelectedNotes().size() == 2 && pianoRoll.getContent().notes.size() == 3,
                       "drag a rectangle backwards selects the notes inside, adds none");
                pianoRoll.setGridBeats (1.0);
                const auto beforeQuantize = pianoRoll.getContent().notes;
                check (commands.invokeDirectly (AppController::quantizeNotesCommand, false)
                         && std::abs (pianoRoll.getContent().notes.at (0).startBeat - 1.0) < 1.0e-6
                         && std::abs (pianoRoll.getContent().notes.at (1).startBeat - 1.0) < 1.0e-6,
                       "quantize the rubber-band selection (Q)");
                const auto afterQuantize = pianoRoll.getContent().notes;
                check (commands.invokeDirectly (AppController::undo, false) && pianoRoll.getContent().notes == beforeQuantize,
                       "undo quantize");
                check (commands.invokeDirectly (AppController::redo, false) && pianoRoll.getContent().notes == afterQuantize,
                       "redo quantize");
                check (commands.invokeDirectly (AppController::undo, false), "undo quantize again");
                pianoRoll.setSelectedNotes ({ { 62, 0.5, 1.0, 100 } });
                pianoRoll.setGridBeats (1.0);
                check (commands.invokeDirectly (AppController::quantizeNotesCommand, false)
                         && std::abs (pianoRoll.getContent().notes.at (0).startBeat - 1.0) < 1.0e-6, "quantize the selected note (Q)");
                check (commands.invokeDirectly (AppController::undo, false)
                         && std::abs (pianoRoll.getContent().notes.at (0).startBeat - 0.5) < 1.0e-6, "undo quantize");
                check (commands.invokeDirectly (AppController::selectAllNotesCommand, false) && pianoRoll.getSelectedNotes().size() == 3,
                       "select all notes (Ctrl+A)");
                pianoRoll.setGridBeats (0.25);
                pianoRoll.onPreviewNote (60, 100);   // no audio device here: must simply not fail
                pianoRoll.onStopPreview();

                const std::vector<PianoRollNote> notesToMove { { 62, 0.5, 1.0, 100 }, { 64, 1.0, 1.0, 100 } };
                const std::vector<PianoRollNote> movedNotes { { 62, 0.75, 1.0, 100 }, { 64, 1.25, 1.0, 100 } };
                pianoRoll.setSelectedNotes (notesToMove);
                const auto beforeMultiMove = document->getCommandBus().getNumUndoSteps();
                pianoRoll.onChangeNotes (clip, notesToMove, movedNotes);
                check (pianoRoll.getContent().notes.at (0).startBeat == 0.75
                         && pianoRoll.getContent().notes.at (1).startBeat == 1.25
                         && document->getCommandBus().getNumUndoSteps() == beforeMultiMove + 1,
                       "move two selected notes in one command");
                check (commands.invokeDirectly (AppController::undo, false)
                         && pianoRoll.getContent().notes.at (0).startBeat == 0.5
                         && pianoRoll.getContent().notes.at (1).startBeat == 1.0,
                       "undo the two-note move");

                pianoRoll.setSelectedNotes (notesToMove);
                check (commands.invokeDirectly (AppController::copySelectionCommand, false), "copy selected notes");
                editSession->setPositionSeconds (1.5);   // beat 3 within the MIDI clip
                check (commands.invokeDirectly (AppController::pasteClipboardCommand, false)
                         && pianoRoll.getContent().notes.size() == 5
                         && pianoRoll.getContent().notes.at (3).startBeat == 3.0
                         && pianoRoll.getContent().notes.at (4).startBeat == 3.5,
                       "paste two notes at the playhead in one command");
                check (commands.invokeDirectly (AppController::undo, false) && pianoRoll.getContent().notes.size() == 3,
                       "undo the two-note paste");

                pianoRoll.setSelectedNotes ({ { 64, 1.0, 1.0, 100 } });
                check (commands.invokeDirectly (AppController::deleteClipCommand, false) && pianoRoll.getContent().notes.size() == 2
                         && arrange.getContent().clips.size() == 1, "Delete in Compose deletes the selected note, not the clip");

                view.getWorkspaces().finishSliding();
                const auto image = pianoRoll.createComponentSnapshot (pianoRoll.getLocalBounds());
                saveShot ("-pianoroll-panel");
                check (image.isValid() && pianoRoll.getWidth() > 300, "piano roll painted");
                if (auto shot = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_SCREENSHOT", {}); shot.isNotEmpty())
                {
                    const juce::File target (shot);
                    juce::FileOutputStream out (target.getSiblingFile (target.getFileNameWithoutExtension() + "-pianoroll.png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        juce::PNGImageFormat().writeImageToStream (image, out);
                    }
                }

                // M3c: export the notes to a MIDI file and import it again as a new instrument track.
                {
                    const auto midiFile = getSmokeTestFolder().getChildFile ("smoke.mid");
                    check (controller->exportMidiFile (midiFile).wasOk() && midiFile.existsAsFile(), "export MIDI");
                    check (controller->importMidiFile (midiFile).wasOk() && editSession->getNumAudioTracks() == 2
                             && editSession->getMidiClips().size() == 2
                             && editSession->getMidiClips()[1].notes.size() == editSession->getMidiClips()[0].notes.size(),
                           "import MIDI as a new instrument track");
                    check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 1,
                           "undo Import MIDI in one step");

                    const auto drumMidiFile = getSmokeTestFolder().getChildFile ("drums-channel-10.mid");
                    juce::MidiFile drumMidi;
                    drumMidi.setTicksPerQuarterNote (960);
                    juce::MidiMessageSequence drumSequence;
                    drumSequence.addEvent (juce::MidiMessage::noteOn (10, 36, (juce::uint8) 110), 0.0);
                    drumSequence.addEvent (juce::MidiMessage::noteOff (10, 36), 240.0);
                    drumSequence.addEvent (juce::MidiMessage::endOfTrack(), 960.0);
                    drumMidi.addTrack (drumSequence);
                    {
                        juce::FileOutputStream out (drumMidiFile);
                        check (out.openedOk() && drumMidi.writeTo (out, 0), "write channel 10 MIDI fixture");
                    }
                    check (controller->importMidiFile (drumMidiFile).wasOk()
                             && editSession->getAudioTracks().size() == 2
                             && editSession->getAudioTracks()[1].instrumentPreset == "Drum Kit",
                           "MIDI channel 10 imports as Drum Kit");
                    check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 1,
                           "undo channel 10 MIDI import in one step");

                    // The same file dropped onto Arrange below the tracks, as the OS delivers a drop.
                    const juce::StringArray dropped { midiFile.getFullPathName() };
                    check (arrange.isInterestedInFileDrag (dropped), "Arrange accepts a dragged .mid file");
                    arrange.filesDropped (dropped, arrange.getWidth() / 2, arrange.getHeight() - 20);
                    check (editSession->getNumAudioTracks() == 2 && editSession->getMidiClips().size() == 2
                             && document->getCommandBus().getUndoDescription().rfind ("Import MIDI", 0) == 0,
                           "drop a .mid file: new instrument track, one undo step");
                    check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 1,
                           "undo the MIDI drop");
                    controller->openMidiClip (clip);
                }

                if (auto shot = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_SCREENSHOT", {}); shot.isNotEmpty()
                     && commands.invokeDirectly (AppController::showArrange, false))
                {
                    const juce::File target (shot);
                    const auto arrangeImage = arrange.createComponentSnapshot (arrange.getLocalBounds());
                    juce::FileOutputStream out (target.getSiblingFile (target.getFileNameWithoutExtension() + "-midi.png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        juce::PNGImageFormat().writeImageToStream (arrangeImage, out);
                    }
                }

                check (document->getCommandBus().getNumUndoSteps() == steps + 8, "each MIDI edit is one undo step");
                for (int i = 0; i < 8; ++i)
                    check (commands.invokeDirectly (AppController::undo, false), "undo MIDI edit");
                check (editSession->getNumAudioTracks() == 0 && pianoRoll.getContent().clipId == 0, "undo back to an empty project");
                check (commands.invokeDirectly (AppController::showArrange, false), "back to Arrange");
            }

            // M4a: mixer strips; a fader or knob drag is one undo step.
            {
                auto& mix = view.getWorkspaces().getMixView();
                check (controller->importAudioFile (wav).wasOk(), "import for the mixer");
                check (commands.invokeDirectly (AppController::showMix, false) && mix.getContent().strips.size() == 1, "mixer strip per track");
                const auto track = mix.getContent().strips.at (0).trackId;
                const auto steps = document->getCommandBus().getNumUndoSteps();

                // Real mouse drags on the fader and the pan knob.
                auto dragSlider = [] (juce::Slider& slider, juce::Point<float> delta)
                {
                    auto source = juce::Desktop::getInstance().getMainMouseSource();
                    const auto now = juce::Time::getCurrentTime();
                    const auto from = slider.getLocalBounds().getCentre().toFloat();
                    auto event = [&] (juce::Point<float> p, bool dragged)
                    {
                        return juce::MouseEvent (source, p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                                 juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                                                 juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                                                 juce::MouseInputSource::defaultTiltY, &slider, &slider, now, from, now, 1, dragged);
                    };
                    slider.mouseDown (event (from, false));
                    for (int i = 1; i <= 6; ++i)
                        slider.mouseDrag (event (from + delta * ((float) i / 6.0f), true));
                    slider.mouseUp (event (from + delta, true));
                };
                if (auto* fader = mix.getFader (track))
                    dragSlider (*fader, { 0.0f, 60.0f });   // down: quieter
                const auto draggedDb = editSession->getAudioTracks()[0].volumeDb;
                check (document->getCommandBus().getNumUndoSteps() == steps + 1 && draggedDb < -1.0f
                         && std::abs (mix.getContent().strips[0].volumeDb - draggedDb) < 0.05f
                         && document->getCommandBus().getUndoDescription() == "Set Track Volume", "drag the fader down: one undo step");
                check (commands.invokeDirectly (AppController::undo, false)
                         && std::abs (editSession->getAudioTracks()[0].volumeDb) < 0.05f, "undo the fader drag");
                check (commands.invokeDirectly (AppController::redo, false)
                         && std::abs (editSession->getAudioTracks()[0].volumeDb - draggedDb) < 0.05f, "redo the fader drag");
                if (auto* knob = mix.getPanKnob (track))
                    dragSlider (*knob, { 0.0f, 80.0f });    // down: towards the left
                check (editSession->getAudioTracks()[0].pan < -0.1f && document->getCommandBus().getNumUndoSteps() == steps + 2
                         && document->getCommandBus().getUndoDescription() == "Set Track Pan", "drag the pan knob: one undo step");
                mix.onSetMute (track, true);
                check (mix.getContent().strips[0].muted, "mute from the mixer");

                // M4b: effects on the strip, settings in the panel, every change undoable.
                mix.onAddEffect (track, 0);   // EQ, as the "+ FX" menu reports it
                mix.onAddEffect (track, 2);   // Reverb
                const auto& fx = mix.getContent().strips[0].effects;
                check (fx.size() == 2 && fx[0].name == "EQ" && fx[1].name == "Reverb", "add EQ and Reverb from + FX");
                const auto reverbId = fx.at (1).effectId;
                check (mix.getSelectedEffect() == std::make_pair (track, reverbId) && mix.getEffectKnob ("room size") != nullptr,
                       "a new effect opens its settings");
                if (auto* knob = mix.getEffectKnob ("room size"))
                {
                    auto source = juce::Desktop::getInstance().getMainMouseSource();
                    const auto now = juce::Time::getCurrentTime();
                    const auto from = knob->getLocalBounds().getCentre().toFloat();
                    auto event = [&] (juce::Point<float> p, bool dragged)
                    {
                        return juce::MouseEvent (source, p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                                 juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                                                 juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                                                 juce::MouseInputSource::defaultTiltY, knob, knob, now, from, now, 1, dragged);
                    };
                    const auto before = editSession->getTrackEffects (track).at (1).parameters;
                    const auto stepsBefore = document->getCommandBus().getNumUndoSteps();
                    knob->mouseDown (event (from, false));
                    for (int i = 1; i <= 6; ++i)
                        knob->mouseDrag (event (from + juce::Point<float> (0.0f, -10.0f * (float) i), true));
                    knob->mouseUp (event (from + juce::Point<float> (0.0f, -60.0f), true));
                    float room = -1.0f;
                    const auto after = editSession->getTrackEffects (track);
                    for (const auto& p : after.at (1).parameters)
                        if (p.id == "room size")
                            room = p.value;
                    float roomBefore = -1.0f;
                    for (const auto& p : before)
                        if (p.id == "room size")
                            roomBefore = p.value;
                    check (room > roomBefore + 0.05f && document->getCommandBus().getNumUndoSteps() == stepsBefore + 1
                             && document->getCommandBus().getUndoDescription() == "Change Effect Setting",
                           "turn the Room Size knob: one undo step");
                }
                mix.onSetEffectEnabled (track, reverbId, false);
                check (! editSession->getTrackEffects (track).at (1).enabled && ! mix.getContent().strips[0].effects[1].enabled,
                       "bypass the reverb");
                mix.onRemoveEffect (track, reverbId);
                check (mix.getContent().strips[0].effects.size() == 1 && mix.getSelectedEffect().second == 0, "remove the reverb");
                check (commands.invokeDirectly (AppController::undo, false) && mix.getContent().strips[0].effects.size() == 2
                         && mix.getContent().strips[0].effects[1].effectId == reverbId, "undo brings the reverb back");
                mix.selectEffect (track, reverbId);

                view.getWorkspaces().finishSliding();
                const auto image = mix.createComponentSnapshot (mix.getLocalBounds());
                saveShot ("-mixer-panel");
                check (image.isValid() && mix.getWidth() > 300, "mixer painted");
                if (auto shot = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_SCREENSHOT", {}); shot.isNotEmpty())
                {
                    const juce::File target (shot);
                    juce::FileOutputStream out (target.getSiblingFile (target.getFileNameWithoutExtension() + "-mix.png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        juce::PNGImageFormat().writeImageToStream (image, out);
                    }
                }

                for (int i = 0; i < 8; ++i)
                    check (commands.invokeDirectly (AppController::undo, false), "undo mixer change");
                check (editSession->getNumAudioTracks() == 0 && ! document->hasUnsavedChanges(), "mixer changes undone");
                check (commands.invokeDirectly (AppController::showArrange, false), "back to Arrange after Mix");
            }

            // M4c: the automation editor below Arrange; every mouse gesture is one undo step.
            // The gestures are synthetic mouse events sent straight to the curve
            // component (no OS input, no hit-testing by JUCE's event dispatch).
            {
                auto& arrange = view.getWorkspaces().getArrangeView();
                check (controller->importAudioFile (wav).wasOk(), "import for automation");
                const auto track = arrange.getContent().tracks.at (0).trackId;
                const auto steps = document->getCommandBus().getNumUndoSteps();
                check (arrange.onShowAutomation != nullptr, "automation button wired");
                arrange.onShowAutomation (track);
                auto& lane = arrange.getAutomationLane();
                auto& curve = lane.getCurveComponent();
                check (lane.isVisible() && lane.getContent().trackId == track && lane.getContent().parameterKey == "0:volume"
                         && lane.getContent().parameters.size() >= 2 && curve.getWidth() > 50 && curve.getHeight() > 20,
                       "A opens the volume automation of the track");

                auto source = juce::Desktop::getInstance().getMainMouseSource();
                auto click = [&] (juce::Point<float> p, juce::ModifierKeys mods, int clicks, juce::Point<float> to, int dragSteps)
                {
                    const auto now = juce::Time::getCurrentTime();
                    auto event = [&] (juce::Point<float> at, bool dragged)
                    {
                        return juce::MouseEvent (source, at, mods, juce::MouseInputSource::defaultPressure,
                                                 juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation,
                                                 juce::MouseInputSource::defaultTiltX, juce::MouseInputSource::defaultTiltY,
                                                 &curve, &curve, now, p, now, clicks, dragged);
                    };
                    curve.mouseDown (event (p, false));
                    for (int i = 1; i <= dragSteps; ++i)
                        curve.mouseDrag (event (p + (to - p) * ((float) i / (float) dragSteps), true));
                    curve.mouseUp (event (dragSteps > 0 ? to : p, dragSteps > 0));
                };
                const juce::ModifierKeys left (juce::ModifierKeys::leftButtonModifier);
                const auto volume = [&] { return editSession->getAutomation (track, 0, "volume"); };

                // Two clicks add two points.
                const auto y = lane.valueToY (-12.0f);
                const juce::Point<float> first (40.0f, y), second (120.0f, lane.valueToY (0.0f));
                click (first, left, 1, first, 0);
                click (second, left, 1, second, 0);
                check (volume().size() == 2 && std::abs (volume()[0].value + 12.0f) < 1.0f && volume()[0].seconds < volume()[1].seconds
                         && lane.getContent().points.size() == 2 && document->getCommandBus().getNumUndoSteps() == steps + 2
                         && document->getCommandBus().getUndoDescription() == "Add Automation Point",
                       "click twice: two volume points, two undo steps");

                // Drag the first point down: quieter, still before the second point.
                const auto beforeDrag = volume();
                click (first, left, 1, first + juce::Point<float> (10.0f, 20.0f), 5);
                check (volume().size() == 2 && volume()[0].value < beforeDrag[0].value - 0.5f && volume()[0].seconds > beforeDrag[0].seconds
                         && document->getCommandBus().getNumUndoSteps() == steps + 3
                         && document->getCommandBus().getUndoDescription() == "Move Automation Point",
                       "drag a point: one undo step");

                // Dragging a point far past its neighbour: it stops at the neighbour (order kept).
                const auto firstNow = juce::Point<float> (lane.timeToXForTest (volume()[0].seconds), lane.valueToY (volume()[0].value));
                click (firstNow, left, 1, juce::Point<float> ((float) curve.getWidth() - 5.0f, firstNow.y), 8);
                check (volume().size() == 2 && volume()[0].seconds <= volume()[1].seconds + 1.0e-6
                         && document->getCommandBus().getNumUndoSteps() == steps + 4,
                       "a dragged point does not pass its neighbour");

                // Double-click the second point: deleted.
                click (second, left, 2, second, 0);
                check (volume().size() == 1 && document->getCommandBus().getUndoDescription() == "Delete Automation Point",
                       "double-click deletes a point");
                check (commands.invokeDirectly (AppController::undo, false) && volume().size() == 2 && lane.getContent().points.size() == 2,
                       "undo brings the point back");
                check (commands.invokeDirectly (AppController::redo, false) && volume().size() == 1, "redo deletes it again");

                // Another parameter of the same track: its own, empty curve.
                lane.onChooseParameter ("0:pan");
                check (lane.getContent().parameterKey == "0:pan" && lane.getContent().points.empty(), "switch to pan automation");
                lane.onChooseParameter ("0:volume");
                check (lane.getContent().points.size() == 1, "volume curve kept");

                const auto image = arrange.createComponentSnapshot (arrange.getLocalBounds());
                check (image.isValid(), "automation painted");
                if (auto shot = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_SCREENSHOT", {}); shot.isNotEmpty())
                {
                    const juce::File target (shot);
                    juce::FileOutputStream out (target.getSiblingFile (target.getFileNameWithoutExtension() + "-automation.png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        juce::PNGImageFormat().writeImageToStream (image, out);
                    }
                }

                lane.onClose();
                check (! lane.isVisible(), "close the automation editor");
                for (int i = 0; i < 6; ++i)
                    check (commands.invokeDirectly (AppController::undo, false), "undo automation change");
                check (editSession->getNumAudioTracks() == 0 && ! document->hasUnsavedChanges(), "automation changes undone");
            }

            // M4d: VST3 plug-ins. Only when a folder with a plug-in to scan is given
            // (CI and the cloud check pass the folder of the tests' "AURORA Test Gain").
            if (const auto vst3Folder = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_VST3_FOLDER", {}); vst3Folder.isNotEmpty())
            {
                auto& mix = view.getWorkspaces().getMixView();
                const auto scan = controller->scanPluginsNow ({ juce::File (vst3Folder) });
                check (scan.numPlugins >= 1 && scan.failedFiles.empty(), "scan finds the test plug-in (in a separate process)");
                check (controller->importAudioFile (wav).wasOk(), "import for the plug-in");
                check (commands.invokeDirectly (AppController::showMix, false) && mix.getContent().strips.size() == 1, "mixer for the plug-in");
                const auto track = mix.getContent().strips.at (0).trackId;
                const auto steps = document->getCommandBus().getNumUndoSteps();

                juce::String pluginId;
                for (const auto& p : mix.getContent().plugins)
                    if (p.name == "AURORA Test Gain")
                        pluginId = p.id;
                check (pluginId.isNotEmpty(), "+ FX lists the scanned plug-in");
                mix.onAddPlugin (track, pluginId);
                const auto& fx = mix.getContent().strips.at (0).effects;
                check (fx.size() == 1 && fx[0].isPlugin && fx[0].available && fx[0].name == "AURORA Test Gain"
                         && document->getCommandBus().getNumUndoSteps() == steps + 1
                         && document->getCommandBus().getUndoDescription() == "Add AURORA Test Gain",
                       "add the plug-in from + FX: one undo step");
                const auto fxId = fx.empty() ? 0 : fx[0].effectId;
                check (mix.getSelectedEffect() == std::make_pair (track, fxId), "the new plug-in opens its settings");

                // Its Gain as a knob: a mouse drag is one undo step and changes the plug-in.
                juce::String gainId;
                if (! fx.empty())
                    for (const auto& p : fx[0].parameters)
                        if (p.name.equalsIgnoreCase ("Gain"))
                            gainId = p.id;
                auto* knob = mix.getEffectKnob (gainId);
                check (gainId.isNotEmpty() && knob != nullptr, "the plug-in's Gain knob is shown");
                if (knob != nullptr)
                {
                    auto source = juce::Desktop::getInstance().getMainMouseSource();
                    const auto now = juce::Time::getCurrentTime();
                    const auto from = knob->getLocalBounds().getCentre().toFloat();
                    auto event = [&] (juce::Point<float> p, bool dragged)
                    {
                        return juce::MouseEvent (source, p, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                                 juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                                                 juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                                                 juce::MouseInputSource::defaultTiltY, knob, knob, now, from, now, 1, dragged);
                    };
                    const auto before = (float) knob->getValue();
                    const auto peakBefore = editSession->measureOutputPeak (0.1, 0.6);
                    knob->mouseDown (event (from, false));
                    for (int i = 1; i <= 6; ++i)
                        knob->mouseDrag (event (from + juce::Point<float> (0.0f, 10.0f * (float) i), true));
                    knob->mouseUp (event (from + juce::Point<float> (0.0f, 60.0f), true));
                    auto gainNow = [&]
                    {
                        for (const auto& p : editSession->getTrackEffects (track).at (0).parameters)
                            if (p.id == gainId.toStdString())
                                return p.value;
                        return -1.0f;
                    };
                    const auto afterDrag = gainNow();
                    // A VST3 takes a new value when it next processes audio: the rendered
                    // sound is what counts (a CI machine has no sound card to run the device).
                    const auto peakAfter = editSession->measureOutputPeak (0.1, 0.6);
                    const auto afterRender = gainNow();
                    check (afterDrag < before - 0.05f && afterRender < before - 0.05f && peakAfter < peakBefore * 0.9f,
                           "turn the plug-in's Gain down with the mouse (knob " + juce::String (before) + " -> "
                             + juce::String (knob->getValue()) + ", plug-in after drag " + juce::String (afterDrag)
                             + ", after render " + juce::String (afterRender) + ", peak " + juce::String (peakBefore)
                             + " -> " + juce::String (peakAfter) + ")");
                    check (document->getCommandBus().getNumUndoSteps() == steps + 2
                             && document->getCommandBus().getUndoDescription() == "Change Effect Setting",
                           "the Gain drag is one undo step (steps " + juce::String ((int) document->getCommandBus().getNumUndoSteps())
                             + ", expected " + juce::String ((int) steps + 2) + ", last \""
                             + juce::String (document->getCommandBus().getUndoDescription()) + "\")");
                }

                // Its own window opens, and closes when the plug-in is removed.
                check (controller->openPluginWindow (track, fxId).wasOk() && editSession->isEffectWindowShowing (track, fxId),
                       "open the plug-in window");
                mix.onRemoveEffect (track, fxId);
                check (mix.getContent().strips.at (0).effects.empty() && ! editSession->isEffectWindowShowing (track, fxId),
                       "remove the plug-in: its window closes");
                check (commands.invokeDirectly (AppController::undo, false) && mix.getContent().strips.at (0).effects.size() == 1
                         && mix.getContent().strips.at (0).effects[0].effectId == fxId, "undo brings the plug-in back");
                mix.selectEffect (track, fxId);

                view.getWorkspaces().finishSliding();
                const auto image = mix.createComponentSnapshot (mix.getLocalBounds());
                check (image.isValid(), "plug-in panel painted");
                if (auto shot = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_SCREENSHOT", {}); shot.isNotEmpty())
                {
                    const juce::File target (shot);
                    juce::FileOutputStream out (target.getSiblingFile (target.getFileNameWithoutExtension() + "-plugin.png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        juce::PNGImageFormat().writeImageToStream (image, out);
                    }
                }

                for (int i = 0; i < 3; ++i)
                    check (commands.invokeDirectly (AppController::undo, false), "undo plug-in change");
                check (editSession->getNumAudioTracks() == 0 && ! document->hasUnsavedChanges(), "plug-in changes undone");
                check (commands.invokeDirectly (AppController::showArrange, false), "back to Arrange after the plug-in");
            }

            // M4e: a bus from Mix's "+ Bus"; a track sent to it with its strip's output menu.
            {
                auto& mix = view.getWorkspaces().getMixView();
                check (controller->importAudioFile (wav).wasOk(), "import for the bus");
                const auto steps = document->getCommandBus().getNumUndoSteps();
                check (commands.invokeDirectly (AppController::showMix, false) && mix.getAddBusButton().isShowing(), "+ Bus shown in Mix");
                if (auto& addBus = mix.getAddBusButton(); addBus.onClick)
                    addBus.onClick();   // what a click runs (triggerClick would be asynchronous)
                check (mix.getContent().strips.size() == 2
                         && mix.getContent().strips[1].bus && mix.getContent().strips[1].name == "Bus 1"
                         && document->getCommandBus().getNumUndoSteps() == steps + 1, "+ Bus adds a bus strip");
                const auto track = mix.getContent().strips.at (0).trackId;
                const auto busId = mix.getContent().strips.at (1).trackId;

                auto* box = mix.getOutputBox (track);
                check (box != nullptr && box->getNumItems() == 2 && box->getItemText (1) == "Bus 1" && box->getSelectedId() == 1,
                       "the track's output menu offers Master and the bus");
                if (box != nullptr)
                    box->setSelectedId (2, juce::sendNotificationSync);
                check (editSession->getTrackOutput (track) == busId && mix.getContent().strips[0].output == busId
                         && document->getCommandBus().getNumUndoSteps() == steps + 2
                         && document->getCommandBus().getUndoDescription() == "Set Track Output",
                       "choose the bus: one undo step");
                auto* busBox = mix.getOutputBox (busId);
                check (busBox != nullptr && busBox->getNumItems() == 1, "a bus cannot be sent into itself");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getTrackOutput (track) == 0
                         && mix.getOutputBox (track)->getSelectedId() == 1, "undo: back to the master");
                check (commands.invokeDirectly (AppController::redo, false) && editSession->getTrackOutput (track) == busId
                         && mix.getOutputBox (track)->getSelectedId() == 2, "redo: into the bus again");

                view.getWorkspaces().finishSliding();
                const auto image = mix.createComponentSnapshot (mix.getLocalBounds());
                check (image.isValid(), "bus painted");
                if (auto shot = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_SCREENSHOT", {}); shot.isNotEmpty())
                {
                    const juce::File target (shot);
                    juce::FileOutputStream out (target.getSiblingFile (target.getFileNameWithoutExtension() + "-bus.png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        juce::PNGImageFormat().writeImageToStream (image, out);
                    }
                }

                for (int i = 0; i < 3; ++i)
                    check (commands.invokeDirectly (AppController::undo, false), "undo bus change");
                check (editSession->getNumAudioTracks() == 0 && ! document->hasUnsavedChanges(), "bus changes undone");
                check (commands.invokeDirectly (AppController::showArrange, false), "back to Arrange after the bus");
            }

            {
                // M5b: analyse a clip's tempo and key in the background, use the tempo, see it go stale after a trim.
                const auto beat = writeSmokeTestBeatWav();
                check (controller->importAudioFile (beat).wasOk() && editSession->getAudioClips().size() == 1, "import the beat");
                const auto clipId = editSession->getAudioClips()[0].clipId;
                auto& arrange = view.getWorkspaces().getArrangeView();
                auto& panel = view.getWorkspaces().getAIStudio().getAnalysisPanel();
                arrange.setSelectedClipId (clipId);

                const auto steps = document->getCommandBus().getNumUndoSteps();
                check (commands.invokeDirectly (AppController::analyseClipsCommand, false)
                         && view.getWorkspaces().getCurrentWorkspace() == Workspace::aiStudio
                         && controller->getClipAnalysis (clipId).state == analysis::ClipAnalysisState::analysing,
                       "Edit > Analyse Tempo & Key: AI Studio shows the clip analysing");
                check (panel.getContent().rows.size() == 1 && describeTempo (panel.getContent().rows[0].analysis) == "Analysing...",
                       "the panel shows Analysing...");

                for (int waited = 0; controller->isAnalysing() && waited < 30000; waited += 20)
                {
                    juce::Thread::sleep (20);
                    controller->deliverAnalysisResults();
                }

                const auto result = controller->getClipAnalysis (clipId);
                check (result.state == analysis::ClipAnalysisState::done && result.tempo.status == analysis::AnalysisStatus::ok
                         && std::abs (result.tempo.bpm - 120.0) < 1.0, "the analysis finds 120 BPM");
                check (result.key.status == analysis::AnalysisStatus::ok && result.key.name() == "A minor",
                       "the analysis finds A minor");
                check (panel.getContent().rows.size() == 1 && describeTempo (panel.getContent().rows[0].analysis) == "120.0 BPM",
                       "the panel shows 120.0 BPM");
                check (document->getCommandBus().getNumUndoSteps() == steps, "analysing changes nothing in the project");

                const auto choices = AnalysisPanel::tempoChoices (result);
                check (choices.size() == 3 && choices[0] == 120.0 && choices[1] == 240.0 && choices[2] == 60.0,
                       "Use Tempo offers the tempo, its double and its half");
                check (controller->useAnalysedTempo (120.0).wasOk() && document->getCommandBus().getNumUndoSteps() == steps,
                       "using the tempo that is already set adds no undo step");
                check (controller->useAnalysedTempo (60.0).wasOk() && document->getSettings().tempoBpm == 60.0
                         && document->getCommandBus().getNumUndoSteps() == steps + 1
                         && panel.getContent().projectTempoBpm == 60.0, "Use Tempo (half): one undo step");
                check (commands.invokeDirectly (AppController::undo, false) && document->getSettings().tempoBpm == 120.0,
                       "undo the tempo");

                const auto clip = editSession->getAudioClips()[0];
                arrange.onTrimClip (clipId, clip.startSeconds, clip.lengthSeconds / 2.0);
                check (controller->getClipAnalysis (clipId).state == analysis::ClipAnalysisState::notAnalysed
                         && describeTempo (panel.getContent().rows[0].analysis) == "-", "a trimmed clip needs a new analysis");
                check (commands.invokeDirectly (AppController::undo, false)
                         && controller->getClipAnalysis (clipId).state == analysis::ClipAnalysisState::done,
                       "undo the trim: the result is valid again");
                check (controller->analyseAllClips() == 0, "Analyse All skips clips already analysed");

                {
                    auto& strip = view.getWorkspaces().getAIStudio().getDrummerStrip();
                    controller->setDrummerEnabled (true);
                    check (controller->isDrummerEnabled(), "The drummer can be switched on");
                    check (! controller->setDrummerSource (true) && strip.getStatusText().isNotEmpty(),
                           "Without an external brain the drummer stays with the fake one");
                    controller->setDrummerEnabled (false);
                    check (! controller->isDrummerEnabled(), "The drummer can be switched off");
                }

                const auto image = view.getWorkspaces().getAIStudio().createComponentSnapshot (view.getWorkspaces().getAIStudio().getLocalBounds());
                check (image.isValid(), "AI Studio painted");
                if (auto shot = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_SCREENSHOT", {}); shot.isNotEmpty())
                {
                    const juce::File target (shot);
                    juce::FileOutputStream out (target.getSiblingFile (target.getFileNameWithoutExtension() + "-analysis.png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        juce::PNGImageFormat().writeImageToStream (image, out);
                    }
                }

                check (commands.invokeDirectly (AppController::undo, false) && editSession->getAudioClips().empty(), "undo the import");

                // An analysis still running when the project is replaced never lands in the new project.
                check (controller->importAudioFile (beat).wasOk() && controller->analyseAllClips() == 1, "analyse again");
                controller->startNewProject();
                for (int waited = 0; controller->isAnalysing() && waited < 30000; waited += 20)
                {
                    juce::Thread::sleep (20);
                    controller->deliverAnalysisResults();
                }
                check (! controller->isAnalysing() && panel.getContent().rows.empty(), "New drops the running analysis");
                check (commands.invokeDirectly (AppController::showArrange, false), "back to Arrange after the analysis");
            }

            // M6b: AI assistant. Preview changes nothing, Apply is one undo step,
            // "Undo AI change" takes it back, a change by hand drops a stale preview.
            {
                auto& panel = view.getWorkspaces().getAssistantPanel();
                const auto steps = document->getCommandBus().getNumUndoSteps();

                check (commands.invokeDirectly (AppController::showAIStudio, false)
                         && view.getWorkspaces().getCurrentWorkspace() == Workspace::aiStudio, "AI Studio shown");

                check (controller->previewAiRequest (juce::String::fromUTF8 ("怎么录音？")).wasOk()
                         && panel.getMessage().contains (juce::String::fromUTF8 ("回答")) && ! panel.hasPreview()
                         && editSession->getNumAudioTracks() == 0, "assistant answers a help question without changing the project");
                for (const char* talk : { "你好", "谢谢", "你是谁？", "你会什么？", "今天天气真好", "我好难过", "我不想活了" })
                {
                    const auto said = juce::String::fromUTF8 (talk);
                    check (controller->previewAiRequest (said).wasOk() && ! panel.isThinking() && ! panel.hasPreview()
                             && panel.getLastAnswer().contains (juce::String::fromUTF8 ("固定回复")) && editSession->getNumAudioTracks() == 0,
                           "everyday talk gets an answer: " + said);
                }
                check (panel.getLastAnswer().contains ("1925"), "a user in distress is told where to find help");
                // Looking up: only when asked, and nothing listens at this address (nothing leaves this machine).
                {
                    notebook::Notebook book;
                    for (const char* asked : { "富士山有多高", "Who designed the Bassman", "滷肉飯怎麼做" })
                        (void) book.add ({ 0, juce::String::fromUTF8 (asked).toStdString(), juce::String::fromUTF8 ("查到的内容，有好几句那么长，看看会不会换行、会不会挤在一起。").toStdString(), "2026-12-28", "GPT", { { "x", "https://www.example.org/a" } } });
                    NotebookView notes (book, true, { [&book] (int id) { (void) book.remove (id); }, [&book] { book.clear(); }, {} });
                    notes.setVisible (true);
                    notes.getList().updateContent();
                    notes.getClearButton().onClick();
                    check (book.all().size() == 3, "one press does not empty the notebook");
                    notes.getClearButton().onClick();
                    check (book.all().empty() && ! notes.getClearButton().isVisible(), "the second one does");
                }
                controller->webLookupSite = "http://127.0.0.1:9";
                check (controller->previewAiRequest (juce::String::fromUTF8 ("月亮有多远？")).wasOk() && ! panel.isThinking() && panel.suggestsLookup(),
                       "an unknown question offers to look it up and waits");
                panel.triggerSuggestedCommand();
                check (panel.isThinking() && ! panel.hasPreview() && ! panel.hasSuggestedCommand(), "the press starts the look-up");
                controller->cancelAiChange();
                check (! panel.isThinking(), "Cancel stops the look-up");
                controller->setWebLookupAllowed (false);
                check (controller->previewAiRequest (juce::String::fromUTF8 ("上网查蓝调")).wasOk() && ! panel.isThinking() && panel.getLastAnswer().contains (juce::String::fromUTF8 ("关着")),
                       "switched off, nothing goes online");
                check (controller->previewAiRequest (juce::String::fromUTF8 ("月亮有多远？")).wasOk() && ! panel.hasSuggestedCommand(), "switched off, nothing is offered");
                controller->setWebLookupAllowed (true);
                check (controller->addTrack().wasOk() && editSession->getNumAudioTracks() == 1, "prepare a track for the help action");
                {
                    // Aurora writes a part, checks it herself, and one undo takes it away.
                    const auto tracksBefore = editSession->getNumAudioTracks();
                    check (controller->previewAiRequest (juce::String::fromUTF8 ("写四小节 C G Am F 的和弦加鼓")).wasOk() && panel.hasPreview()
                             && editSession->getNumAudioTracks() == tracksBefore, "her own part is shown first and changes nothing");
                    check (controller->applyAiChange().wasOk() && editSession->getNumAudioTracks() == tracksBefore + 2
                             && panel.getLastAnswer().contains (juce::String::fromUTF8 ("检查过")), "the part is written, checked and reported");
                    check (controller->undoAiChange().wasOk() && editSession->getNumAudioTracks() == tracksBefore, "one undo takes the whole part away");

                    // While music plays she writes, does not stop it, and says what she could not check.
                    check (controller->previewAiRequest (juce::String::fromUTF8 ("写四小节 C G Am F 的和弦")).wasOk() && controller->applyAiChange().wasOk(), "something to play");
                    check (commands.invokeDirectly (AppController::playStop, false) && editSession->isPlaying(), "play it");
                    check (controller->previewAiRequest (juce::String::fromUTF8 ("来一段舞曲的鼓")).wasOk() && controller->applyAiChange().wasOk()
                             && editSession->isPlaying() && panel.getLastAnswer().contains (juce::String::fromUTF8 ("正在播放")), "writing does not stop the music");
                    check (commands.invokeDirectly (AppController::playStop, false) && ! editSession->isPlaying(), "stop");
                    check (controller->applyAiChange().failed() && editSession->getNumAudioTracks() == tracksBefore + 2, "a second press writes nothing twice");
                    for (int i = 0; i < 2; ++i)
                        check (commands.invokeDirectly (AppController::undo, false), "undo the parts");
                    check (editSession->getNumAudioTracks() == tracksBefore, "as it was");
                }
                check (controller->previewAiRequest (juce::String::fromUTF8 ("怎么混音？")).wasOk(), "help answer offers an optional command");
                panel.triggerSuggestedCommand();
                check (panel.hasPreview() && editSession->getNumAudioTracks() == 1, "help answer command opens a preview only");
                controller->cancelAiChange();
                check (! panel.hasPreview() && editSession->getNumAudioTracks() == 1, "cancelled help action leaves project unchanged");
                for (const char* talk : { "我昨天删了第一轨", "刪掉第一軌會怎樣？", "不要删第一轨" })
                    check (controller->previewAiRequest (juce::String::fromUTF8 (talk)).wasOk() && ! panel.hasPreview() && ! panel.isThinking(),
                           "talking about deleting prepares nothing: " + juce::String::fromUTF8 (talk));
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 0, "remove the smoke test track");
                panel.setRequestText (juce::String::fromUTF8 ("加两条乐器轨，然后把第二轨静音"));
                check (controller->previewAiRequest (panel.getRequestText()).wasOk() && panel.hasPreview()
                         && panel.getPreview().steps.size() == 3 && panel.getPreview().steps[2].checkedWhenRun
                         && editSession->getNumAudioTracks() == 0, "AI preview changes nothing");

                check (controller->applyAiChange().wasOk() && editSession->getNumAudioTracks() == 2
                         && editSession->getAudioTracks()[1].muted && editSession->getAudioTracks()[1].instrument
                         && ! panel.hasPreview(), "AI apply");
                check (document->getCommandBus().getNumUndoSteps() == steps + 1, "AI change is one undo step");
                check (controller->undoAiChange().wasOk() && editSession->getNumAudioTracks() == 0, "Undo AI change");

                {
                    // The talking brain (no program here: its answers are given by hand).
                    const auto hear = [&] (const char* answer, const char* words) { return controller->hearBrain (answer, juce::String::fromUTF8 (words)); };
                    const auto before = document->getCommandBus().getNumUndoSteps();
                    const auto record = juce::File::createTempFile (".jsonl");
                    controller->keepOperations (record);
                    check (controller->addTrack().wasOk() && hear (R"({"action":"chat","reply":"辛苦了"})", "今天好累").wasOk() && ! panel.hasPreview()
                             && panel.getLastAnswer() == juce::String::fromUTF8 ("辛苦了"), "the brain talks");
                    check (hear (R"({"action":"set_track_volume","params":{"track":1,"db":-8}})", "第一軌 -8").wasOk() && panel.hasPreview()
                             && editSession->getAudioTracks()[0].volumeDb > -0.1f, "the brain's change is only shown");
                    check (controller->previewAiRequest (juce::String::fromUTF8 ("算了")).wasOk() && ! panel.hasPreview()
                             && document->getCommandBus().getNumUndoSteps() == before + 1, "'never mind' leaves it and undoes nothing");
                    check (hear (R"({"action":"set_track_volume","params":{"track":1,"db":-8}})", "第一軌 -8").wasOk() && controller->applyAiChange().wasOk()
                             && editSession->getAudioTracks()[0].volumeDb < -7.9f, "Apply does the brain's change");
                    for (const char* bad : { "", "[]", R"({"action":"format_disk"})", R"({"action":"set_tempo","params":{"bpm":100000}})", R"({"action":"delete_track","params":{"track":1}})" })
                    {
                        (void) hear (bad, "弄一下第一軌");
                        check (! panel.hasPreview() && ! panel.isThinking() && panel.getLastAnswer().isNotEmpty() && editSession->getNumAudioTracks() == 1,
                               "an answer that makes no sense does nothing: " + juce::String (bad));
                    }
                    check (controller->previewAiRequest (juce::String::fromUTF8 ("復原")).wasOk() && editSession->getAudioTracks()[0].volumeDb > -0.1f, "undo by word");
                    check (controller->previewAiRequest (juce::String::fromUTF8 ("重做")).wasOk() && editSession->getAudioTracks()[0].volumeDb < -7.9f, "redo by word");
                    for (int i = 0; i < 2; ++i)
                        (void) controller->previewAiRequest ("undo");
                    check (document->getCommandBus().getNumUndoSteps() == before && editSession->getNumAudioTracks() == 0, "as it was before the talk");
                    juce::StringArray lines;
                    lines.addLines (record.loadFileAsString().trim());
                    int done = 0, failed = 0, back = 0, talk = 0;
                    for (const auto& l : lines)
                    {
                        const auto j = juce::JSON::parse (l);
                        const auto kind = j["log_type"].toString();
                        const bool ok = j["success"];
                        done += kind == "command" && ok;
                        failed += (kind == "command" || kind == "error") && ! ok;
                        back += (kind == "undo" || kind == "redo") && ok;
                        talk += kind == "chat";
                    }
                    check (done == 1 && failed == 6 && back == 3 && talk == 1, "everything is written down, also what failed: "
                               + juce::String (done) + " " + juce::String (failed) + " " + juce::String (back) + " " + juce::String (talk));
                    controller->keepOperations ({});
                    if (done != 1 || failed != 6) juce::Logger::writeToLog (record.loadFileAsString());
                    (void) record.deleteFile();
                }

                check (controller->previewAiRequest ("write me a song").failed() && ! panel.hasPreview()
                         && panel.getMessage().isNotEmpty(), "AI refuses what it does not understand");

                check (controller->previewAiRequest ("add a track").wasOk() && panel.hasPreview(), "AI preview again");
                check (controller->addTrack().wasOk() && ! panel.hasPreview(), "a change by hand drops the stale preview");
                check (controller->applyAiChange().failed() && editSession->getNumAudioTracks() == 1, "stale preview cannot be applied");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 0, "undo the hand-made track");

                // A preview goes stale after Redo/Undo and after New: Apply is refused.
                check (controller->previewAiRequest ("add a track").wasOk() && panel.hasPreview(), "AI preview before redo");
                check (commands.invokeDirectly (AppController::redo, false) && ! panel.hasPreview()
                         && controller->applyAiChange().failed() && editSession->getNumAudioTracks() == 1, "redo makes the preview stale");
                check (controller->previewAiRequest ("add a track").wasOk() && panel.hasPreview(), "AI preview before undo");
                check (commands.invokeDirectly (AppController::undo, false) && ! panel.hasPreview()
                         && controller->applyAiChange().failed() && editSession->getNumAudioTracks() == 0, "undo makes the preview stale");
                check (controller->previewAiRequest ("add a track").wasOk() && panel.hasPreview(), "AI preview before New");
                controller->startNewProject();
                check (! panel.hasPreview() && controller->applyAiChange().failed() && editSession->getNumAudioTracks() == 0,
                       "New makes the preview stale");

                // M6e: cloud model. What the rules don't know goes to the cloud (here an
                // address where nothing listens: nothing leaves this machine); Cancel stops
                // it; the monthly limit is kept. The user's settings file is not touched.
                controller->cloudUrl = "http://127.0.0.1:9/v1/messages";
                controller->setCloudSettings (true, "smoke-test-key", 1);
                check (panel.isCloudEnabled() && panel.getCloudStatus().contains ("0 of 1"), "cloud model switched on");
                check (controller->previewAiRequest ("write me a song").wasOk() && panel.isThinking()
                         && controller->getCloudUsage().requests == 1, "rules hand an unknown request to the cloud model");
                controller->cancelAiChange();
                check (! panel.isThinking() && ! panel.hasPreview(), "Cancel stops the cloud request");
                check (controller->previewAiRequest ("write me a song").failed() && ! panel.isThinking()
                         && panel.getMessage().contains ("limit") && controller->getCloudUsage().requests == 1,
                       "the monthly cloud limit is kept");
                controller->setCloudSettings (false, {}, 1);
                check (! panel.isCloudEnabled() && controller->previewAiRequest ("write me a song").failed(), "cloud model off");

                // M6c: MCP. A client's change shows up in the panel and waits for Apply;
                // Cancel answers the client with "not applied".
                controller->mcpConnectionFile = getSmokeTestFolder().getChildFile ("mcp.json");
                check (controller->setMcpEnabled (true, false).wasOk() && controller->isMcpEnabled()
                         && controller->mcpConnectionFile.existsAsFile() && panel.isMcpEnabled(), "MCP on writes the connection file");
                check (controller->getMcpClientSetup().contains ("aurora-mcp"), "MCP client setup names aurora-mcp");

                std::vector<agent::Json> mcpReplies;
                auto& mcp = controller->getMcpServer();
                const auto collect = [&mcpReplies] (const agent::Json& r) { mcpReplies.push_back (r); };
                mcp.handle ({ { "jsonrpc", "2.0" }, { "id", 1 }, { "method", "initialize" },
                              { "params", { { "protocolVersion", "2025-06-18" }, { "clientInfo", { { "name", "Smoke Client" } } } } } }, collect);
                mcp.handle ({ { "jsonrpc", "2.0" }, { "id", 2 }, { "method", "tools/call" },
                              { "params", { { "name", "set_tempo" }, { "arguments", { { "bpm", 133 } } } } } }, collect);
                {
                    // The user makes a planet, puts an AI on it and names it; the app that
                    // connected by itself has one too. Connected ones are on the start screen.
                    controller->refreshAgents();
                    auto& studio = view.getWorkspaces().getAIStudio();
                    const auto find = [] (const auto& planets, const juce::String& ai) -> const AgentInfo*
                    {
                        for (const auto& p : planets)
                            if (p->getInfo().ai == ai && ! p->getBounds().isEmpty())
                                return &p->getInfo();
                        return nullptr;
                    };
                    const auto* client = find (studio.getSky().getPlanets(), "app:Smoke Client");
                    check (client != nullptr && client->connected && find (home.getPlanets(), "app:Smoke Client") != nullptr,
                           "a connected AI app is a planet on both pages");

                    view.showAssistantPopup (false);
                    view.getWorkspaces().showWorkspace (Workspace::aiStudio);
                    view.getWorkspaces().finishSliding();   // the mixer is closed
                    studio.getSky().onCreate();
                    check (panel.isVisible() && panel.getShownPlanet().ai.isEmpty(), "a new planet is empty and opens");
                    panel.chooseAi ("app:Smoke Client");
                    panel.enterName (juce::String::fromUTF8 ("小夜"));
                    client = find (home.getPlanets(), "app:Smoke Client");
                    check (client != nullptr && client->name == juce::String::fromUTF8 ("小夜") && home.getPlanets().size() >= 1,
                           "the AI moved to the new planet, and the start screen shows its name");
                    saveShot ("-ai-settings");

                    const char* others[] { "cloud", "apps" };
                    for (const auto* ai : others)
                    {
                        studio.getSky().onCreate();
                        panel.chooseAi (ai);
                        check (panel.getShownPlanet().ai == ai, "an AI is put on a planet");
                        check (find (home.getPlanets(), ai) == nullptr, "an AI that is not connected is not on the start screen");
                    }
                    studio.pickAgent ({});
                    check (! panel.isVisible(), "no planet picked: no settings");
                    saveShot ("-ai");
                    view.showHomeScreen (true);
                    saveShot ("-home-agents");
                    view.showHomeScreen (false);
                    view.showAssistantPopup (true);
                }
                check (mcpReplies.size() == 1 && panel.hasPreview() && panel.getPreview().summary.contains ("Smoke Client")
                         && view.getAssistantPopup().isOfferingChange() && view.getAssistantPopup().isVisible()
                         && ! juce::exactlyEqual (document->getSettings().tempoBpm, 133.0), "MCP change waits in the panel");
                check (controller->applyAiChange().wasOk() && juce::exactlyEqual (document->getSettings().tempoBpm, 133.0)
                         && mcpReplies.size() == 2 && mcpReplies[1]["result"]["isError"] == false, "MCP change applied after Apply");
                check (controller->undoAiChange().wasOk() && juce::exactlyEqual (document->getSettings().tempoBpm, 120.0), "undo MCP change");

                {
                    // A hand (made up, no camera) works the window: it touches a planet,
                    // presses a button and pulls a fader.
                    auto& control = view.getHandControl();
                    auto& studio = view.getWorkspaces().getAIStudio();
                    // A hand cannot touch what another program's window covers, so stay on top.
                    mainWindow->setAlwaysOnTop (true);
                    const auto reachable = [&] (juce::Point<float> at)
                    {
                        const auto* hit = juce::Desktop::getInstance().findComponentAt (view.localPointToGlobal (at).roundToInt());
                        return hit != nullptr && hit->getTopLevelComponent() == mainWindow.get();
                    };
                    view.showAssistantPopup (false);
                    view.showHomeScreen (true);
                    double seconds = 1.0;
                    juce::Point<float> shown (0.5f, 0.5f);   // where the hand is in the picture
                    const auto showHand = [&] (hand::SampleShape shape)
                    {
                        const std::array poses { hand::samplePose (shape, shown.x, shown.y, seconds) };
                        control.posesArrived (poses);
                        seconds += 1.0 / 30.0;
                    };
                    // As a person does it: move until the pointer is there.
                    const auto handAt = [&] (hand::SampleShape shape, juce::Point<float> at, int frames)
                    {
                        const juce::Point<float> goal (at.x / (float) view.getWidth(), at.y / (float) view.getHeight());
                        for (int i = 0; i < frames; ++i)
                        {
                            showHand (shape);
                            const auto& s = control.getState();
                            if (s.visible)
                                shown += (goal - juce::Point<float> (s.x, s.y)) * 0.25f;
                        }
                    };
                    const auto holdHand = [&] (hand::SampleShape shape, int frames) { for (int i = 0; i < frames; ++i) showHand (shape); };
                    const auto centreOf = [&view] (juce::Component& c) { return view.getLocalPoint (&c, c.getLocalBounds().toFloat().getCentre()); };
                    const auto clickOn = [&] (juce::Point<float> at)
                    {
                        handAt (hand::SampleShape::open, at, 120);
                        if (! reachable (at))
                            writeSmokeLogLine ("  another window covers AURORA where the hand presses");
                        holdHand (hand::SampleShape::pinch, 6);
                        holdHand (hand::SampleShape::open, 5);
                    };

                    clickOn (centreOf (home.getResumeButton()));
                    check (view.isHomeScreenVisible(), "a hand does nothing while hand control is off");
                    control.setEnabled (true);

#if AURORA_HAND_VISION
                    {
                        // The models and their library load and run here; a plain picture holds no hand.
                        juce::String why;
                        const auto finder = HandWatcher::createDetector (why);
                        check (finder != nullptr, "hand models load: " + why);
                        juce::Image plain (juce::Image::RGB, 640, 480, true, juce::SoftwareImageType());
                        plain.clear (plain.getBounds(), juce::Colours::grey);
                        bool any = false;
                        for (int i = 0; finder != nullptr && i < 5; ++i)
                            any = any || HandWatcher::look (*finder, plain, 1.0 + i)[0].visible;
                        check (! any, "no hand in a plain picture");
                    }
#endif

                    {
                        juce::Point<float> origin;
                        const auto before = juce::Time::getMillisecondCounterHiRes();
                        for (int i = 0; i < 10; ++i)
                            (void) BubbleHand::render (hand::samplePose (hand::SampleShape::open, 0.5f, 0.5f, 1.0 + i), 55.0f, { 0.0f, 400.0f }, origin);
                        const auto each = (juce::Time::getMillisecondCounterHiRes() - before) / 10.0;
                        check (each < 60.0, "drawing a hand takes " + juce::String (each, 1) + " ms");
                    }
                    handAt (hand::SampleShape::open, centreOf (home.getOrb()), 120);
                    saveShot ("-hand-home");
                    clickOn (centreOf (*home.getPlanets().front()).translated (0.0f, -20.0f));
                    check (view.isHomeScreenVisible() && view.getAssistantPopup().isVisible()
                             && view.getAssistantPopup().getWho() == home.getPlanets().front()->getInfo().name
                             && controller->getTalkingTo() == home.getPlanets().front()->getInfo().id, "the hand touches a planet and can talk to it");
                    view.getAssistantPopup().submit (juce::String::fromUTF8 ("你好"));
                    check (view.getAssistantPopup().getReplyText().isNotEmpty(), "the planet answers");
                    controller->talkTo ({}, false);
                    check (view.getAssistantPopup().getWho() == "Aurora", "the big planet is Aurora");
                    view.showAssistantPopup (false);
                    view.showHomeScreen (false);

                    auto& fader = view.getTransportBar().getMasterVolumeSlider();
                    const auto volume = editSession->getMasterVolumeDb();
                    const auto undoSteps = document->getCommandBus().getNumUndoSteps();
                    const auto thumb = view.getLocalPoint (&fader, juce::Point<float> ((float) fader.getPositionOfValue (volume), (float) fader.getHeight() * 0.5f));
                    handAt (hand::SampleShape::open, thumb, 120);
                    holdHand (hand::SampleShape::fist, 14);
                    handAt (hand::SampleShape::fist, thumb.translated (-80.0f, 0.0f), 80);
                    saveShot ("-hand-drag");
                    holdHand (hand::SampleShape::open, 5);
                    check (editSession->getMasterVolumeDb() < volume - 3.0f
                             && document->getCommandBus().getNumUndoSteps() == undoSteps + 1, "the hand pulls the fader; one undo step");
                    check (commands.invokeDirectly (AppController::undo, false)
                             && std::abs (editSession->getMasterVolumeDb() - volume) < 0.01f, "undo the hand's fader");

                    clickOn (centreOf (view.getTransportBar().getHomeButton()));
                    check (view.isHomeScreenVisible(), "the hand presses the Home button");

                    {
                        // The light instrument: two hands play, the mouse and the hand reach its buttons.
                        auto& page = view.getLightView();
                        clickOn (view.getLocalPoint (&home, home.getLightButton().getBounds().toFloat().getCentre()));
                        check (page.isOpen(), "the hand opens the light instrument");
                        check (view.getLightInstrument().isOpen(), "the instrument may sound");
                        check (page.getPlanets().size() == home.getPlanets().size() && ! page.getPlanets().empty(),
                               "the improvisation studio has the same planets as the start screen");
                        check (! view.getLightInstrument().getShown().playing, "no accompaniment until the user asks");
                        {
                            const auto before = mcpReplies.size();
                            mcp.handle ({ { "jsonrpc", "2.0" }, { "id", 70 }, { "method", "tools/call" },
                                          { "params", { { "name", "studio_talk" }, { "arguments", { { "wait_seconds", 30 } } } } } }, collect);
                            check (mcpReplies.size() == before, "an AI waits in the studio");
                            const auto tell = [&view] (const char* words) { view.getAssistantPopup().submit (juce::String::fromUTF8 (words)); };
                            tell ("大家好，今天弹什么？");
                            check (mcpReplies.size() == before + 1
                                     && mcpReplies.back().dump().find ("from_user") != std::string::npos, "it hears the user at once");
                            mcp.handle ({ { "jsonrpc", "2.0" }, { "id", 71 }, { "method", "tools/call" },
                                          { "params", { { "name", "studio_talk" }, { "arguments", { { "say", "E minor, 90 BPM?" } } } } } }, collect);
                            check (page.getConversation().contains ("E minor, 90 BPM?") && page.getConversation().contains (juce::String::fromUTF8 ("小夜")),
                                   "the user sees what it says, under the name of its planet");
                            const auto ask = [&] (const char* tool, agent::Json arguments)
                            {
                                mcp.handle ({ { "jsonrpc", "2.0" }, { "id", 72 }, { "method", "tools/call" },
                                              { "params", { { "name", tool }, { "arguments", std::move (arguments) } } } }, collect);
                                return mcpReplies.back().dump();
                            };
                            const agent::Json phrase { { "notes", "72:0:1 76:1:1" } };
                            check (ask ("answer_light_instrument", phrase).find ("Not invited") != std::string::npos
                                     && ask ("hear_light_instrument", agent::Json::object()).find ("60:") == std::string::npos,
                                   "an AI neither hears nor sounds before the user invites it");
                            tell ("请乐手进来");
                            page.refresh();
                            check (page.getBandLine().contains (juce::String::fromUTF8 ("AI 乐手")), "the line says that they are awaited");
                            check (view.getLightInstrument().getGuest().isInvited()
                                     && ask ("answer_light_instrument", phrase).find ("Not invited") == std::string::npos, "the user lets it in");
                            tell ("换蓝调");
                            check (view.getLightInstrument().getStyle() == jam::Style::blues
                                     && jam::chordsInWords (view.getLightInstrument().getSong()).find ("7 ") != std::string::npos,
                                   "one sentence to the big planet changes the players' style and chords");
                            const auto lead = [&] (agent::Json arguments)
                            {
                                (void) ask ("light_instrument", std::move (arguments));
                                view.getWorkspaces().getAssistantPanel().onApply();   // another app asks first; the user says yes
                                return mcpReplies.back().dump();
                            };
                            check (lead ({ { "style", "jazz" }, { "chords", "Dm7 G7 Cmaj7" } }).find ("Dm7 G7 Cmaj7") != std::string::npos, "an AI that leads is told who plays what");
                            check (lead ({ { "chords", "hello" } }).find ("Dm7 G7 Cmaj7") == std::string::npos
                                     && jam::chordsInWords (view.getLightInstrument().getSong()) == "Dm7 G7 Cmaj7", "chords that cannot be read change nothing");
                            tell ("大家停");
                            // The players stop with the next piece of sound, not in the middle of this line.
                            for (int i = 0; i < 100 && view.getLightInstrument().getShown().playing; ++i)
                                juce::Thread::sleep (10);
                            page.refresh();
                            check (! view.getLightInstrument().getGuest().isInvited() && page.getBandLine().isEmpty(), "and everybody stops");
                            view.getLightInstrument().setStyle (jam::Style::own);
                            view.showAssistantPopup (false);
                            check (ask ("answer_light_instrument", phrase).find ("Not invited") != std::string::npos, "and out again");
                            mcpReplies.resize (before);   // the checks after this count the answers about changes
                        }
                        const auto sing = [&] (float left, float right)
                        {
                            const std::array both { hand::samplePose (hand::SampleShape::open, 0.3f, left, seconds),
                                                    hand::samplePose (hand::SampleShape::open, 0.75f, right, seconds) };
                            control.posesArrived (both);
                            page.refresh();
                            seconds += 1.0 / 30.0;
                        };
                        control.setEnabled (false);
                        control.setEnabled (true);
                        for (int i = 0; i < 40; ++i)
                        {
                            sing (0.5f + 0.25f * std::sin ((float) i * 0.15f), 0.45f);
                            juce::Thread::sleep (8);
                        }
                        check (control.getState (0).visible && control.getState (1).visible && control.getBubble (1).isVisible(), "two hands play");
                        saveShot ("-light");
                        control.setEnabled (false);
                        control.setEnabled (true);
                        shown = { 0.5f, 0.5f };
                        clickOn (view.getLocalPoint (&page, page.getCloseButton().getBounds().toFloat().getCentre()));
                        check (! page.isOpen() && ! view.getLightInstrument().isOpen() && view.isHomeScreenVisible(), "the hand closes it again");

                        // What was played goes into tracks; one undo takes all of it away again.
                        view.showHomeScreen (false);
                        auto& tabs = view.getWorkspaces();
                        check (tabs.getTabNames() == juce::StringArray { "Arrange", "Jam", "AI Studio" }, "Jam is before AI Studio");
                        for (const auto from : { Workspace::aiStudio, Workspace::arrange })
                        {
                            tabs.showWorkspace (from);
                            tabs.pressJamTab();
                            check (page.isOpen() && tabs.getCurrentWorkspace() == from, "the Jam tab opens the studio");
                            page.getCloseButton().onClick();
                            check (! page.isOpen() && ! view.isHomeScreenVisible() && tabs.getCurrentWorkspace() == from, "closing it goes back to where one was");
                        }
                        tabs.pressJamTab();
                        const auto tracksBefore = editSession->getNumAudioTracks();
                        const auto stepsBefore = document->getCommandBus().getNumUndoSteps();
                        jam::Take take;
                        take.seconds = 4.0;
                        take.bpm = 90.0;
                        take.parts = { { jam::TakePart::Who::yourHand, (int) jam::VoiceKind::violin, { { 76, 0.5, 1.0, 100 } } },
                                       { jam::TakePart::Who::player, (int) jam::Player::drums, { { 36, 0.0, 0.1, 110 }, { 38, 4.0 / 1.5, 0.1, 90 } } } };
                        check (! page.onTake ({}), "an empty take changes nothing");
                        check (page.onTake (take) && ! page.isOpen() && tabs.getCurrentWorkspace() == Workspace::arrange, "a take opens Arrange");
                        check (editSession->getNumAudioTracks() == tracksBefore + 2 && document->getCommandBus().getNumUndoSteps() == stepsBefore + 1,
                               "every player has a track; one undo step");
                        // Found 2026-12-28: the notes were placed by the old tempo, so nothing sat on the bars.
                        const auto kept = editSession->getMidiClips();
                        const auto drums = kept.empty() ? std::vector<engine::MidiNoteInfo>() : kept.back().notes;
                        check (drums.size() == 2 && std::abs (drums[1].startBeat - 4.0) < 1.0e-6, "a second bar begins on the second bar");
                        // Found 2026-12-28: they came into the arrangement with other sounds than they had in the studio.
                        const auto keptTracks = editSession->getAudioTracks();
                        check (keptTracks.size() >= 2 && keptTracks[keptTracks.size() - 2].instrumentPreset == "Studio Violin"
                                 && keptTracks.back().instrumentPreset == "Studio Drums", "they keep the studio's sounds");
                        // Found 2026-12-28: "in the studio it has an effect, in the arrangement it is dry".
                        const auto echoes = editSession->getTrackEffects (keptTracks[keptTracks.size() - 2].trackId);
                        check (echoes.size() == 1 && echoes[0].kind == engine::EffectKind::delay && editSession->getTrackEffects (keptTracks.back().trackId).empty(),
                               "the echo of your voice is an effect of its track");
                        saveShot ("-take");
                        check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == tracksBefore, "undo the take");
                        view.showHomeScreen (true);
                    }
                    control.setEnabled (false);
                    check (! control.getBubble().isVisible(), "hand control off: no hand");
                    mainWindow->setAlwaysOnTop (false);
                    studio.pickAgent ({});
                    view.showHomeScreen (false);
                    view.getWorkspaces().showWorkspace (Workspace::aiStudio);
                }

                mcp.handle ({ { "jsonrpc", "2.0" }, { "id", 3 }, { "method", "tools/call" },
                              { "params", { { "name", "add_track" }, { "arguments", agent::Json::object() } } } }, collect);
                controller->cancelAiChange();
                check (mcpReplies.size() == 3 && mcpReplies[2]["result"]["isError"] == true
                         && editSession->getNumAudioTracks() == 0, "MCP change cancelled");

                // The client cancels its own request: the preview goes away and no answer is sent.
                mcp.handle ({ { "jsonrpc", "2.0" }, { "id", 4 }, { "method", "tools/call" },
                              { "params", { { "name", "add_track" }, { "arguments", agent::Json::object() } } } }, collect);
                const bool shown = panel.hasPreview();
                mcp.handle ({ { "jsonrpc", "2.0" }, { "method", "notifications/cancelled" }, { "params", { { "requestId", 4 } } } }, collect);
                check (shown && ! panel.hasPreview() && mcpReplies.size() == 3 && mcp.getNumWaiting() == 0
                         && controller->applyAiChange().failed() && editSession->getNumAudioTracks() == 0, "MCP client cancels its change");

                check (controller->setMcpEnabled (false, false).wasOk() && ! controller->isMcpEnabled()
                         && ! controller->mcpConnectionFile.existsAsFile(), "MCP off removes the connection file");

                check (commands.invokeDirectly (AppController::showArrange, false), "back to Arrange");
            }

            // New project empties the Edit.
            check (controller->importAudioFile (wav).wasOk() && editSession->getNumAudioTracks() == 1, "import before New");
            check (commands.invokeDirectly (AppController::playStop, false) && controller->isPlaying(), "play before New");
            controller->startNewProject();
            check (editSession->getNumAudioTracks() == 0 && ! controller->isPlaying()
                     && view.getWorkspaces().getArrangeView().getContent().tracks.empty(), "New empties Edit and stops");
            check (! document->getCommandBus().canUndo(), "New clears history");

            // Save with a clip, open it again: the clip comes back from the project's own audio folder.
            controller->suppressDialogs = true;
            check (document->execute (std::make_unique<project::SetTempoCommand> (document->getSettingsForCommands(), 90.0)).wasOk(), "tempo before save");
            check (controller->importAudioFile (wav).wasOk(), "import before save");
            check (controller->setMasterVolume (-6.0f).wasOk()
                     && std::abs (view.getTransportBar().getMasterVolumeDb() + 6.0f) < 0.05f, "master volume -6 dB shown");
            {
                // A fader drag is one undo step.
                auto& transport = view.getTransportBar();
                const auto stepsBefore = document->getCommandBus().getNumUndoSteps();
                transport.onMasterVolumeDragStarted();
                transport.onMasterVolumeChanged (-3.0f);
                transport.onMasterVolumeChanged (-9.0f);
                transport.onMasterVolumeChanged (-6.5f);
                transport.onMasterVolumeDragEnded();
                check (document->getCommandBus().getNumUndoSteps() == stepsBefore + 1, "fader drag is one undo step");
                check (commands.invokeDirectly (AppController::undo, false)
                         && std::abs (editSession->getMasterVolumeDb() + 6.0f) < 0.05f
                         && std::abs (transport.getMasterVolumeDb() + 6.0f) < 0.05f, "undo fader drag");
            }
            const auto exported = smokeTestFolder.getChildFile ("Smoke Mix.wav");
            check (commands.getCommandForID (AppController::exportWav) != nullptr, "Export WAV command registered");
            check (controller->exportWavFile (exported).wasOk() && exported.getSize() > 1000, "export WAV");
            const auto projectFolder = smokeTestFolder.getChildFile ("Smoke.aurora");
            check (document->saveAs (toPath (projectFolder)).wasOk(), "save project");
            check (projectFolder.getChildFile ("audio/smoke-sine.wav").existsAsFile(), "audio copied into project");
            check (projectFolder.getChildFile (engine::EditSession::editFileName).existsAsFile(), "edit file written");
            controller->startNewProject();
            check (editSession->getNumAudioTracks() == 0, "New before Open");
            check (controller->openProjectFolder (projectFolder).wasOk(), "open project");
            check (editSession->getNumAudioTracks() == 1 && editSession->getMissingAudioFiles().empty()
                     && view.getWorkspaces().getArrangeView().getContent().clips.size() == 1, "Open restores the clip");
            check (juce::exactlyEqual (editSession->getTempoBpm(), 90.0), "Open applies tempo");
            check (std::abs (editSession->getMasterVolumeDb() + 6.0f) < 0.05f
                     && std::abs (view.getTransportBar().getMasterVolumeDb() + 6.0f) < 0.05f, "Open restores master volume");
            {
                // Ctrl+S while the fader is still being dragged: the drag is committed
                // first, so after Undo the project is (correctly) unsaved again.
                auto& transport = view.getTransportBar();
                check (! document->hasUnsavedChanges(), "clean after Open");
                transport.onMasterVolumeDragStarted();
                transport.onMasterVolumeChanged (-2.0f);
                check (document->hasUnsavedChanges(), "unsaved during fader drag");
                check (commands.invokeDirectly (AppController::saveProject, false)
                         && ! document->getCommandBus().isInTransaction()
                         && ! document->hasUnsavedChanges(), "save during drag commits it");
                transport.onMasterVolumeDragEnded();   // mouse released afterwards: nothing more
                check (commands.invokeDirectly (AppController::undo, false) && document->hasUnsavedChanges()
                         && std::abs (editSession->getMasterVolumeDb() + 6.0f) < 0.05f, "undo after save is unsaved");
            }
            check (commands.invokeDirectly (AppController::playStop, false) && controller->isPlaying(), "play before failed Open");
            check (! controller->openProjectFolder (smokeTestFolder.getChildFile ("missing.aurora")).wasOk()
                     && editSession->getNumAudioTracks() == 1 && controller->isPlaying(), "failed Open keeps the project playing");
            check (commands.invokeDirectly (AppController::playStop, false) && ! controller->isPlaying(), "stop after failed Open");
            controller->startNewProject();
            check (controller->importAudioFile (wav).wasOk() && controller->importAudioFile (wav).wasOk()
                     && editSession->getNumAudioTracks() == 2, "two unsaved imports");
            check (controller->openProjectFolder (projectFolder).wasOk() && editSession->getNumAudioTracks() == 1, "Open replaces the unsaved Edit");

            // Autosave: unsaved work is written to the slot and can be recovered.
            check (controller->importAudioFile (wav).wasOk() && editSession->getNumAudioTracks() == 2, "unsaved import for autosave");
            controller->autosaveIfNeeded();
            check (autosave->hasRecovery(), "autosave written");

            // Simulate a crash: keep a copy of the snapshot, because New (discarding
            // the change) deletes it at once, then put it back as if AURORA restarted.
            const auto slot = toFile (autosave->getSlotFolder());
            const auto crashCopy = smokeTestFolder.getChildFile ("crash-copy");
            check (slot.copyDirectoryTo (crashCopy), "copy snapshot");
            controller->startNewProject();
            check (! autosave->hasRecovery(), "New deletes the snapshot");
            check (crashCopy.moveFileTo (slot), "restore snapshot as after a crash");
            check (controller->recoverAutosave().wasOk() && editSession->getNumAudioTracks() == 2
                     && document->hasUnsavedChanges() && document->hasFile(), "autosave recovered as unsaved work");
            check (document->save().wasOk(), "save recovered work");
            check (! autosave->hasRecovery(), "autosave deleted right after save");

            check (controller->importAudioFile (wav).wasOk(), "unsaved import before New");
            controller->autosaveIfNeeded();
            check (autosave->hasRecovery(), "autosave written again");
            {
                // The question "restore?" is still open: nothing may touch the work it is about.
                const auto kept = toFile (autosave->getSlotFolder()).getChildFile ("edit.tracktionedit").loadFileAsString();
                controller->setRecoveryAsked (true);
                check (controller->importAudioFile (wav).wasOk(), "import while the question is open");
                controller->autosaveIfNeeded();
                controller->discardAutosave();
                check (kept.isNotEmpty() && toFile (autosave->getSlotFolder()).getChildFile ("edit.tracktionedit").loadFileAsString() == kept,
                       "work to be restored stays until the user has answered");
                controller->setRecoveryAsked (false);
            }
            controller->startNewProject();   // discards the unsaved change
            check (! autosave->hasRecovery(), "autosave deleted right after New");
            controller->startNewProject();

            {
                // Recording, end to end through the UI commands, with a virtual
                // audio device feeding a sine wave (no sound card needed).
                const auto recProject = smokeTestFolder.getChildFile ("Rec.aurora");
                check (document->saveAs (toPath (recProject)).wasOk(), "save before recording");   // takes go to its audio folder

                engine::testing::HostedAudio audio (*engineHost, 44100.0, 512, 2);
                check (! editSession->getAudioInputs().empty(), "virtual inputs");

                juce::AudioBuffer<float> block (2, audio.getBlockSize());
                double phase = 0.0;
                auto feed = [&] (double seconds)
                {
                    for (int b = 0; b < (int) (seconds * audio.getSampleRate() / audio.getBlockSize()); ++b)
                    {
                        for (int i = 0; i < block.getNumSamples(); ++i, phase += 0.0627)
                            for (int c = 0; c < 2; ++c)
                                block.setSample (c, i, 0.5f * (float) std::sin (phase));
                        audio.process (block);
                    }
                };

                feed (0.2);
                const auto stepsBefore = document->getCommandBus().getNumUndoSteps();
                check (commands.invokeDirectly (AppController::recordToggle, false) && controller->isRecording()
                         && view.getTransportBar().isShowingRecording(), "start recording (R)");
                feed (1.0);
                controller->updateTransport();   // the timer must not stop a recording at the end of the content
                check (controller->isRecording(), "recording continues past the end");
                check (commands.invokeDirectly (AppController::recordToggle, false) && ! controller->isRecording()
                         && editSession->getAudioClips().size() == 1
                         && document->getCommandBus().getNumUndoSteps() == stepsBefore + 1, "stop recording adds one undoable clip");
                const auto clips = editSession->getAudioClips();
                check (! clips.empty() && engine::fileFromUtf8 (clips[0].sourceFileUtf8).isAChildOf (recProject.getChildFile ("audio")),
                       "take recorded into the project's audio folder");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 0, "undo recording");
                check (commands.invokeDirectly (AppController::redo, false) && editSession->getNumAudioTracks() == 1, "redo recording");

                // Ctrl+S while recording: the take is kept and saved.
                check (controller->toggleRecording().wasOk(), "record again");
                feed (0.5);
                check (commands.invokeDirectly (AppController::saveProject, false) && ! controller->isRecording()
                         && editSession->getNumAudioTracks() == 1 && editSession->getAudioClips().size() == 2
                         && ! document->hasUnsavedChanges(), "save while recording keeps the take");
                const auto savedRecordingClips = editSession->getAudioClips();
                const auto savedRecordingTrack = savedRecordingClips.empty() ? engine::TrackId {} : savedRecordingClips.front().trackId;

                // Ctrl+Z while recording: the take is added first, then that Undo removes it.
                check (controller->toggleRecording().wasOk(), "record before Undo");
                feed (0.5);
                check (commands.invokeDirectly (AppController::undo, false) && ! controller->isRecording()
                         && editSession->getNumAudioTracks() == 1 && editSession->getAudioClips().size() == 2
                         && document->getCommandBus().canRedo(), "undo while recording removes the new take");
                const auto redoResult = commands.invokeDirectly (AppController::redo, false);
                const auto redoneTakeClips = editSession->getAudioClips();
                check (redoResult && editSession->getNumAudioTracks() == 1 && redoneTakeClips.size() == 3
                         && std::all_of (redoneTakeClips.begin(), redoneTakeClips.end(),
                                         [savedRecordingTrack] (const auto& clip) { return clip.trackId == savedRecordingTrack; }),
                       "redo the take");

                // An AI change, then a recording: "Undo AI change" and Apply wait until it stops.
                {
                    auto& panel = view.getWorkspaces().getAssistantPanel();
                    check (controller->previewAiRequest ("set the tempo to 100").wasOk() && controller->applyAiChange().wasOk()
                             && juce::exactlyEqual (document->getSettings().tempoBpm, 100.0) && panel.isUndoEnabled(), "AI change before recording");
                    check (controller->toggleRecording().wasOk() && ! panel.isUndoEnabled(), "Undo AI change is off while recording");
                    feed (0.3);
                    check (controller->undoAiChange().failed() && controller->isRecording()
                             && juce::exactlyEqual (document->getSettings().tempoBpm, 100.0), "Undo AI change refused while recording");
                    check (controller->previewAiRequest ("set the tempo to 90").wasOk() && controller->applyAiChange().failed()
                             && controller->isRecording() && juce::exactlyEqual (document->getSettings().tempoBpm, 100.0), "AI Apply refused while recording");
                    check (commands.invokeDirectly (AppController::undo, false) && ! controller->isRecording()
                             && editSession->getNumAudioTracks() == 1 && editSession->getAudioClips().size() == 3,
                           "undo stops the recording and removes its take");
                    check (panel.isUndoEnabled() && controller->undoAiChange().wasOk()
                             && juce::exactlyEqual (document->getSettings().tempoBpm, 120.0), "Undo AI change after the recording");
                }


                // Quit/New/Open while recording: the take is kept, so the unsaved-changes question is asked.
                check (document->save().wasOk() && ! document->hasUnsavedChanges(), "saved before quit test");
                check (controller->toggleRecording().wasOk(), "record before quit");
                feed (0.5);
                check (controller->needsDiscardConfirmation() && ! controller->isRecording()
                         && editSession->getNumAudioTracks() == 1 && editSession->getAudioClips().size() == 4,
                       "quit while recording stops, keeps the take and asks to save");

                // Open while recording (after the user chose not to save): recording stops, the project opens.
                check (controller->toggleRecording().wasOk(), "record before Open");
                feed (0.5);
                check (controller->openProjectFolder (recProject).wasOk() && ! controller->isRecording()
                         && editSession->getNumAudioTracks() == 1 && editSession->getAudioClips().size() == 3
                         && ! document->hasUnsavedChanges(), "Open while recording stops and opens the saved project");

                // New while recording (after the user chose not to save): recording stops, the project is empty.
                check (controller->toggleRecording().wasOk(), "record before New");
                feed (0.5);
                controller->startNewProject();
                check (! controller->isRecording() && editSession->getNumAudioTracks() == 0
                         && ! view.getTransportBar().isShowingRecording(), "New while recording stops and empties the project");

                // Selection callback smoke: choose rows through ArrangeView's
                // lane mouse handler, then record across four persistent tracks.
                writeSmokeLogLine ("record-selection: add four tracks");
                for (int i = 0; i < 4; ++i)
                {
                    writeSmokeLogLine ("record-selection: add track " + juce::String (i + 1));
                    check (controller->addTrack().wasOk(), "add track for UI recording selection");
                }
                auto& arrange = view.getWorkspaces().getArrangeView();
                auto& lanes = arrange.getLaneComponentForTesting();
                auto selectRow = [&] (int row)
                {
                    writeSmokeLogLine ("record-selection: select row " + juce::String (row) + " before mouseDown");
                    int y = 0;
                    while (y < lanes.getHeight() && arrange.trackIndexAtLaneY (y) != row) ++y;
                    if (y >= lanes.getHeight()) return false;
                    auto source = juce::Desktop::getInstance().getMainMouseSource();
                    const auto now = juce::Time::getCurrentTime();
                    juce::MouseEvent event (source, { 12.0f, (float) y }, {}, juce::MouseInputSource::defaultPressure,
                                             juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation,
                                             juce::MouseInputSource::defaultTiltX, juce::MouseInputSource::defaultTiltY,
                                             &lanes, &lanes, now, { 12.0f, (float) y }, now, 1, false);
                    lanes.mouseDown (event);
                    lanes.mouseUp (event);
                    return true;
                };
                auto armedOnlySelected = [&]
                {
                    const auto tracksNow = editSession->getAudioTracks();
                    const auto selected = arrange.getSelectedTrackId();
                    const auto visiblyArmed = arrange.getVisuallyArmedTrackId();
                    return arrange.getNumVisuallyArmedTracks() == 1 && visiblyArmed == selected
                        && std::any_of (tracksNow.begin(), tracksNow.end(), [visiblyArmed] (const auto& t)
                           { return t.trackId == visiblyArmed; });
                };
                auto failTakeState = [&]
                {
                    const auto tracksNow = editSession->getAudioTracks();
                    const auto clipsNow = editSession->getAudioClips();
                    juce::String message = "record selection state: tracks=" + juce::String ((int) tracksNow.size())
                                         + " clips=" + juce::String ((int) clipsNow.size());
                    for (const auto& c : clipsNow)
                        message += " [track=" + juce::String ((juce::int64) c.trackId) + " start="
                                 + juce::String (c.startSeconds, 3) + "]";
                    std::cerr << message.toStdString() << std::endl;
                };
                writeSmokeLogLine ("record-selection: inspect created tracks");
                const auto fourTracks = editSession->getAudioTracks();
                check (fourTracks.size() == 4, "four tracks exist for UI selection test");
                auto recordUiTake = [&] (int row, double start)
                {
                    writeSmokeLogLine ("record-selection: mouseDown selection");
                    const auto selected = selectRow (row);
                    writeSmokeLogLine ("record-selection: set position after selection");
                    editSession->setPositionSeconds (start);
                    const auto positionMatches = std::abs (editSession->getPositionSeconds() - start) < 0.01;
                    writeSmokeLogLine ("record-selection: inspect arm state");
                    const auto armed = armedOnlySelected();
                    writeSmokeLogLine ("record-selection: start recording");
                    const auto began = selected && armed && positionMatches && controller->toggleRecording().wasOk();
                    if (began) { writeSmokeLogLine ("record-selection: feed audio"); feed (0.25); }
                    writeSmokeLogLine ("record-selection: stop recording");
                    const auto ended = began && controller->toggleRecording().wasOk();
                    writeSmokeLogLine ("record-selection: verify take");
                    if (! ended) failTakeState();
                    check (selected && armed && ended, "UI selected target is uniquely armed before recording");
                    check (positionMatches, "UI recording starts at the requested position");
                    return ended;
                };
                writeSmokeLogLine ("record-selection: take 1 on row 1");
                recordUiTake (1, 0.0);
                writeSmokeLogLine ("record-selection: inspect first take");
                const auto firstUiTake = editSession->getAudioClips();
                const auto originalFirstUiTake = firstUiTake.empty() ? engine::AudioClipInfo{} : firstUiTake.front();
                writeSmokeLogLine ("record-selection: take 2 on row 3");
                recordUiTake (3, 1.0);
                writeSmokeLogLine ("record-selection: append take on row 1");
                recordUiTake (1, originalFirstUiTake.startSeconds + originalFirstUiTake.lengthSeconds);
                writeSmokeLogLine ("record-selection: inspect final takes");
                const auto finalUiTakes = editSession->getAudioClips();
                const auto secondTrackId = fourTracks.size() > 1 ? fourTracks[1].trackId : juce::uint64{};
                const auto fourthTrackId = fourTracks.size() > 3 ? fourTracks[3].trackId : juce::uint64{};
                const auto firstOnSecond = std::find_if (finalUiTakes.begin(), finalUiTakes.end(), [&] (const auto& c)
                    { return secondTrackId != 0 && c.trackId == secondTrackId && std::abs (c.startSeconds - originalFirstUiTake.startSeconds) < 0.001; });
                const auto onFourth = std::find_if (finalUiTakes.begin(), finalUiTakes.end(), [fourthTrackId] (const auto& c)
                    { return fourthTrackId != 0 && c.trackId == fourthTrackId; });
                const auto appendedOnSecond = std::find_if (finalUiTakes.begin(), finalUiTakes.end(), [&] (const auto& c)
                    { return secondTrackId != 0 && c.trackId == secondTrackId && std::abs (c.startSeconds - (originalFirstUiTake.startSeconds + originalFirstUiTake.lengthSeconds)) < 0.02; });
                const bool uiTakeChecks = editSession->getNumAudioTracks() == 4 && finalUiTakes.size() == 3
                    && firstOnSecond != finalUiTakes.end() && onFourth != finalUiTakes.end() && appendedOnSecond != finalUiTakes.end()
                    && std::abs (firstOnSecond->lengthSeconds - originalFirstUiTake.lengthSeconds) < 0.001;
                if (! uiTakeChecks) failTakeState();
                writeSmokeLogLine ("record-selection: check final take routing");
                check (uiTakeChecks, "UI recording uses selected tracks and appends without moving old takes");
                writeSmokeLogLine ("record-selection: start new project");
                controller->startNewProject();
            }
            controller->startNewProject();

            check (document->execute (std::make_unique<project::SetTempoCommand> (document->getSettingsForCommands(), 128.0)).wasOk(), "set tempo");
            check (document->hasUnsavedChanges(), "dirty after edit");
            check (commands.invokeDirectly (AppController::undo, false), "invoke undo");
            check (document->getSettings() == project::ProjectSettings {} && ! document->hasUnsavedChanges(), "undo restores tempo");

            }
            catch (const std::exception& e)
            {
                const auto failure = juce::String ("AURORA smoke test: FAIL exception: ") + e.what()
                    + " [last step: " + smokeLastStep + "]";
                writeSmokeLogLine (failure);
                failures.add (failure);
            }
            catch (...)
            {
                const auto failure = juce::String ("AURORA smoke test: FAIL unknown exception [last step: ")
                    + smokeLastStep + "]";
                writeSmokeLogLine (failure);
                failures.add (failure);
            }

            juce::String report;
            for (auto& f : failures)
                report << "AURORA smoke test: FAILED " << f << "\n";
            report << (failures.isEmpty() ? "AURORA smoke test: PASS" : "AURORA smoke test: FAIL");
            juce::Logger::writeToLog (report);

            // A Windows GUI app has no console: CI reads the result from this file.
            writeSmokeLogLine (report);
            setApplicationReturnValue (failures.isEmpty() ? 0 : 1);
            quit();
        });
    }

    theme::AuroraLookAndFeel lookAndFeel;
    std::unique_ptr<engine::EngineHost> engineHost;
    std::unique_ptr<engine::EditSession> editSession;
    std::unique_ptr<project::ProjectDocument> document;
    std::unique_ptr<MainWindow> mainWindow;
    std::unique_ptr<AppController> controller;
    std::unique_ptr<SmokeTest> smokeTest;
    std::unique_ptr<SoundCheck> soundCheck;
    juce::File smokeTestFolder;
    bool smokeMode = false;
    std::unique_ptr<project::Autosave> autosave;
    juce::InterProcessLock autosaveLock { "AURORA-autosave" };
};

} // namespace aurora::desktop

START_JUCE_APPLICATION (aurora::desktop::AuroraApplication)
