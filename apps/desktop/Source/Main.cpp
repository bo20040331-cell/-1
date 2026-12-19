// SPDX-License-Identifier: AGPL-3.0-only
#include "AppController.h"
#include "MainComponent.h"
#include "MainWindow.h"
#include "SmokeTest.h"
#include "Theme.h"

#include "aurora/analysis/ClipAnalysisStore.h"
#include "aurora/core/BuildInfo.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/EngineHost.h"
#include "aurora/engine/testing/HostedAudio.h"
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectDocument.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>
#include <vector>

namespace aurora::desktop
{

class AuroraApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override          { return true; }

    void initialise (const juce::String& commandLine) override
    {
        // M4d: started by AURORA itself to scan plug-ins in a separate process:
        // no window, no project; it quits when the scanning AURORA goes away.
#if JUCE_PLUGINHOST_VST3
        if (engine::EngineHost::runPluginScanProcess (commandLine))
            return;
#endif

        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);

        engine::EngineHost::Options options;
        options.scanPluginsInSeparateProcess = JUCE_PLUGINHOST_VST3 != 0;
        if (SmokeTest::isRequested (commandLine))
            options.applicationName = "AURORA Smoke Test";   // own settings: never adds to the user's plug-in list
        engineHost = std::make_unique<engine::EngineHost> (options);
        editSession = std::make_unique<engine::EditSession> (*engineHost);
        document = std::make_unique<project::ProjectDocument>();
        document->setContent (editSession.get());   // project.json + the Edit are saved and opened together

        const auto status = juce::String (core::describeBuild (core::getBuildInfo()))
                          + "  |  Audio: " + engineHost->describeAudioDevice();

        // Autosave: one slot per user. Only the first running AURORA uses it, so two
        // windows never overwrite each other's snapshot. The smoke test uses its own slot.
        const bool smoke = SmokeTest::isRequested (commandLine);
        if (smoke)
            autosave = std::make_unique<project::Autosave> (toPath (getSmokeTestFolder().getChildFile ("Autosave.aurora")));
        else if (autosaveLock.enter (0))
            autosave = std::make_unique<project::Autosave> (toPath (juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                                                       .getChildFile ("AURORA/Autosave/Current.aurora")));

        auto content = std::make_unique<MainComponent> (status);
        auto& mainComponent = *content;
        controller = std::make_unique<AppController> (*document, *editSession, mainComponent, autosave.get());

        mainWindow = std::make_unique<MainWindow> (controller->getWindowTitle(), std::move (content));
        controller->onTitleChanged = [this] (const juce::String& title) { if (mainWindow) mainWindow->setName (title); };

       #if JUCE_MAC
        juce::MenuBarModel::setMacMainMenu (controller.get());
       #else
        mainWindow->setMenuBar (controller.get());
       #endif

        mainComponent.grabKeyboardFocus();   // so shortcuts work right away

