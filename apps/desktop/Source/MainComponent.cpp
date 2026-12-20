// SPDX-License-Identifier: AGPL-3.0-only
#include "MainComponent.h"

#include "Theme.h"

namespace aurora::desktop
{

MainComponent::MainComponent (juce::String status)
    : buildStatus (std::move (status))
{
    addAndMakeVisible (transportBar);
    addAndMakeVisible (workspaces);
    setWantsKeyboardFocus (true);
    setSize (1280, 800);
}

void MainComponent::setBuildStatus (const juce::String& status)
{
    if (status == buildStatus)
        return;
    buildStatus = status;
    repaint (statusBarArea);
}

void MainComponent::showStatusMessage (const juce::String& message, bool isError)
{
    statusMessage = message;
    statusIsError = isError;
    repaint (statusBarArea);
}

void MainComponent::setPlaytestAutoApproveBannerVisible (bool visible)
{
    playtestAutoApproveBannerVisible = visible;
    repaint();
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);

    if (playtestAutoApproveBannerVisible)
    {
        auto banner = getLocalBounds().removeFromTop (34);
        g.setColour (juce::Colour (0xffa83d18));
        g.fillRect (banner);
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
        g.drawText (juce::String::fromUTF8 ("试玩自动确认已开启"), banner, juce::Justification::centred, false);
    }

    g.setColour (theme::statusBar);
    g.fillRect (statusBarArea);

    auto text = statusBarArea.reduced (10, 0);
    g.setFont (juce::FontOptions (13.0f));

    g.setColour (statusIsError ? theme::error : theme::text);
    g.drawText (statusMessage, text.removeFromRight (text.getWidth() / 2), juce::Justification::centredRight, true);

    g.setColour (theme::dimText);
    g.drawText (buildStatus, text, juce::Justification::centredLeft, true);
}

void MainComponent::resized()
{
    auto area = getLocalBounds();
    statusBarArea = area.removeFromBottom (26);
    if (playtestAutoApproveBannerVisible)
        area.removeFromTop (34);
    transportBar.setBounds (area.removeFromTop (56));
    workspaces.setBounds (area);
}

} // namespace aurora::desktop
