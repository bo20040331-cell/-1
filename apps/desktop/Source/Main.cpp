// SPDX-License-Identifier: AGPL-3.0-only
#include "EngineHost.h"
#include "MainComponent.h"
#include "MainWindow.h"
#include "SmokeTest.h"

#include "aurora/core/BuildInfo.h"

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
        const auto& buildInfo = core::getBuildInfo();

        engineHost = std::make_unique<EngineHost>();

        const auto status = juce::String (core::describeBuild (buildInfo))
                          + "  |  Audio: " + engineHost->describeAudioDevice();

        mainWindow = std::make_unique<MainWindow> (core::makeWindowTitle (buildInfo),
                                                   std::make_unique<MainComponent> (status));

        if (SmokeTest::isRequested (commandLine))
        {
            juce::Logger::writeToLog ("AURORA smoke test: started. " + status);

            smokeTest = std::make_unique<SmokeTest> (2000, [this]
            {
                const bool ok = mainWindow != nullptr && mainWindow->isVisible();
                juce::Logger::writeToLog (ok ? "AURORA smoke test: PASS" : "AURORA smoke test: FAIL");
                setApplicationReturnValue (ok ? 0 : 1);
                quit();
            });
        }
    }

    void shutdown() override
    {
        smokeTest.reset();
        mainWindow.reset();   // UI first: it may refer to the engine in later milestones
        engineHost.reset();
    }

    void systemRequestedQuit() override { quit(); }

    void anotherInstanceStarted (const juce::String&) override {}

private:
    std::unique_ptr<EngineHost> engineHost;
    std::unique_ptr<MainWindow> mainWindow;
    std::unique_ptr<SmokeTest>  smokeTest;
};

} // namespace aurora::desktop

START_JUCE_APPLICATION (aurora::desktop::AuroraApplication)
