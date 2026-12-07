// SPDX-License-Identifier: AGPL-3.0-only
#include "AppController.h"
#include "EngineHost.h"
#include "MainComponent.h"
#include "MainWindow.h"
#include "SmokeTest.h"
#include "Theme.h"

#include "aurora/core/BuildInfo.h"
#include "aurora/project/ProjectCommands.h"
#include "aurora/project/ProjectDocument.h"

#include <juce_gui_basics/juce_gui_basics.h>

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
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);

        engineHost = std::make_unique<EngineHost>();
        document = std::make_unique<project::ProjectDocument>();

        const auto status = juce::String (core::describeBuild (core::getBuildInfo()))
                          + "  |  Audio: " + engineHost->describeAudioDevice();

        auto content = std::make_unique<MainComponent> (status);
        auto& mainComponent = *content;
        controller = std::make_unique<AppController> (*document, mainComponent);

        mainWindow = std::make_unique<MainWindow> (controller->getWindowTitle(), std::move (content));
        controller->onTitleChanged = [this] (const juce::String& title) { if (mainWindow) mainWindow->setName (title); };

       #if JUCE_MAC
        juce::MenuBarModel::setMacMainMenu (controller.get());
       #else
        mainWindow->setMenuBar (controller.get());
       #endif

        mainComponent.grabKeyboardFocus();   // so shortcuts work right away

        if (SmokeTest::isRequested (commandLine))
            startSmokeTest (status, mainComponent);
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

        controller.reset();   // refers to the window content and the document
        mainWindow.reset();
        document.reset();
        engineHost.reset();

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
    /** Exercises the main UI paths through the same commands a user triggers,
        then quits with exit code 0 (pass) or 1 (fail). See SmokeTest.h. */
    void startSmokeTest (const juce::String& status, MainComponent& view)
    {
        juce::Logger::writeToLog ("AURORA smoke test: started. " + status);

        smokeTest = std::make_unique<SmokeTest> (2000, [this, &view]
        {
            auto& commands = controller->getCommandManager();
            juce::StringArray failures;
            auto check = [&failures] (bool ok, const char* what) { if (! ok) failures.add (what); };

            check (mainWindow != nullptr && mainWindow->isVisible(), "window visible");

            check (commands.invokeDirectly (AppController::showMix, false), "invoke showMix");
            check (view.getWorkspaces().getCurrentWorkspace() == Workspace::mix, "Mix workspace shown");

            check (commands.invokeDirectly (AppController::playStop, false) && controller->isPlaying(), "play");
            check (commands.invokeDirectly (AppController::playStop, false) && ! controller->isPlaying(), "stop");

            check (document->execute (std::make_unique<project::SetTempoCommand> (document->getSettingsForCommands(), 128.0)).wasOk(), "set tempo");
            check (document->hasUnsavedChanges(), "dirty after edit");
            check (commands.invokeDirectly (AppController::undo, false), "invoke undo");
            check (document->getSettings() == project::ProjectSettings {} && ! document->hasUnsavedChanges(), "undo restores tempo");

            for (auto& f : failures)
                juce::Logger::writeToLog ("AURORA smoke test: FAILED " + f);

            juce::Logger::writeToLog (failures.isEmpty() ? "AURORA smoke test: PASS" : "AURORA smoke test: FAIL");
            setApplicationReturnValue (failures.isEmpty() ? 0 : 1);
            quit();
        });
    }

    theme::AuroraLookAndFeel lookAndFeel;
    std::unique_ptr<EngineHost> engineHost;
    std::unique_ptr<project::ProjectDocument> document;
    std::unique_ptr<MainWindow> mainWindow;
    std::unique_ptr<AppController> controller;
    std::unique_ptr<SmokeTest> smokeTest;
};

} // namespace aurora::desktop

START_JUCE_APPLICATION (aurora::desktop::AuroraApplication)
