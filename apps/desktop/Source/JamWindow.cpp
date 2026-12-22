// SPDX-License-Identifier: AGPL-3.0-only
#include "JamWindow.h"

#include "Theme.h"
#include "aurora/engine/JamSession.h"

namespace aurora::desktop
{

class JamWindow::Content final : public juce::Component,
                                 private juce::Timer
{
public:
    explicit Content (juce::AudioDeviceManager& manager) : devices (manager), session (manager)
    {
        for (auto* label : { &headphones, &brain, &state, &detail, &inputLabel, &delayLabel, &volumeLabel })
        {
            addAndMakeVisible (label);
            label->setColour (juce::Label::textColourId, theme::text);
        }
        headphones.setText ("Use headphones. Otherwise the input hears the drums and the beat gets lost.", juce::dontSendNotification);
        headphones.setColour (juce::Label::textColourId, theme::recordingText);
        brain.setText ("Test version with a FAKE brain: it keeps your counted speed and does not follow the guitar yet.", juce::dontSendNotification);
        brain.setColour (juce::Label::textColourId, theme::dimText);
        for (auto* label : { &headphones, &brain })
            label->setMinimumHorizontalScale (1.0f);
        state.setFont (juce::FontOptions (20.0f, juce::Font::bold));
        state.setJustificationType (juce::Justification::centred);
        detail.setJustificationType (juce::Justification::centred);

        inputLabel.setText ("Guitar input", juce::dontSendNotification);
        delayLabel.setText ("Drums late: move right (ms)", juce::dontSendNotification);
        volumeLabel.setText ("Drum volume", juce::dontSendNotification);

        for (auto* child : std::initializer_list<juce::Component*> { &inputBox, &delay, &volume, &startStop, &tap })
            addAndMakeVisible (child);
        delay.setRange (-150.0, 150.0, 1.0);
        delay.setValue (0.0, juce::dontSendNotification);
        delay.onValueChange = [this] { session.setUserDelay (delay.getValue() / 1000.0); };
        volume.setRange (0.0, 1.0, 0.01);
        volume.setValue (0.8, juce::dontSendNotification);
        volume.onValueChange = [this] { session.setDrumGain ((float) volume.getValue()); };

        startStop.onClick = [this] { toggle(); };
        tap.onClick = [this] { session.tap(); };
        // Space and Return stay with AURORA's transport.
        for (auto* button : { &startStop, &tap })
            button->setWantsKeyboardFocus (false);

        refreshInputs();
        show ("Press Start", {});
        setSize (520, 380);
    }

    bool isRunning() const   { return session.isRunning(); }

    void toggle()
    {
        if (session.isRunning())
            stop();
        else
            start();
    }

    void stop()
    {
        stopTimer();
        session.stop();
        startStop.setButtonText ("Start");
        tap.setEnabled (false);
        inputBox.setEnabled (true);
        show ("Stopped", {});
    }

    void paint (juce::Graphics& g) override   { g.fillAll (theme::panel); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (16);
        headphones.setBounds (area.removeFromTop (24));
        brain.setBounds (area.removeFromTop (40));
        area.removeFromTop (8);
        state.setBounds (area.removeFromTop (36));
        detail.setBounds (area.removeFromTop (24));
        area.removeFromTop (12);
        const auto row = [&area] (juce::Label& label, juce::Component& control)
        {
            auto line = area.removeFromTop (30);
            label.setBounds (line.removeFromLeft (190));
            control.setBounds (line);
            area.removeFromTop (6);
        };
        row (inputLabel, inputBox);
        row (delayLabel, delay);
        row (volumeLabel, volume);
        area.removeFromTop (8);
        auto buttons = area.removeFromTop (40);
        startStop.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (4, 0));
        tap.setBounds (buttons.reduced (4, 0));
    }

    void refreshInputs()
    {
        const auto previous = inputBox.getSelectedId();
        inputBox.clear (juce::dontSendNotification);
        if (auto* device = devices.getCurrentAudioDevice())
        {
            const auto names = device->getInputChannelNames();
            const auto active = device->getActiveInputChannels();
            for (int i = 0; i < names.size(); ++i)
                if (active[i])
                    inputBox.addItem (names[i], inputBox.getNumItems() + 1);
        }
        inputBox.setTextWhenNothingSelected ("(none: turn one on in File > Audio Settings)");
        inputBox.setSelectedId (previous > 0 && previous <= inputBox.getNumItems() ? previous : 1, juce::dontSendNotification);
    }

private:
    void start()
    {
        refreshInputs();
        const auto result = session.start ([] (double rate) { return std::make_unique<jam::FakeBeatSource> (rate); },
                                           inputBox.getSelectedId() - 1);
        if (result.failed())
        {
            show ("Could not start", juce::String::fromUTF8 (result.getError().c_str()));
            return;
        }
        startStop.setButtonText ("Stop");
        tap.setEnabled (true);
        inputBox.setEnabled (false);
        startTimerHz (15);
    }

    void timerCallback() override
    {
        if (! session.isRunning())
        {
            stop();
            show ("Stopped", "The audio device stopped or changed. Press Start again");
            return;
        }

        const auto s = session.getStatus();
        const auto level = s.inputPeak > 0.98f ? "Input too loud"
                         : s.inputPeak > 0.01f ? "Input OK" : "No sound from the input";
        if (s.beatsPlayed == 0)
            show ("Count in: " + juce::String (s.tapsHeard) + " of 4",
                  juce::String (level) + ". Strum four even beats, or click Tap");
        else
            show (juce::String (s.bpm, 0) + " BPM",
                  "Beat " + juce::String (s.beatsPlayed) + ", device delay "
                    + juce::String (juce::roundToInt (session.getDeviceDelay() * 1000.0)) + " ms"
                    + (s.brainLost ? ". The brain could not keep up: counting alone" : ""));
    }

    void show (const juce::String& big, const juce::String& small)
    {
        state.setText (big, juce::dontSendNotification);
        detail.setText (small, juce::dontSendNotification);
    }

    juce::AudioDeviceManager& devices;
    engine::JamSession session;
    juce::Label headphones, brain, state, detail, inputLabel, delayLabel, volumeLabel;
    juce::ComboBox inputBox;
    juce::Slider delay { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight },
                 volume { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    juce::TextButton startStop { "Start" }, tap { "Tap" };
};

//==============================================================================
JamWindow::JamWindow (juce::AudioDeviceManager& manager, juce::Component* centreAround)
    : DocumentWindow ("Jam with Drums (Experimental)", theme::panel, DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (manager), true);
    setResizable (false, false);
    centreAroundComponent (centreAround, getWidth(), getHeight());
}

JamWindow::~JamWindow() = default;

void JamWindow::closeButtonPressed()
{
    static_cast<Content*> (getContentComponent())->stop();
    setVisible (false);
}

bool JamWindow::startOrStop()
{
    auto* content = static_cast<Content*> (getContentComponent());
    const bool wasRunning = content->isRunning();
    content->toggle();
    return content->isRunning() != wasRunning;
}

bool JamWindow::isJamming() const
{
    return static_cast<const Content*> (getContentComponent())->isRunning();
}

} // namespace aurora::desktop
