// SPDX-License-Identifier: AGPL-3.0-only
#include "MainWindow.h"
#include "MainComponent.h"
#include "Theme.h"

namespace aurora::desktop
{
namespace
{
    juce::PropertiesFile::Options windowSettingsOptions()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "Assistant"; // share the existing Assistant.settings properties file
       #if JUCE_LINUX
        o.folderName = ".config/AURORA";
       #else
        o.folderName = "AURORA";
       #endif
        o.filenameSuffix = "settings";
        o.osxLibrarySubFolder = "Application Support";
        return o;
    }
}

MainWindow::MainWindow (const juce::String& title, std::unique_ptr<juce::Component> content, bool shouldPersistState)
    : DocumentWindow (title, theme::statusBar, DocumentWindow::allButtons)
    , persistState (shouldPersistState)
{
    setUsingNativeTitleBar (true);
    setContentOwned (content.release(), true);
    if (persistState)
    {
        juce::PropertiesFile settings (windowSettingsOptions());
        if (auto* main = dynamic_cast<MainComponent*> (getContentComponent()))
            main->getWorkspaces().setRememberedPanelHeight (settings.getIntValue ("bottomPanelHeight", 300));
    }
    setResizable (true, true);
    setResizeLimits (800, 500, 10000, 10000);
    centreWithSize (getWidth(), getHeight());
    if (persistState)
    {
        juce::PropertiesFile settings (windowSettingsOptions());
        const auto state = settings.getValue ("mainWindowState");
        if (state.isNotEmpty())
        {
            restoreWindowStateFromString (state);
            const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            if (display != nullptr && ! display->userArea.isEmpty())
            {
                const auto area = display->userArea;
                auto bounds = getBounds();
                const int minWidth = juce::jmin (800, area.getWidth());
                const int minHeight = juce::jmin (500, area.getHeight());
                const int w = juce::jlimit (minWidth, area.getWidth(), bounds.getWidth());
                const int h = juce::jlimit (minHeight, area.getHeight(), bounds.getHeight());
                bounds.setSize (w, h);
                bounds.setPosition (juce::jlimit (area.getX(), area.getRight() - w, bounds.getX()),
                                    juce::jlimit (area.getY(), area.getBottom() - h, bounds.getY()));
                setBounds (bounds);
            }
        }
    }
    setVisible (true);
}

void MainWindow::closeButtonPressed()
{
    juce::JUCEApplication::getInstance()->systemRequestedQuit();
}

MainWindow::~MainWindow()
{
    if (! persistState) return;
    juce::PropertiesFile settings (windowSettingsOptions());
    settings.setValue ("mainWindowState", getWindowStateAsString());
    if (auto* main = dynamic_cast<MainComponent*> (getContentComponent()))
        settings.setValue ("bottomPanelHeight", main->getWorkspaces().getRememberedPanelHeight());
    settings.saveIfNeeded();
}

} // namespace aurora::desktop
