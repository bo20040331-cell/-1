// SPDX-License-Identifier: AGPL-3.0-only
#include "MainWindow.h"

namespace aurora::desktop
{

MainWindow::MainWindow (const juce::String& title, std::unique_ptr<juce::Component> content)
    : DocumentWindow (title, juce::Colour (0xff15171c), DocumentWindow::allButtons)
{
    setUsingNativeTitleBar (true);
    setContentOwned (content.release(), true);
    setResizable (true, true);
    setResizeLimits (800, 500, 10000, 10000);
    centreWithSize (getWidth(), getHeight());
    setVisible (true);
}

void MainWindow::closeButtonPressed()
{
    juce::JUCEApplication::getInstance()->systemRequestedQuit();
}

} // namespace aurora::desktop