        if (smoke)
            startSmokeTest (status, mainComponent);
        else
        {
            controller->offerRecovery();
            controller->restoreAssistantSettings();   // MCP on, if the user left it on
        }
    }

    void shutdown() override
    {
        smokeTest.reset();

       #if JUCE_MAC
        juce::MenuBarModel::setMacMainMenu (nullptr);
       #else
        if (mainWindow != nullptr)
            mainWindow->setMenuBar (nullptr);
       #endif

        if (controller != nullptr)
            controller->discardAutosave();   // normal quit: nothing to recover next time

        controller.reset();   // refers to the window content, the document and the Edit
        mainWindow.reset();
        document.reset();     // its undo history holds commands that refer to the Edit
        editSession.reset();
        engineHost.reset();
        autosave.reset();
        autosaveLock.exit();

        if (smokeTestFolder != juce::File())
            smokeTestFolder.deleteRecursively();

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

    void anotherInstanceStarted (const juce::String&) override {}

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
            auto check = [&failures] (bool ok, const juce::String& what) { if (! ok) failures.add (what); };

            check (mainWindow != nullptr && mainWindow->isVisible(), "window visible");

            check (commands.invokeDirectly (AppController::showMix, false), "invoke showMix");
            check (view.getWorkspaces().getCurrentWorkspace() == Workspace::mix, "Mix workspace shown");

            // M1a: import a generated WAV, play it, undo the import.
            const auto wav = writeSmokeTestWav();
            check (wav.existsAsFile(), "write test WAV");
            check (controller->importAudioFile (wav).wasOk(), "import audio");
            check (editSession->getNumAudioTracks() == 1 && editSession->getAudioClips().size() == 1, "one track, one clip");
            check (view.getWorkspaces().getArrangeView().getContent().clips.size() == 1
                     && view.getWorkspaces().getArrangeView().getContent().tracks.size() == 1, "clip shown in Arrange");
            check (editSession->getContentEndSeconds() > 0.9, "clip length");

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

                // The ruler's normal drag moves the playhead; Shift-drag sets Cycle.
                // Restore the transport and selection after the gesture so later checks
                // continue with the exact state they started from.
                {
                    const auto positionBeforeRuler = editSession->getPositionSeconds();
                    const auto selectionBeforeRuler = arrange.getSelectedClipIds();
                    auto& ruler = arrange.getRulerComponentForTesting();
                    auto gesture = [] (juce::Component& c, juce::Point<float> from, juce::Point<float> to, bool shift)
                    {
                        auto source = juce::Desktop::getInstance().getMainMouseSource();
                        const auto now = juce::Time::getCurrentTime();
                        const bool moved = from.getDistanceFrom (to) >= 1.0f;
                        const auto rawModifiers = juce::ModifierKeys::leftButtonModifier
                                                | (shift ? juce::ModifierKeys::shiftModifier : 0);
                        auto event = [&] (juce::Point<float> p, bool dragged)
                        {
                            return juce::MouseEvent (source, p, juce::ModifierKeys (rawModifiers),
                                                     juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                                                     juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                                                     juce::MouseInputSource::defaultTiltY, &c, &c, now, from, now, 1, dragged);
                        };
                        c.mouseDown (event (from, false));
                        if (moved)
                            for (int i = 1; i <= 8; ++i)
                                c.mouseDrag (event (from + (to - from) * ((float) i / 8.0f), true));
                        c.mouseUp (event (to, moved));
                    };

                    const auto rulerClick = juce::Point<float> { arrange.secondsToX (0.4), 12.0f };
                    gesture (ruler, rulerClick, rulerClick, false);
                    check (std::abs (editSession->getPositionSeconds() - 0.4) < 0.02,
                           "ruler click moves the playhead");
                    gesture (ruler, { arrange.secondsToX (0.25), 12.0f }, { arrange.secondsToX (0.75), 12.0f }, false);
                    check (std::abs (editSession->getPositionSeconds() - 0.75) < 0.02,
                           "ruler drag still moves the playhead");
                    gesture (ruler, { arrange.secondsToX (1.0), 12.0f }, { arrange.secondsToX (2.0), 12.0f }, true);
                    const auto smokeLoopRange = document->getSettings().loopRange;
                    check (smokeLoopRange && std::abs (smokeLoopRange->startBeat - 2.0) < 0.01
                             && std::abs (smokeLoopRange->endBeat - 4.0) < 0.01,
                           "Shift-drag creates a one-bar cycle range");
                    view.getTransportBar().onCycleClicked();
                    check (document->getSettings().loopEnabled, "Cycle button enables the range");
                    view.getTransportBar().onCycleClicked();
                    check (! document->getSettings().loopEnabled, "Cycle button disables playback");
                    check (commands.invokeDirectly (AppController::undo, false) && document->getSettings().loopEnabled,
                           "undo Cycle off");
                    check (commands.invokeDirectly (AppController::undo, false)
                             && ! document->getSettings().loopEnabled
                             && ! document->getSettings().loopRange.has_value(),
                           "undo Cycle on and clears the smoke-test range");

                    editSession->setPositionSeconds (positionBeforeRuler);
                    arrange.setSelectedClipIds (selectionBeforeRuler);
                    controller->updateTransport();
                }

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
                    const auto steps = document->getCommandBus().getNumUndoSteps();
                    arrange.setSelectedClipId (clipId);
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

            // Audio dropped on an instrument track or a bus goes on a new
            // audio track (an instrument track would play it silently).
            // MP3 decoding itself runs on a background thread and is covered
            // by the engine tests (convertMp3ToWav); the smoke test has no
            // message loop to wait for it.
            {
                check (controller->addInstrumentTrack().wasOk(), "add instrument target for audio drop");
                const auto instrumentTrack = editSession->getAudioTracks().back().trackId;
                auto& arrange = view.getWorkspaces().getArrangeView();
                arrange.onFilesDropped ({ wav.getFullPathName() }, instrumentTrack, 0.0);
                check (editSession->getNumAudioTracks() == 2 && editSession->getAudioClips().size() == 1
                         && editSession->getAudioClips().front().trackId != instrumentTrack
                         && view.getStatusMessage().containsIgnoreCase ("instrument track"),
                       "dropping audio on an instrument track creates a new audio track with an explanation");
                check (editSession->measureOutputPeak (0.05, 0.2) > 0.05f, "instrument-track audio drop renders sound");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 1,
                       "undo instrument-track audio drop");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 0,
                       "undo temporary instrument track");

                check (controller->addBus().wasOk(), "add bus target for audio drop");
                const auto busTrack = editSession->getAudioTracks().back().trackId;
                arrange.onFilesDropped ({ wav.getFullPathName() }, busTrack, 0.0);
                check (editSession->getNumAudioTracks() == 2 && editSession->getAudioClips().size() == 1
                         && view.getStatusMessage().containsIgnoreCase ("bus"),
                       "dropping audio on a bus creates a new audio track with an explanation");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 1,
                       "undo bus audio drop");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 0,
                       "undo temporary bus");
            }

            // MIDI tempo-map import: an empty project adopts its first tempo
            // and meter in one undo step; a populated project keeps its tempo
            // and scales beats so rendered notes keep their original seconds.
            {
                auto writeTempoMidi = [] (const juce::File& target, double tempoBpm, bool changeTempo,
                                          int numerator, int denominator)
                {
                    juce::MidiFile midi;
                    midi.setTicksPerQuarterNote (480);
                    juce::MidiMessageSequence conductor, lead, drums;
                    conductor.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / tempoBpm)), 0);
                    conductor.addEvent (juce::MidiMessage::timeSignatureMetaEvent (numerator, denominator), 0);
                    lead.addEvent (juce::MidiMessage::textMetaEvent (3, "Lead"), 0);
                    if (changeTempo)
                        lead.addEvent (juce::MidiMessage::tempoMetaEvent (1000000), 480);  // tempo events may be on any track
                    lead.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 90), 0);
                    lead.addEvent (juce::MidiMessage::noteOff (1, 60), 480);
                    lead.addEvent (juce::MidiMessage::noteOn (1, 67, (juce::uint8) 100), 480);
                    lead.addEvent (juce::MidiMessage::noteOff (1, 67), 960);
                    drums.addEvent (juce::MidiMessage::noteOn (10, 36, (juce::uint8) 100), 0);
                    drums.addEvent (juce::MidiMessage::noteOff (10, 36), 48);
                    midi.addTrack (conductor);
                    midi.addTrack (lead);
                    midi.addTrack (drums);
                    juce::FileOutputStream out (target);
                    return out.openedOk() && midi.writeTo (out, 1);
                };

                const auto originalSettings = document->getSettings();
                const auto tempoMidi = getSmokeTestFolder().getChildFile ("tempo-change.mid");
                check (writeTempoMidi (tempoMidi, 90.0, true, 3, 4), "write tempo-change MIDI fixture");
                check (controller->importMidiFile (tempoMidi).wasOk(), "import tempo-change MIDI into an empty project");
                check (document->getSettings().tempoBpm == 90.0 && document->getSettings().timeSignature.numerator == 3
                         && document->getSettings().timeSignature.denominator == 4,
                       "empty MIDI import adopts the file tempo and meter");
                check (document->getCommandBus().getUndoDescription().rfind ("Import MIDI", 0) == 0
                         && editSession->getNumAudioTracks() == 2 && editSession->getMidiClips().size() == 2,
                       "tempo, meter and MIDI tracks share one undo step");
                bool foundTimedNote = false;
                bool foundDrumTrack = false;
                for (const auto& clipInfo : editSession->getMidiClips())
                    for (const auto& midiNote : clipInfo.notes)
                        if (midiNote.pitch == 67)
                            foundTimedNote = std::abs (midiNote.startBeat - 1.0) < 1.0e-6
                                          && std::abs (midiNote.lengthBeats - 1.5) < 1.0e-6;
                for (const auto& trackInfo : editSession->getAudioTracks())
                    foundDrumTrack = foundDrumTrack || (trackInfo.instrument && trackInfo.instrumentPreset == "Drum Kit");
                check (foundTimedNote && foundDrumTrack, "tempo map places notes in original seconds and channel 10 selects Drum Kit");
                check (editSession->measureOutputPeak (0.7, 0.8) > 0.05f, "tempo-mapped MIDI note renders at its original time");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 0
                         && document->getSettings() == originalSettings,
                       "one undo restores the empty project, tempo and meter");
                check (commands.invokeDirectly (AppController::redo, false) && document->getSettings().tempoBpm == 90.0
                         && editSession->measureOutputPeak (0.7, 0.8) > 0.05f,
                       "redo restores MIDI, tempo and sound");
                check (commands.invokeDirectly (AppController::undo, false), "return to the empty project after MIDI redo");

                const auto steadyMidi = getSmokeTestFolder().getChildFile ("steady-90.mid");
                check (writeTempoMidi (steadyMidi, 90.0, false, 2, 4), "write steady-tempo MIDI fixture");
                check (controller->importAudioFile (wav).wasOk(), "add existing audio content before MIDI import");
                const auto audioTrack = editSession->getAudioTracks().front().trackId;
                check (controller->setTrackMute (audioTrack, true).wasOk(), "mute audio to isolate MIDI render");
                const auto settingsBeforeSteadyMidi = document->getSettings();
                check (controller->importMidiFile (steadyMidi).wasOk(), "import MIDI into a populated project");
                check (document->getSettings() == settingsBeforeSteadyMidi && editSession->getNumAudioTracks() == 3,   // audio + lead + drums
                       "populated project keeps its tempo and meter");
                bool scaledNote = false;
                for (const auto& clipInfo : editSession->getMidiClips())
                    for (const auto& midiNote : clipInfo.notes)
                        if (midiNote.pitch == 67)
                            scaledNote = std::abs (midiNote.startBeat - 4.0 / 3.0) < 1.0e-5
                                      && std::abs (midiNote.lengthBeats - 4.0 / 3.0) < 1.0e-5;
                check (scaledNote && editSession->measureOutputPeak (0.68, 0.75) > 0.05f,
                       "MIDI beat scaling preserves note time when project tempo differs");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 1
                         && editSession->getMidiClips().empty() && document->getSettings() == settingsBeforeSteadyMidi,
                       "one undo removes the populated-project MIDI import only");
                check (commands.invokeDirectly (AppController::undo, false)
                         && ! editSession->getAudioTracks().front().muted, "undo the temporary audio mute");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 0,
                       "undo the existing audio clip");
            }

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
                       "double-click opens the piano roll");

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

                // The keyboard itself previews on press, switches notes when
                // dragged to another key, and stops on release.
                std::vector<int> previewedPitches;
                int previewStops = 0;
                const auto previewCallback = pianoRoll.onPreviewNote;
                const auto stopCallback = pianoRoll.onStopPreview;
                pianoRoll.onPreviewNote = [&] (int pitch, int velocity)
                {
                    previewedPitches.push_back (pitch);
                    if (previewCallback)
                        previewCallback (pitch, velocity);
                };
                pianoRoll.onStopPreview = [&]
                {
                    ++previewStops;
                    if (stopCallback)
                        stopCallback();
                };
                pianoRoll.centreOnPitch (63);
                auto& keyboard = pianoRoll.getKeyboardComponent();
                gesture (keyboard, { 20.0f, pianoRoll.pitchToY (60) + 7.0f },
                                   { 20.0f, pianoRoll.pitchToY (64) + 7.0f });
                check (previewedPitches.size() >= 2 && previewedPitches.front() == 60 && previewedPitches.back() == 64
                         && previewStops >= 2, "press and drag across piano keys previews pitches and release stops");
                pianoRoll.onPreviewNote = previewCallback;
                pianoRoll.onStopPreview = stopCallback;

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

                // M3e: copy and paste (Ctrl+C, Ctrl+V), cut (Ctrl+X), quantize strength and lengths.
                {
                    const auto clipNotes = pianoRoll.getContent().notes;
                    auto has = [&pianoRoll] (int pitch, double start)
                    {
                        for (const auto& n : pianoRoll.getContent().notes)
                            if (n.pitch == pitch && std::abs (n.startBeat - start) < 1.0e-6)
                                return true;
                        return false;
                    };
                    pianoRoll.setSelectedNotes ({ { 62, 0.5, 1.0, 100 } });
                    check (commands.invokeDirectly (AppController::copyNotesCommand, false)
                             && controller->getNoteClipboard().notes.size() == 1 && pianoRoll.getContent().notes == clipNotes,
                           "copy a note (Ctrl+C) changes nothing");
                    arrange.onPositionClicked (1.5);   // beat 3, inside the one-bar clip
                    check (commands.invokeDirectly (AppController::pasteNotesCommand, false)
                             && pianoRoll.getContent().notes.size() == clipNotes.size() + 1 && has (62, 3.0)
                             && pianoRoll.getSelectedNotes().size() == 1 && pianoRoll.getSelectedNotes()[0].startBeat == 3.0
                             && document->getCommandBus().getUndoDescription() == "Add Note",
                           "paste at the playback position (Ctrl+V), one undo step, pasted note selected");
                    check (commands.invokeDirectly (AppController::undo, false) && pianoRoll.getContent().notes == clipNotes, "undo paste");
                    arrange.onPositionClicked (0.0);

                    pianoRoll.setSelectedNotes ({ { 67, 2.0, 2.0, 100 } });
                    check (commands.invokeDirectly (AppController::cutNotesCommand, false)
                             && pianoRoll.getContent().notes.size() == clipNotes.size() - 1 && ! has (67, 2.0)
                             && controller->getNoteClipboard().notes.size() == 1 && controller->getNoteClipboard().notes[0].pitch == 67,
                           "cut a note (Ctrl+X)");
                    check (commands.invokeDirectly (AppController::undo, false) && pianoRoll.getContent().notes == clipNotes, "undo cut");

                    // 50% with lengths, grid 1 beat: start 0.5 -> 0.75 (halfway to 1), end 1.5 -> 1.75 (halfway to 2).
                    pianoRoll.setSelectedNotes ({ { 62, 0.5, 1.0, 100 } });
                    pianoRoll.setGridBeats (1.0);
                    pianoRoll.setQuantizeOptions (0.5, true);
                    check (std::abs (pianoRoll.getQuantizeStrength() - 0.5) < 1.0e-9 && pianoRoll.getQuantizeLengths(), "quantize options shown");
                    check (commands.invokeDirectly (AppController::quantizeNotesCommand, false) && has (62, 0.75)
                             && std::abs (pianoRoll.getContent().notes.at (0).lengthBeats - 1.0) < 1.0e-6,
                           "quantize at 50% with lengths");
                    check (commands.invokeDirectly (AppController::undo, false) && pianoRoll.getContent().notes == clipNotes,
                           "undo quantize with options");
                    pianoRoll.setQuantizeOptions (1.0, false);
                    pianoRoll.setGridBeats (0.25);
                }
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
                editSession->setPositionSeconds (0.0);   // leave later smoke steps at a known playhead
                // M3f: the MIDI keyboard plays the open clip's track; Transport > MIDI Keyboard picks the input.
                {
                    const auto inputs = editSession->getMidiInputs();
                    check (inputs.empty() || ! controller->getMidiKeyboardInput().empty(), "a MIDI keyboard input is chosen by default");
                    check (editSession->getLiveMidiTrack() == track, "the keyboard plays the open clip's instrument track");
                    const auto transportMenu = controller->getMenuForIndex (3, "Transport");
                    bool hasKeyboardMenu = false;
                    bool hasMetronomeCommand = false, hasCycleCommand = false;
                    for (juce::PopupMenu::MenuItemIterator it (transportMenu); it.next();)
                    {
                        hasKeyboardMenu = hasKeyboardMenu || it.getItem().text == "MIDI Keyboard";
                        hasMetronomeCommand = hasMetronomeCommand || it.getItem().text == "Metronome";
                        hasCycleCommand = hasCycleCommand || it.getItem().text == "Cycle";
                    }
                    check (hasKeyboardMenu && hasMetronomeCommand && hasCycleCommand,
                           "Transport menu index 3 has MIDI Keyboard, Metronome and Cycle");
                    const auto stepsBeforeKeyboard = document->getCommandBus().getNumUndoSteps();
                    controller->menuItemSelected (AppController::midiInputMenuBase, 0);
                    check (controller->getMidiKeyboardInput().empty(), "MIDI Keyboard > Off");
                    if (! inputs.empty())
                    {
                        controller->menuItemSelected (AppController::midiInputMenuBase + 1, 0);
                        check (controller->getMidiKeyboardInput() == inputs.front().id, "MIDI Keyboard > first input");
                    }
                    check (document->getCommandBus().getNumUndoSteps() == stepsBeforeKeyboard,
                           "choosing the keyboard is not a project change");
                }

                pianoRoll.setSelectedNotes ({ { 64, 1.0, 1.0, 100 } });
                check (commands.invokeDirectly (AppController::deleteClipCommand, false) && pianoRoll.getContent().notes.size() == 2
                         && arrange.getContent().clips.size() == 1, "Delete in Compose deletes the selected note, not the clip");

                const auto image = pianoRoll.createComponentSnapshot (pianoRoll.getLocalBounds());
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
                check (editSession->getLiveMidiTrack() == 0, "no instrument track: the keyboard plays nothing");
                check (commands.invokeDirectly (AppController::showArrange, false), "back to Arrange");
            }

            // M3g: tempo changes from the ruler's menu; clips stay on their bars; each change one undo step.
            {
                auto& arrange = view.getWorkspaces().getArrangeView();
                const auto steps = document->getCommandBus().getNumUndoSteps();
                check (commands.invokeDirectly (AppController::addInstrumentTrackCommand, false), "instrument track for tempo");
                const auto track = arrange.getContent().tracks.at (0).trackId;
                check (controller->createMidiClip (track, 8.0).wasOk(), "clip at bar 5 (8 s at 120 BPM)");
                const auto clip = controller->getOpenMidiClip();

                auto menuHas = [] (const juce::PopupMenu& menu, const juce::String& start)
                {
                    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
                        if (it.getItem().text.startsWith (start) && it.getItem().isEnabled)
                            return true;
                    return false;
                };
                check (menuHas (arrange.makeTempoMenu (8.1), "Add Tempo Change at Bar 5")
                         && ! menuHas (arrange.makeTempoMenu (1.0), "Add Tempo Change at Bar"), "ruler menu offers a tempo change from bar 2 on");

                check (controller->addTempoChange (8.0, 60.0).wasOk() && arrange.getContent().tempoChanges.size() == 1
                         && document->getCommandBus().getUndoDescription() == "Add Tempo Change", "add a tempo change at bar 3 (60 BPM)");
                check (std::abs (editSession->findMidiClip (clip)->startSeconds - 12.0) < 1.0e-6
                         && std::abs (arrange.getTempoMap().beatsToSeconds (16.0) - 12.0) < 1.0e-6, "the clip stays at bar 5, now at 12 s");
                if (auto shot = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_SCREENSHOT", {}); shot.isNotEmpty())
                {
                    const juce::File target (shot);
                    juce::FileOutputStream out (target.getSiblingFile (target.getFileNameWithoutExtension() + "-tempo.png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        juce::PNGImageFormat().writeImageToStream (arrange.createComponentSnapshot (arrange.getLocalBounds()), out);
                    }
                }
                check (menuHas (arrange.makeTempoMenu (4.0), "Change Tempo at Bar 3")
                         && menuHas (arrange.makeTempoMenu (4.0), "Delete Tempo Change at Bar 3"), "ruler menu on the marker: change, delete");
                check (controller->changeTempoChange (0, 240.0).wasOk()
                         && std::abs (editSession->findMidiClip (clip)->startSeconds - 6.0) < 1.0e-6, "change it to 240 BPM: the clip follows");
                check (controller->addTempoChange (8.0, 100.0).failed() && arrange.getContent().tempoChanges.size() == 1,
                       "a second change at the same bar is refused");
                check (controller->deleteTempoChange (0).wasOk() && arrange.getContent().tempoChanges.empty()
                         && std::abs (editSession->findMidiClip (clip)->startSeconds - 8.0) < 1.0e-6, "delete it: back to 8 s");
                check (commands.invokeDirectly (AppController::undo, false) && arrange.getContent().tempoChanges.size() == 1
                         && std::abs (editSession->findMidiClip (clip)->startSeconds - 6.0) < 1.0e-6, "undo the delete");

                check (document->getCommandBus().getNumUndoSteps() == steps + 4, "each tempo edit is one undo step");
                for (int i = 0; i < 4; ++i)
                    check (commands.invokeDirectly (AppController::undo, false), "undo tempo edits");
                check (editSession->getNumAudioTracks() == 0 && document->getSettings().tempoChanges.empty(), "undo back to no tempo changes");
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

                const auto image = mix.createComponentSnapshot (mix.getLocalBounds());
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

                panel.setRequestText (juce::String::fromUTF8 ("加两条乐器轨，然后把第二轨静音"));
                check (controller->previewAiRequest (panel.getRequestText()).wasOk() && panel.hasPreview()
                         && panel.getPreview().steps.size() == 3 && panel.getPreview().steps[2].checkedWhenRun
                         && editSession->getNumAudioTracks() == 0, "AI preview changes nothing");

                if (auto shot = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_SCREENSHOT", {}); shot.isNotEmpty())
                {
                    const juce::File target (shot);
                    const auto image = panel.createComponentSnapshot (panel.getLocalBounds());
                    juce::FileOutputStream out (target.getSiblingFile (target.getFileNameWithoutExtension() + "-ai.png"));
                    if (out.openedOk())
                    {
                        out.setPosition (0);
                        out.truncate();
                        juce::PNGImageFormat().writeImageToStream (image, out);
                    }
                }

                check (controller->applyAiChange().wasOk() && editSession->getNumAudioTracks() == 2
                         && editSession->getAudioTracks()[1].muted && editSession->getAudioTracks()[1].instrument
                         && ! panel.hasPreview(), "AI apply");
                check (document->getCommandBus().getNumUndoSteps() == steps + 1, "AI change is one undo step");
                check (controller->undoAiChange().wasOk() && editSession->getNumAudioTracks() == 0, "Undo AI change");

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
                if (! controller->isLocalModelAvailable())
                {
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
                }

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
                check (mcpReplies.size() == 1 && panel.hasPreview() && panel.getPreview().summary.contains ("Smoke Client")
                         && view.getWorkspaces().getCurrentWorkspace() == Workspace::aiStudio
                         && ! juce::exactlyEqual (document->getSettings().tempoBpm, 133.0), "MCP change waits in the panel");
                check (controller->applyAiChange().wasOk() && juce::exactlyEqual (document->getSettings().tempoBpm, 133.0)
                         && mcpReplies.size() == 2 && mcpReplies[1]["result"]["isError"] == false, "MCP change applied after Apply");
                check (controller->undoAiChange().wasOk() && juce::exactlyEqual (document->getSettings().tempoBpm, 120.0), "undo MCP change");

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

                const auto metronomeBeforeSmoke = editSession->getMetronomeSettings();
                controller->toggleMetronome();
                check (editSession->getMetronomeSettings().enabled != metronomeBeforeSmoke.enabled,
                       "toggle the metronome preference");
                controller->toggleMetronome();

                auto countInSettings = metronomeBeforeSmoke;
                countInSettings.enabled = false;
                countInSettings.countInOneBar = true;
                check (controller->setMetronomeSettings (countInSettings).wasOk()
                         && ! editSession->getMetronomeSettings().enabled
                         && editSession->getMetronomeSettings().countInOneBar,
                       "set one-bar count-in while the metronome is off");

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

                const auto positionBeforeCountInRecording = editSession->getPositionSeconds();
                editSession->setPositionSeconds (0.0);
                feed (0.2);
                const auto stepsBefore = document->getCommandBus().getNumUndoSteps();
                check (commands.invokeDirectly (AppController::recordToggle, false) && controller->isRecording()
                         && view.getTransportBar().isShowingRecording(), "start recording (R)");
                feed (3.0);   // one 2 s count-in at 120 BPM, followed by one second of recording
                controller->updateTransport();   // the timer must not stop a recording at the end of the content
                check (controller->isRecording(), "recording continues past the end");
                check (commands.invokeDirectly (AppController::recordToggle, false) && ! controller->isRecording()
                         && editSession->getAudioClips().size() == 1
                         && document->getCommandBus().getNumUndoSteps() == stepsBefore + 1, "stop recording adds one undoable clip");
                check (controller->setMetronomeSettings (metronomeBeforeSmoke).wasOk(), "restore metronome preferences after count-in smoke test");
                editSession->setPositionSeconds (positionBeforeCountInRecording);
                controller->updateTransport();
                const auto clips = editSession->getAudioClips();
                check (! clips.empty() && engine::fileFromUtf8 (clips[0].sourceFileUtf8).isAChildOf (recProject.getChildFile ("audio")),
                       "take recorded into the project's audio folder");
                check (! clips.empty() && clips[0].lengthSeconds > 0.5 && clips[0].lengthSeconds < 1.5,
                       "one-bar count-in completes before the recorded take begins");
                check (commands.invokeDirectly (AppController::undo, false) && editSession->getNumAudioTracks() == 0, "undo recording");
                check (commands.invokeDirectly (AppController::redo, false) && editSession->getNumAudioTracks() == 1, "redo recording");

                // Ctrl+S while recording: the take is kept and saved.
                check (controller->toggleRecording().wasOk(), "record again");
                feed (0.5);
                check (commands.invokeDirectly (AppController::saveProject, false) && ! controller->isRecording()
                         && editSession->getNumAudioTracks() == 2 && ! document->hasUnsavedChanges(), "save while recording keeps the take");

                // Ctrl+Z while recording: the take is added first, then that Undo removes it.
                check (controller->toggleRecording().wasOk(), "record before Undo");
                feed (0.5);
                check (commands.invokeDirectly (AppController::undo, false) && ! controller->isRecording()
                         && editSession->getNumAudioTracks() == 2 && document->getCommandBus().canRedo(), "undo while recording removes the new take");
                check (commands.invokeDirectly (AppController::redo, false) && editSession->getNumAudioTracks() == 3, "redo the take");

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
                             && editSession->getNumAudioTracks() == 3, "undo stops the recording and removes its take");
                    check (panel.isUndoEnabled() && controller->undoAiChange().wasOk()
                             && juce::exactlyEqual (document->getSettings().tempoBpm, 120.0), "Undo AI change after the recording");
                }


                // Quit/New/Open while recording: the take is kept, so the unsaved-changes question is asked.
                check (document->save().wasOk() && ! document->hasUnsavedChanges(), "saved before quit test");
                check (controller->toggleRecording().wasOk(), "record before quit");
                feed (0.5);
                check (controller->needsDiscardConfirmation() && ! controller->isRecording()
                         && editSession->getNumAudioTracks() == 4, "quit while recording stops, keeps the take and asks to save");

                // Open while recording (after the user chose not to save): recording stops, the project opens.
                check (controller->toggleRecording().wasOk(), "record before Open");
                feed (0.5);
                check (controller->openProjectFolder (recProject).wasOk() && ! controller->isRecording()
                         && editSession->getNumAudioTracks() == 3 && ! document->hasUnsavedChanges(), "Open while recording stops and opens the saved project");

                // New while recording (after the user chose not to save): recording stops, the project is empty.
                check (controller->toggleRecording().wasOk(), "record before New");
                feed (0.5);
                controller->startNewProject();
                check (! controller->isRecording() && editSession->getNumAudioTracks() == 0
                         && ! view.getTransportBar().isShowingRecording(), "New while recording stops and empties the project");
            }
            controller->startNewProject();

            check (document->execute (std::make_unique<project::SetTempoCommand> (document->getSettingsForCommands(), 128.0)).wasOk(), "set tempo");
            check (document->hasUnsavedChanges(), "dirty after edit");
            check (commands.invokeDirectly (AppController::undo, false), "invoke undo");
            check (document->getSettings() == project::ProjectSettings {} && ! document->hasUnsavedChanges(), "undo restores tempo");

            juce::String report;
            for (auto& f : failures)
                report << "AURORA smoke test: FAILED " << f << "\n";
            report << (failures.isEmpty() ? "AURORA smoke test: PASS" : "AURORA smoke test: FAIL");
            juce::Logger::writeToLog (report);

            // A Windows GUI app has no console: CI reads the result from this file.
            if (const auto logPath = juce::SystemStats::getEnvironmentVariable ("AURORA_SMOKE_LOG", {}); logPath.isNotEmpty())
                (void) juce::File (logPath).replaceWithText (report + "\n");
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
    juce::File smokeTestFolder;
    std::unique_ptr<project::Autosave> autosave;
    juce::InterProcessLock autosaveLock { "AURORA-autosave" };
};

} // namespace aurora::desktop

START_JUCE_APPLICATION (aurora::desktop::AuroraApplication)
