// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "AgentPlanets.h"
#include "MidiBandOutput.h"
#include "ParticleOrb.h"
#include "aurora/jam/LightInstrument.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <deque>
#include <functional>
#include <memory>

namespace aurora::desktop
{
/** The light instrument's own page: nothing but the sky. The higher the hand, the
    higher the note; what is heard is a ribbon of light. Four planets are the
    players who listen and answer; a thread of light runs to whoever takes up a
    phrase. Works with the hands (HandControl) and with the mouse. */
class LightView final : public juce::Component,
                        private juce::Timer
{
public:
    explicit LightView (jam::LightInstrument&);
    ~LightView() override;

    /** Shows the page and lets the instrument sound; or the other way round. */
    void open (bool);
    bool isOpen() const noexcept                { return isVisible(); }

    /** A hand, or the mouse as hand 0. @param position in this component; loudness 0 is silence */
    void play (int hand, juce::Point<float> position, float loudness);
    /** True where hands play: the sky, but not the row of buttons. */
    bool isSkyAt (juce::Point<float>) const;

    void setCameraOn (bool);
    /** Lets the players go out as MIDI too; the button appears once this is set. */
    void setMidiOutput (MidiBandOutput*, jam::MidiTap*);
    juce::Button& getMidiButton() noexcept      { return midiButton; }
    void showMessage (const juce::String& m)    { if (isOpen()) caption.setText (m, juce::dontSendNotification); }
    void setReducedMotion (bool);

    std::function<void()> onClose, onCamera;

    juce::String getCaption() const             { return caption.getText(); }
    PlanetButton& getPlanet (jam::Player p)     { return *planets[(size_t) p]; }
    juce::Button& getCloseButton() noexcept     { return closeButton; }
    juce::Button& getBandButton() noexcept      { return bandButton; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

    /** Somebody else (an AI app) changed the key or the players: show it. */
    void settingsChanged();

    /** Brings the picture up to date; the timer does it, tests do it themselves. */
    void refresh();

private:
    /** The light: ribbons and threads, over the planets. */
    struct Light final : juce::Component
    {
        explicit Light (LightView& v) : view (v) { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics&) override;
        LightView& view;
    };
    struct Dot { int source; juce::Point<float> at; float loud; juce::Colour colour; double time; bool joined; };
    struct Thread { int from, to; double time; };
    struct Hand { jam::PitchGuide guide; juce::Point<float> at, shown; jam::PitchGuide::Result note; float loud = 0.0f; bool shining = false; };

    void timerCallback() override;
    void showSettings();
    void showMidiMenu();
    void addDot (int source, juce::Point<float>, float loud, juce::Colour);
    float heightOf (float y) const;
    juce::Point<float> placeOf (int whom) const;
    static double now() { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

    static constexpr double ribbonSeconds = 2.6, threadSeconds = 1.1;

    jam::LightInstrument& instrument;
    ParticleOrb orb { true };
    std::array<std::unique_ptr<PlanetButton>, jam::numPlayers> planets;
    std::array<juce::Colour, jam::numPlayers> colours;
    juce::Label caption, tempo;
    juce::TextButton lowerButton { "-" }, keyButton, higherButton { "+" }, voiceButton, bandButton, cameraButton, midiButton, closeButton;
    Light light { *this };
    MidiBandOutput* midiOutput = nullptr;
    jam::MidiTap* midiTap = nullptr;

    std::array<Hand, jam::LightInstrument::numHands> hands;
    std::deque<Dot> ribbon;
    std::deque<Thread> threads;
    juce::Rectangle<int> sky;
    std::uint32_t exchanges = 0;
    int lastSpeaker = jam::nobody;
    float speakerY = 0.0f;
    double lastRefresh = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LightView)
};
} // namespace aurora::desktop
