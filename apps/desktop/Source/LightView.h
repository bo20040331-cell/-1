// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "AgentPlanets.h"
#include "AuroraPresence.h"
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
/** The improvisation studio: nothing but the sky. Who is here is who is on the start
    screen: Aurora as the big planet, every other connected AI as a small one, and you.
    The higher your hand, the higher the note; what is heard is a ribbon of light.
    Works with the hands (HandControl) and with the mouse.

    The accompaniment (jam::Players) follows rules. It is nobody, so it has no
    planet, and it stays silent until the user asks for it. */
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
    /** Lets the players go out as MIDI too; it is in the menu once this is set. */
    void setMidiOutput (MidiBandOutput*, jam::MidiTap*);
    /** What the status bar says; that it plays one can hear. */
    void showMessage (const juce::String& m)    { if (isOpen() && m != "Playing" && m != "Stopped") caption.setText (m, juce::dontSendNotification); }
    void setReducedMotion (bool);
    /** The same AIs as on the start screen; those not connected are left out. */
    void setAgents (const std::vector<AgentInfo>&);
    /** Something was said in the room (agent::StudioRoom). */
    void addMessage (const juce::String& from, const juce::String& text, bool byUser);
    juce::String getConversation() const        { return conversation.getText(); }
    /** The AI players that listen now, for the line that says who plays what. */
    void setListening (const juce::String& names) { listening = names; }
    juce::String getBandLine() const            { return tempo.getText(); }
    /** How much of Aurora is here: its planet is bright or dim. */
    void setPresence (AuroraPresence);

    std::function<void()> onClose, onCamera;
    /** Plays the project, or stops it, while the studio is open. */
    std::function<void()> onPlayProject;
    void setProjectPlays (bool plays) noexcept  { projectPlays = plays; }
    /** A planet was clicked: talk to it. Empty: Aurora, the big one. */
    std::function<void (const juce::String& id)> onPlanet;
    /** The planet the user is talking to gets a ring, and glows while it speaks. */
    void setTalkingTo (const juce::String& id, bool talking, bool speaks = false);

    juce::String getCaption() const             { return caption.getText(); }
    const std::vector<std::unique_ptr<PlanetButton>>& getPlanets() const noexcept { return planets; }
    ParticleOrb& getOrb() noexcept              { return orb; }
    juce::Button& getCloseButton() noexcept     { return closeButton; }
    juce::Button& getMoreButton() noexcept      { return moreButton; }
    juce::Button& getBandButton() noexcept      { return bandButton; }
    juce::Button& getRecordButton() noexcept    { return recordButton; }
    juce::Button& getKeepButton() noexcept      { return keepButton; }
    juce::Button& getGuitarButton() noexcept    { return guitarButton; }

    /** Whether the players may hear the guitar that is plugged in. Only the user turns it
        on; closing the studio turns it off. */
    void setHearsGuitar (bool);
    /** The input the guitar comes in by, in the user's words; empty: none is open. */
    std::function<juce::String()> onAskInput;
    /** It was listened to for so long: the input, seconds, the loudest sample, the number of notes, and how fast the players were last. */
    std::function<void (const juce::String& input, double seconds, float peak, std::uint32_t notes, std::optional<double> bpm)> onGuitarOver;

    /** What was played should go into tracks. Returns whether it did; if not it is still here. */
    std::function<bool (const jam::Take&)> onTake;
    bool isRecording() const noexcept           { return tape.isRecording(); }
    /** The red button: begins a recording, or ends it and sends it to the tracks. */
    void toggleRecording();
    /** Sends what was just played to the tracks, although nobody pressed record. */
    void keepJustPlayed();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

    /** Somebody else (an AI app) changed the key or the players: show it. */
    void settingsChanged();
    /** Lets the connected AI players hear what you play here and answer with sound. Only the user does this. */
    void inviteGuest (bool come);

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
    void showRecording();
    void send (const jam::Take&);
    void close();
    void showMidiMenu();
    void showMoreMenu();
    void placePlanets();
    void addDot (int source, juce::Point<float>, float loud, juce::Colour);
    float heightOf (float y) const;
    juce::Point<float> placeOf (int whom) const;
    static double now() { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

    static constexpr double ribbonSeconds = 2.6, threadSeconds = 1.1;

    jam::LightInstrument& instrument;
    jam::JamTape tape;
    ParticleOrb orb { true };
    std::vector<std::unique_ptr<PlanetButton>> planets;
    std::array<juce::Colour, jam::numPlayers> colours;
    juce::Label caption, tempo, brainLine, youLine;
    AuroraPresence presence = AuroraPresence::away;
    bool reducedMotion = false;
    juce::TextButton recordButton, keepButton, guitarButton;
    void showGuitar (const jam::LightInstrument::Shown&, double time);
    double guitarHeardAt = 0.0, whoUntil = 0.0;
    double guitarSince = 0.0, guitarNoteAt = 0.0;
    juce::String guitarInput;
    int guitarNote = -1;
    bool guitarWarned = false, bandStopped = false;
    std::optional<double> guitarBpm;
    juce::TextButton bandButton, moreButton, closeButton;
    bool cameraOn = false;
    juce::TextEditor conversation;
    juce::String listening;
    bool projectPlays = false;
    /** The id of the small planet at a place; empty: none. */
    juce::String planetAt (juce::Point<float>) const;
    juce::String pressed, talkingTo;                    ///< ids; talkingTo is "aurora" for the big planet
    bool talkSpeaks = false;
    juce::String speaking;                              ///< the planet (AI key) that has just said something
    double speakingUntil = 0.0;
    Light light { *this };
    MidiBandOutput* midiOutput = nullptr;
    jam::MidiTap* midiTap = nullptr;

    std::array<Hand, jam::LightInstrument::numHands> hands;
    std::deque<Dot> ribbon;
    std::deque<Thread> threads;
    juce::Rectangle<int> sky;
    std::uint32_t exchanges = 0;
    bool wasPlaying = false;
    int lastSpeaker = jam::nobody;
    float speakerY = 0.0f;
    double lastRefresh = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LightView)
};
} // namespace aurora::desktop
