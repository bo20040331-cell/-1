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

    recordButton.setTooltip ("Record / Stop recording (R)");
    recordButton.setClickingTogglesState (false);
    recordButton.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffe05050));
    recordButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffc03030));
    recordButton.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    recordButton.onClick = [this] { if (onRecordClicked) onRecordClicked(); };
    addAndMakeVisible (recordButton);

    metronomeButton.setTooltip ("Toggle metronome (K)");
    metronomeButton.onClick = [this] { if (onMetronomeClicked) onMetronomeClicked(); };
    addAndMakeVisible (metronomeButton);

    cycleButton.setTooltip ("Toggle cycle playback (C)");
    cycleButton.onClick = [this] { if (onCycleClicked) onCycleClicked(); };
    addAndMakeVisible (cycleButton);

    for (auto* caption : { &tempoCaption, &timeSigCaption, &masterCaption })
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

    // Range must match EditSession::minMasterVolumeDb / maxMasterVolumeDb.
    masterVolume.setRange (-60.0, 6.0, 0.1);
    masterVolume.setSkewFactorFromMidPoint (-12.0);   // more room near 0 dB
    masterVolume.setDoubleClickReturnValue (true, 0.0);
    masterVolume.setTextValueSuffix (" dB");
    masterVolume.setNumDecimalPlacesToDisplay (1);
    masterVolume.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 22);
    masterVolume.setTooltip ("Master volume (double-click: back to 0 dB)");
    masterVolume.setValue (0.0, juce::dontSendNotification);
    masterVolume.setColour (juce::Slider::thumbColourId, theme::accent);
    masterVolume.onDragStart = [this] { if (onMasterVolumeDragStarted) onMasterVolumeDragStarted(); };
    masterVolume.onValueChange = [this] { if (onMasterVolumeChanged) onMasterVolumeChanged ((float) masterVolume.getValue()); };
    masterVolume.onDragEnd = [this] { if (onMasterVolumeDragEnded) onMasterVolumeDragEnded(); };
    addAndMakeVisible (masterVolume);
}

void TransportBar::setMasterVolumeDb (float db)
{
    masterVolume.setValue (db, juce::dontSendNotification);
}

void TransportBar::setPlaying (bool playing)
{
    playStopButton.setButtonText (playing ? "Stop" : "Play");
    playStopButton.setToggleState (playing, juce::dontSendNotification);
}

void TransportBar::setRecording (bool recording)
{
    recordButton.setButtonText (recording ? "Stop Rec" : "Rec");
    recordButton.setToggleState (recording, juce::dontSendNotification);
}

void TransportBar::setMetronomeEnabled (bool enabled)
{
    metronomeButton.setToggleState (enabled, juce::dontSendNotification);
}

void TransportBar::setCycleEnabled (bool enabled)
{
    cycleButton.setToggleState (enabled, juce::dontSendNotification);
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
    area.removeFromLeft (6);
    recordButton.setBounds (area.removeFromLeft (80));
    area.removeFromLeft (12);
    metronomeButton.setBounds (area.removeFromLeft (64));
    area.removeFromLeft (4);
    cycleButton.setBounds (area.removeFromLeft (64));
    area.removeFromLeft (8);
    positionValue.setBounds (area.removeFromLeft (120));
    area.removeFromLeft (12);

    tempoCaption.setBounds (area.removeFromLeft (40));
    tempoValue.setBounds (area.removeFromLeft (80));
    area.removeFromLeft (16);

    timeSigCaption.setBounds (area.removeFromLeft (44));
    timeSigValue.setBounds (area.removeFromLeft (60));
    area.removeFromLeft (16);

    masterCaption.setBounds (area.removeFromLeft (60));
    masterVolume.setBounds (area.removeFromLeft (220));
}

} // namespace aurora::desktop
