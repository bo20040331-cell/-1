// SPDX-License-Identifier: AGPL-3.0-only
#include "TransportBar.h"

#include "Theme.h"

namespace aurora::desktop
{

TransportBar::TransportBar()
{
    playStopButton.setTooltip ("Play / Stop (Space)");
    playStopButton.onClick = [this] { if (onPlayStopClicked) onPlayStopClicked(); };
    addAndMakeVisible (playStopButton);

    for (auto* caption : { &tempoCaption, &timeSigCaption })
    {
        caption->setFont (juce::FontOptions (11.0f));
        caption->setColour (juce::Label::textColourId, theme::dimText);
        caption->setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (*caption);
    }

    tempoValue.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    tempoValue.setEditable (false, true, false);   // double-click to edit
    tempoValue.setTooltip ("Double-click to change the tempo");
    tempoValue.onTextChange = [this] { if (onTempoEdited) onTempoEdited (tempoValue.getText()); };
    addAndMakeVisible (tempoValue);

    timeSigValue.setFont (juce::FontOptions (20.0f, juce::Font::bold));
    addAndMakeVisible (timeSigValue);

    positionValue.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 20.0f, juce::Font::bold));
    positionValue.setColour (juce::Label::textColourId, theme::accent);
    positionValue.setJustificationType (juce::Justification::centred);
    positionValue.setTooltip ("Playback position (minutes:seconds)");
    positionValue.setText ("0:00.000", juce::dontSendNotification);
    addAndMakeVisible (positionValue);
}

void TransportBar::setPlaying (bool playing)
{
    playStopButton.setButtonText (playing ? "Stop" : "Play");
    playStopButton.setToggleState (playing, juce::dontSendNotification);
}

void TransportBar::setTempoText (const juce::String& bpm)
{
    tempoValue.setText (bpm, juce::dontSendNotification);
}

void TransportBar::setTimeSignatureText (const juce::String& ts)
{
    timeSigValue.setText (ts, juce::dontSendNotification);
}

void TransportBar::setPositionText (const juce::String& text)
{
    positionValue.setText (text, juce::dontSendNotification);
}

void TransportBar::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
    g.setColour (theme::outline);
    g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());

    g.setColour (theme::text);
    g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    g.drawText ("AURORA", getLocalBounds().removeFromLeft (120).withTrimmedLeft (14), juce::Justification::centredLeft);
}

void TransportBar::resized()
{
    auto area = getLocalBounds().reduced (8);
    area.removeFromLeft (120);   // brand

    playStopButton.setBounds (area.removeFromLeft (80));
    area.removeFromLeft (12);
    positionValue.setBounds (area.removeFromLeft (120));
    area.removeFromLeft (12);

    tempoCaption.setBounds (area.removeFromLeft (40));
    tempoValue.setBounds (area.removeFromLeft (80));
    area.removeFromLeft (16);

    timeSigCaption.setBounds (area.removeFromLeft (44));
    timeSigValue.setBounds (area.removeFromLeft (60));
}

} // namespace aurora::desktop
