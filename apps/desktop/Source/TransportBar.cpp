// SPDX-License-Identifier: AGPL-3.0-only
#include "TransportBar.h"

#include "Theme.h"

namespace aurora::desktop
{

TransportBar::TransportBar()
{
    homeButton.setTooltip (juce::String::fromUTF8 ("回开始画面（专案会留着）"));
    homeButton.setColour (juce::TextButton::buttonColourId, theme::button);
    homeButton.setColour (juce::TextButton::textColourOffId, theme::text);
    homeButton.onClick = [this] { if (onHomeClicked) onHomeClicked(); };
    addAndMakeVisible (homeButton);

    stopButton.setTooltip ("Stop and return to the transport start");
    stopButton.setColour (juce::TextButton::textColourOffId, theme::stopped);
    stopButton.setColour (juce::TextButton::buttonColourId, theme::button);
    stopButton.setColour (juce::TextButton::buttonOnColourId, theme::buttonPressed);
    stopButton.onClick = [this] { if (onStopClicked) onStopClicked(); };
    addAndMakeVisible (stopButton);

    playButton.setTooltip ("Play / Pause (Space)");
    playButton.setColour (juce::TextButton::textColourOffId, theme::playing);
    playButton.setColour (juce::TextButton::textColourOnId, theme::text);
    playButton.setColour (juce::TextButton::buttonColourId, theme::button);
    playButton.setColour (juce::TextButton::buttonOnColourId, theme::playingActive);
    playButton.onClick = [this] { if (onPlayClicked) onPlayClicked(); };
    addAndMakeVisible (playButton);

    recordButton.setTooltip ("Record / Pause recording (R)");
    recordButton.setClickingTogglesState (false);
    recordButton.setColour (juce::TextButton::textColourOffId, theme::record);
    recordButton.setColour (juce::TextButton::buttonColourId, theme::button);
    recordButton.setColour (juce::TextButton::buttonOnColourId, theme::recordActive);
    recordButton.setColour (juce::TextButton::textColourOnId, theme::text);
    recordButton.onClick = [this] { if (onRecordClicked) onRecordClicked(); };
    addAndMakeVisible (recordButton);

    for (auto* caption : { &tempoCaption, &timeSigCaption, &masterCaption })
    {
        caption->setFont (juce::FontOptions (11.0f));
        caption->setColour (juce::Label::textColourId, theme::dimText);
        caption->setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (*caption);
    }

    tempoValue.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    tempoValue.setEditable (false, true, false);   // double-click to edit
    tempoValue.setTooltip ("Double-click to change the tempo");
    tempoValue.onTextChange = [this] { if (onTempoEdited) onTempoEdited (tempoValue.getText()); };
    addAndMakeVisible (tempoValue);

    timeSigValue.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    addAndMakeVisible (timeSigValue);

    positionValue.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::bold));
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
    masterVolume.setColour (juce::Slider::thumbColourId, theme::wineSoft);
    masterVolume.onDragStart = [this] { if (onMasterVolumeDragStarted) onMasterVolumeDragStarted(); };
    masterVolume.onValueChange = [this] { if (onMasterVolumeChanged) onMasterVolumeChanged ((float) masterVolume.getValue()); };
    masterVolume.onDragEnd = [this] { if (onMasterVolumeDragEnded) onMasterVolumeDragEnded(); };
    addAndMakeVisible (masterVolume);

    assistantOrbButton.setTooltip (juce::String::fromUTF8 ("显示或隐藏助手小球"));
    assistantOrbButton.setColour (juce::TextButton::buttonColourId, theme::controlStrip);
    assistantOrbButton.setColour (juce::TextButton::textColourOffId, theme::orbLavender);
    assistantOrbButton.onClick = [this] { if (onAssistantOrbClicked) onAssistantOrbClicked(); };
    addAndMakeVisible (assistantOrbButton);
    mixerButton.setTooltip ("Mixer (X)");
    mixerButton.setColour (juce::TextButton::buttonColourId, theme::button);
    mixerButton.setColour (juce::TextButton::buttonOnColourId, theme::wine);
    mixerButton.setColour (juce::TextButton::textColourOffId, theme::text);
    mixerButton.onClick = [this] { if (onMixerClicked) onMixerClicked(); };
    addAndMakeVisible (mixerButton);
}

void TransportBar::setMasterVolumeDb (float db)
{
    masterVolume.setValue (db, juce::dontSendNotification);
}

void TransportBar::setPlaying (bool playing)
{
    playButton.setToggleState (playing, juce::dontSendNotification);
}

void TransportBar::setRecording (bool recording)
{
    recordButton.setToggleState (recording, juce::dontSendNotification);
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
    g.setGradientFill (juce::ColourGradient (theme::controlStrip, 0.0f, 0.0f,
                                             theme::controlStripBottom, 0.0f, (float) getHeight(), false));
    g.fillAll();
    g.setColour (theme::outline);
    g.drawHorizontalLine (getHeight() - 1, 0.0f, (float) getWidth());

    auto controls = juce::Rectangle<int> (8 + homeWidth, 8, 132, 40);
    g.setColour (theme::background);
    g.fillRoundedRectangle (controls.toFloat(), 8.0f);
    g.setColour (theme::outline);
    g.drawRoundedRectangle (controls.toFloat().reduced (0.5f), 8.0f, 1.0f);
}

void TransportBar::resized()
{
    auto area = getLocalBounds().reduced (8);
    // The right side first, so a narrow window shortens the fader, not the buttons.
    assistantOrbButton.setBounds (area.removeFromRight (40).withHeight (36).withY (10));
    area.removeFromRight (8);
    mixerButton.setBounds (area.removeFromRight (100).withHeight (36).withY (10));
    area.removeFromRight (8);

    homeButton.setBounds (area.removeFromLeft (homeWidth).withTrimmedRight (8));
    auto controls = area.removeFromLeft (132); // joined transport controls
    for (auto* b : { &recordButton, &playButton, &stopButton })
        b->setBounds (controls.removeFromLeft (44));
    area.removeFromLeft (12);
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
