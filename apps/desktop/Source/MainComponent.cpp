// SPDX-License-Identifier: AGPL-3.0-only
#include "MainComponent.h"

namespace aurora::desktop
{

namespace colours
{
    const juce::Colour background { 0xff15171c };
    const juce::Colour statusBar  { 0xff0e0f13 };
    const juce::Colour title      { 0xffe8ecf4 };
    const juce::Colour accent     { 0xff6fd3c7 };
    const juce::Colour dimText    { 0xff8a93a6 };
}

MainComponent::MainComponent (juce::String status)
    : statusText (std::move (status))
{
    setSize (1280, 800);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);

    auto content = getLocalBounds().withTrimmedBottom (statusBarArea.getHeight());

    g.setColour (colours::title);
    g.setFont (juce::FontOptions (48.0f, juce::Font::bold));
    g.drawText ("AURORA", content.withTrimmedBottom (40), juce::Justification::centred);

    g.setColour (colours::accent);
    g.setFont (juce::FontOptions (16.0f));
    g.drawText ("AI-native Digital Audio Workstation", content.withTrimmedTop (60),
                juce::Justification::centred);

    g.setColour (colours::statusBar);
    g.fillRect (statusBarArea);

    g.setColour (colours::dimText);
    g.setFont (juce::FontOptions (13.0f));
    g.drawText (statusText, statusBarArea.reduced (10, 0), juce::Justification::centredLeft);
}

void MainComponent::resized()
{
    statusBarArea = getLocalBounds().removeFromBottom (26);
}

} // namespace aurora::desktop
