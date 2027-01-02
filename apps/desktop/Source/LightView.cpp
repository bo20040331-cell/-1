// SPDX-License-Identifier: AGPL-3.0-only
#include "LightView.h"
#include "Theme.h"

#include <cmath>

namespace aurora::desktop
{
namespace
{
    juce::String zh (const char* utf8) { return juce::String::fromUTF8 (utf8); }

    constexpr const char* playerNames[] { "鼓", "贝斯", "钢琴", "弦乐" };
    constexpr const char* playerIds[] { "player-drums", "player-bass", "player-piano", "player-strings" };
    constexpr const char* voiceNames[] { "人声", "小提琴", "贝斯" };

    juce::String keyName (jam::Key key)
    {
        static constexpr const char* flats[] { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
        static constexpr const char* sharps[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const auto t = key.tonic;
        const bool flat = key.minor ? (t == 0 || t == 2 || t == 3 || t == 5 || t == 7 || t == 10)
                                    : (t == 1 || t == 3 || t == 5 || t == 8 || t == 10);
        return juce::String ((flat ? flats : sharps)[t]) + zh (key.minor ? " 小调" : " 大调");
    }
}

LightView::LightView (jam::LightInstrument& i) : instrument (i)
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setTitle (zh ("即兴工作室"));
    orb.onClick = [this] { if (onPlanet) onPlanet ({}); };   // it takes its own clicks
    addAndMakeVisible (orb);
    for (size_t p = 0; p < colours.size(); ++p)
        colours[p] = ParticleOrb::Style::planet (PlanetButton::seedFor (playerIds[p])).high;

    const auto setUp = [this] (juce::Label& label, float size, juce::Colour colour)
    {
        label.setFont (juce::FontOptions (size));
        label.setColour (juce::Label::textColourId, colour);
        label.setJustificationType (juce::Justification::centred);
        label.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (label);
    };
    setUp (caption, 17.0f, theme::text);
    setUp (tempo, 14.0f, theme::dimText);
    setUp (brainLine, 15.0f, theme::dimText);
    setUp (youLine, 15.0f, theme::text);
    setPresence (AuroraPresence::away);

    bandButton.setTooltip (zh ("照规则跟着你弹的伴奏，不是 AI"));
    bandButton.onClick = [this]
    {
        bandStopped = instrument.getShown().playing;
        bandStopped ? instrument.stopBand() : instrument.startBand();
    };
    moreButton.setButtonText (zh ("更多"));
    moreButton.setTooltip (zh ("曲风、调、谁一起弹、相机、MIDI"));
    moreButton.onClick = [this] { showMoreMenu(); };
    closeButton.setButtonText (zh ("收起"));
    closeButton.setColour (juce::TextButton::buttonColourId, theme::wine);
    closeButton.onClick = [this] { close(); };
    recordButton.setTooltip (zh ("录下即兴：你和每个乐手各一轨。再按一次就放进 Arrange，可以编辑"));
    recordButton.setColour (juce::TextButton::buttonOnColourId, theme::recordActive);
    recordButton.setColour (juce::TextButton::textColourOffId, theme::recordingText);
    recordButton.setColour (juce::TextButton::textColourOnId, theme::text);
    recordButton.onClick = [this] { toggleRecording(); };
    keepButton.setButtonText (zh ("留下刚刚弹的"));
    keepButton.setTooltip (zh ("刚才没按录音也没关系：把刚刚弹的放进 Arrange，最多五分钟"));
    keepButton.onClick = [this] { keepJustPlayed(); };
    keepButton.setWantsKeyboardFocus (true);
    addChildComponent (keepButton);
    guitarButton.setTooltip (zh ("让 Aurora 和伴奏听你接在电脑上的吉他，跟着你弹。声音只在这台电脑里"));
    guitarButton.setColour (juce::TextButton::buttonOnColourId, theme::wine);
    guitarButton.onClick = [this] { setHearsGuitar (! instrument.hasGuitarEar()); };
    guitarButton.setButtonText (zh ("用吉他合奏"));
    for (auto* b : { &guitarButton, &recordButton, &bandButton, &moreButton, &closeButton })
    {
        b->setWantsKeyboardFocus (true);
        addAndMakeVisible (b);
    }
    conversation.setMultiLine (true);
    conversation.setReadOnly (true);
    conversation.setCaretVisible (false);
    conversation.setTitle (zh ("大家说的话"));
    conversation.setFont (juce::FontOptions (15.0f));
    conversation.setColour (juce::TextEditor::backgroundColourId, theme::button.withAlpha (0.0f));
    conversation.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    conversation.setColour (juce::TextEditor::textColourId, theme::text);
    addChildComponent (conversation);   // once something was said
    addAndMakeVisible (light);
    setCameraOn (false);
    showRecording();
}

LightView::~LightView()
{
    instrument.setOpen (false);
}

//==============================================================================
void LightView::showRecording()
{
    const auto on = tape.isRecording();
    const auto seconds = (int) tape.getRecordedSeconds (instrument.getClock());
    recordButton.setToggleState (on, juce::dontSendNotification);
    recordButton.setButtonText (on ? zh ("■ 停止 ") + juce::String (seconds / 60) + ":" + juce::String (seconds % 60).paddedLeft ('0', 2)
                                   : zh ("● 录音"));
    keepButton.setVisible (tape.hasJustPlayed());
}

void LightView::toggleRecording()
{
    tape.collect (instrument.getTapeFeed());
    if (tape.isRecording())
    {
        send (tape.stop (instrument.getClock()));
        return;
    }
    tape.start (instrument.getClock());
    caption.setText (zh (planets.empty() || instrument.getGuest().isInvited() ? "在录了。弹完再按一次，你和每个乐手会各放一轨到 Arrange。"
                                                                              : "在录了。AI 乐手还没来，只有伴奏；要他们一起弹，跟大星球说「请乐手进来」。"), juce::dontSendNotification);
    showRecording();
}

void LightView::keepJustPlayed()
{
    tape.collect (instrument.getTapeFeed());
    send (tape.getJustPlayed (instrument.getClock()));
}

void LightView::send (const jam::Take& take)
{
    if (take.empty())
        caption.setText (zh ("没有弹到音，所以没有放进 Arrange。"), juce::dontSendNotification);
    else if (onTake && onTake (take))
        tape.taken();
    showRecording();
}

/** Closing while it records keeps what was recorded: nobody should lose it for that. */
void LightView::close()
{
    if (tape.isRecording())
        toggleRecording();
    if (isOpen() && onClose)
        onClose();
}

void LightView::setMidiOutput (MidiBandOutput* out, jam::MidiTap* tap)
{
    midiOutput = out;
    midiTap = tap;
}

void LightView::showMidiMenu()
{
    if (midiOutput == nullptr || midiTap == nullptr)
        return;

    juce::PopupMenu menu;
    const auto ports = MidiBandOutput::devices();
    menu.addSectionHeader (zh ("送到哪里"));
    menu.addItem (zh ("不送（只在 AURORA 里响）"), true, ! midiOutput->isOpen(), [this]
    {
        midiOutput->close();
    });
    for (const auto& port : ports)
        menu.addItem (port.name, true, midiOutput->getIdentifier() == port.identifier, [this, id = port.identifier, name = port.name]
        {
            if (! midiOutput->open (id))
                showMessage (zh ("打不开 ") + name + zh ("，换一个试试"));
        });
    if (ports.isEmpty())
        menu.addItem (zh ("找不到 MIDI 输出。要连 iPad，先在电脑装网络 MIDI（见说明）"), false, false, [] {});

    menu.addSectionHeader (zh ("哪些音送出去"));
    for (size_t i = 0; i < jam::numPlayers; ++i)
    {
        const auto bit = 1u << i;
        menu.addItem (zh (playerNames[i]), true, (midiTap->getSent() & bit) != 0, [this, bit]
        {
            midiTap->setSent (midiTap->getSent() ^ bit);
        });
    }
    menu.addSeparator();
    menu.addItem (zh ("送出去的，AURORA 自己就不出声"), true, midiTap->replaces(), [this]
    {
        midiTap->setReplace (! midiTap->replaces());
    });

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&moreButton));
}

void LightView::showMoreMenu()
{
    juce::PopupMenu menu;
    juce::PopupMenu styles;
    for (int i = 0; i < jam::numStyles; ++i)
        styles.addItem (zh (jam::styleName ((jam::Style) i)), true, instrument.getStyle() == (jam::Style) i, [this, i] { instrument.setStyle ((jam::Style) i); });
    menu.addSubMenu (zh ("曲风：") + zh (jam::styleName (instrument.getStyle())), styles);

    juce::PopupMenu keys;
    const auto now = instrument.getKey();
    const auto set = [this] (jam::Key k) { instrument.setKey (k); };
    for (int t = 0; t < 12; ++t)
        keys.addItem (keyName ({ t, now.minor }), true, t == now.tonic, [set, t, now] { set ({ t, now.minor }); });
    keys.addSeparator();
    keys.addItem (zh (now.minor ? "改成大调" : "改成小调"), [set, now] { set ({ now.tonic, ! now.minor }); });
    menu.addSubMenu (zh ("调：") + keyName (now), keys);

    juce::PopupMenu players;
    for (size_t i = 0; i < jam::numPlayers; ++i)
        players.addItem (zh (playerNames[i]), true, instrument.getPlayer ((jam::Player) i), [this, i]
        {
            instrument.setPlayer ((jam::Player) i, ! instrument.getPlayer ((jam::Player) i));
        });
    players.addSeparator();
    for (const auto& [manner, name] : { std::pair { jam::Manner::mixed, "自由变化" }, { jam::Manner::together, "一起合奏" }, { jam::Manner::turns, "一问一答" } })
        players.addItem (zh (name), true, instrument.getManner() == manner, [this, m = manner] { instrument.setManner (m); });
    menu.addSubMenu (zh ("谁来伴奏、怎么接"), players);
    if (onPlayProject)
        menu.addItem (zh ("专案一起播放（大家跟着它的和弦和小节）"), true, projectPlays, [this] { onPlayProject(); });

    menu.addSeparator();
    menu.addItem (zh (cameraOn ? "关掉相机" : "开相机，用手弹"), [this] { if (onCamera) onCamera(); });
    juce::PopupMenu voices;
    for (int i = 0; i < jam::numVoiceKinds; ++i)
        voices.addItem (zh (voiceNames[i]), true, (int) instrument.getVoice() == i, [this, i]
        {
            instrument.setVoice ((jam::VoiceKind) i);
            for (auto& h : hands)
                h.guide.reset();
        });
    menu.addSubMenu (zh ("用手弹的声音：") + zh (voiceNames[(int) instrument.getVoice()]), voices);
    if (midiOutput != nullptr && midiTap != nullptr)
        menu.addItem (midiOutput->isOpen() ? "MIDI: " + midiOutput->getName() : zh ("把伴奏送到别的乐器（MIDI）……"), [this] { showMidiMenu(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&moreButton));
}

void LightView::inviteGuest (bool come)
{
    instrument.getGuest().setInvited (come);
    if (come && ! instrument.getShown().playing)
        instrument.startBand();   // the clock both sides count by
    caption.setText (zh (come ? "AI 乐手听得到你弹的音了，想好就接你的话。第一次要等他准备好。录音时他自己有一轨。" : "AI 乐手离开了，听不到你弹的了。"), juce::dontSendNotification);
}

void LightView::settingsChanged() { refresh(); }

void LightView::setAgents (const std::vector<AgentInfo>& agents)
{
    std::vector<AgentInfo> here;
    for (const auto& a : agents)
        if (a.connected)
            here.push_back (a);

    bool same = here.size() == planets.size();
    for (size_t i = 0; same && i < here.size(); ++i)
        same = planets[i]->getInfo() == here[i];
    if (same)
        return;

    planets.clear();
    for (const auto& a : here)
    {
        planets.push_back (std::make_unique<PlanetButton> (a));
        planets.back()->setReducedMotion (reducedMotion);
        planets.back()->setInterceptsMouseClicks (false, false);   // the sky is for playing
        addAndMakeVisible (*planets.back());
    }
    placePlanets();
    light.toFront (false);
}

void LightView::addMessage (const juce::String& from, const juce::String& text, bool byUser)
{
    constexpr int maxCharacters = 12000;
    if (conversation.getTotalNumChars() > maxCharacters)
        conversation.setText (conversation.getText().fromLastOccurrenceOf ("\n", false, false), false);

    auto name = byUser ? zh ("你") : from;
    auto colour = theme::text;
    if (! byUser)
    {
        speaking = "app:" + from.substring (0, 40);
        speakingUntil = now() + 2.5;
        for (const auto& p : planets)
            if (p->getInfo().ai == speaking)
            {
                name = p->getInfo().name;   // what the user calls it
                colour = ParticleOrb::Style::planet (PlanetButton::seedFor (p->getInfo().id)).high;
            }
    }
    conversation.setVisible (true);
    conversation.moveCaretToEnd();
    conversation.setColour (juce::TextEditor::textColourId, colour);
    conversation.insertTextAtCaret ((conversation.isEmpty() ? "" : "\n") + name + ": ");
    conversation.setColour (juce::TextEditor::textColourId, theme::text);
    conversation.insertTextAtCaret (text);
}

void LightView::setPresence (AuroraPresence newPresence)
{
    if (presence == newPresence && brainLine.getText().isNotEmpty())
        return;
    presence = newPresence;
    showAuroraPresence (presence, brainLine, orb);
}

/** Around Aurora in a half circle, open towards you; further ones in a wider one. */
void LightView::placePlanets()
{
    if (sky.isEmpty())
        return;
    constexpr size_t perArc = 8;
    const auto centre = orb.getBounds().getCentre().toFloat();
    for (size_t i = 0; i < planets.size(); ++i)
    {
        const auto arc = i / perArc, count = juce::jmin (perArc, planets.size() - arc * perArc);
        // From left to right over the top; two and three sit beside Aurora, not above.
        const auto u = ((float) (i % perArc) + 0.5f) / (float) count;
        const auto angle = juce::MathConstants<float>::pi * (count == 1 ? 0.05f : 1.12f - 1.24f * u);
        const auto size = juce::jlimit (56, 150, juce::jmin (getWidth() / (count > 4 ? 14 : 9), sky.getHeight() / 4));
        const auto reach = 1.0f - 0.32f * (float) arc / 3.0f;
        const juce::Point<float> at { centre.x + std::cos (angle) * (float) getWidth() * 0.38f * reach,
                                      centre.y - std::sin (angle) * (float) sky.getHeight() * 0.30f * reach };
        planets[i]->setBounds (juce::Rectangle<int> (juce::jmax (104, size), size + PlanetButton::labelHeight)
                                   .withCentre (at.toInt()).constrainedWithin (sky));
    }
}

void LightView::setCameraOn (bool on)
{
    cameraOn = on;
}

void LightView::setReducedMotion (bool reduced)
{
    reducedMotion = reduced;
    orb.setReducedMotion (reduced);
    for (auto& p : planets)
        p->setReducedMotion (reduced);
}

void LightView::open (bool shouldBeOpen)
{
    for (auto& h : hands)
        h = {};
    ribbon.clear();
    threads.clear();
    lastSpeaker = jam::nobody;
    exchanges = instrument.getShown().exchange.count;
    tape.collect (instrument.getTapeFeed());
    tape.leave();          // closed by something else than the user: it can still be kept
    tape.beginNewStretch();
    showRecording();
    setHearsGuitar (false);
    instrument.setOpen (shouldBeOpen);
    instrument.stopBand();   // the accompaniment only comes when asked
    setVisible (shouldBeOpen);
    if (shouldBeOpen)
    {
        caption.setText (zh ("按「用吉他合奏」就能一起弹。想聊天，点中间的大星球。"), juce::dontSendNotification);
        lastRefresh = 0.0;
        startTimerHz (60);
        if (isShowing())
            grabKeyboardFocus();
    }
    else
        stopTimer();
}

void LightView::setHearsGuitar (bool on)
{
    if (instrument.hasGuitarEar() && onGuitarOver)
        onGuitarOver (guitarInput, now() - guitarSince, instrument.getGuitarPeak(), instrument.getGuitarNotes(), guitarBpm);
    if (! on && instrument.hasGuitarEar() && ! instrument.getShown().playing)
        instrument.stopBand();   // they were only waiting for the guitar
    instrument.setGuitarEar (false);
    guitarInput = on && onAskInput ? onAskInput() : juce::String();
    if (on && guitarInput.isEmpty())
    {
        caption.setText (zh ("没有打开的声音输入。到 File > Audio Settings 选你的吉他接口，再按一次。"), juce::dontSendNotification);
        on = false;
    }
    else if (on)
        caption.setText (zh ("直接弹。伴奏先听你大约五下，再照你的速度进来；你停下来，吉他手会接。用麦克风收的话，请戴耳机。"), juce::dontSendNotification);
    instrument.setGuitarEar (on);
    instrument.setTempoFromYou (on);
    if (on)
        instrument.letBandJoin();
    bandStopped = false;
    guitarSince = guitarHeardAt = guitarNoteAt = now();
    guitarNote = -1;
    guitarBpm.reset();
    guitarWarned = false;
    guitarButton.setToggleState (on, juce::dontSendNotification);
    guitarButton.setButtonText (zh (on ? "在听，弹一个音" : "用吉他合奏"));
}

/** What arrives, on the button itself: so that the user sees where it gets stuck. */
void LightView::showGuitar (const jam::LightInstrument::Shown& shown, double time)
{
    if (! instrument.hasGuitarEar())
        return;
    if (shown.inputLevel > 0.01f)
        guitarHeardAt = time;
    if (const auto key = instrument.takeHeardKey())
        instrument.setKey (*key);   // or the answers would be out of tune with him
    if (shown.heardNote >= 0)
        guitarNoteAt = time;
    if (shown.playing)
        guitarBpm = shown.bpm;
    guitarNote = shown.heardNote;

    const auto silent = time - guitarHeardAt, noNote = time - guitarNoteAt;
    if (guitarNote >= 0)
        guitarButton.setButtonText (zh ("听到 ") + juce::MidiMessage::getMidiNoteName (guitarNote, true, true, 4));
    else if (silent > 5.0)
        guitarButton.setButtonText (zh (instrument.getGuitarPeak() > 0.005f ? "在听，你没在弹" : "没有声音进来"));
    else if (silent < 0.5 && noNote > 3.0)
        guitarButton.setButtonText (zh ("有声音，认不出音"));
    else if (noNote > 1.0 && instrument.getGuitarNotes() > 0)
        guitarButton.setButtonText (zh ("在听你弹"));
    const bool nothing = instrument.getGuitarPeak() <= 0.005f && silent > 8.0;
    if (nothing && ! std::exchange (guitarWarned, nothing))
        caption.setText (zh ("没有声音从「") + guitarInput + zh ("」进来。看线插在哪个孔、增益有没有转开，或到 File > Audio Settings 换输入。"), juce::dontSendNotification);
}

bool LightView::isSkyAt (juce::Point<float> p) const
{
    return isVisible() && p.y > (float) sky.getY() && p.y < (float) sky.getBottom() && p.x > 0.0f && p.x < (float) getWidth()
        && ! conversation.getBounds().toFloat().contains (p);
}

/** 0 at the lowest place a hand plays, 1 at the highest. */
float LightView::heightOf (float y) const
{
    const auto low = (float) sky.getBottom() - 6.0f, high = (float) sky.getY() + (float) sky.getHeight() * 0.06f;
    return juce::jlimit (0.0f, 1.0f, (low - y) / juce::jmax (60.0f, low - high));
}

void LightView::play (int index, juce::Point<float> position, float loudness)
{
    if (! juce::isPositiveAndBelow (index, (int) hands.size()))
        return;
    auto& h = hands[(size_t) index];
    if (loudness > 0.02f && h.loud <= 0.02f)
        h.guide.reset();
    h.at = position;
    h.loud = loudness > 0.02f ? loudness : 0.0f;
    if (h.loud > 0.0f)
        h.note = h.guide.update (heightOf (position.y), now(), instrument.getKey(), instrument.getVoice());
    instrument.sing ((size_t) index, h.note, juce::jlimit (0.0f, 1.0f, position.x / (float) juce::jmax (1, getWidth())), h.loud);
}

juce::String LightView::planetAt (juce::Point<float> p) const
{
    for (const auto& planet : planets)
    {
        const auto globe = planet->getBounds().withTrimmedBottom (PlanetButton::labelHeight);
        if (globe.getCentre().toFloat().getDistanceFrom (p) < (float) juce::jmin (globe.getWidth(), globe.getHeight()) * 0.4f)
            return planet->getInfo().id;
    }
    return {};
}

void LightView::setTalkingTo (const juce::String& id, bool talking, bool speaks)
{
    talkingTo = ! talking ? juce::String() : id.isEmpty() ? juce::String ("aurora") : id;
    talkSpeaks = talking && speaks;
    for (auto& p : planets)
        p->setSelected (p->getInfo().id == talkingTo);
    repaint();
}

void LightView::mouseDown (const juce::MouseEvent& e)
{
    pressed = e.mods.isLeftButtonDown() ? planetAt (e.position) : juce::String();
    if (pressed.isNotEmpty())
        return;   // a planet is for talking, the sky around it for playing
    if (e.mods.isLeftButtonDown() && isSkyAt (e.position))
        play (0, e.position, 0.6f);
}
void LightView::mouseDrag (const juce::MouseEvent& e) { if (hands[0].loud > 0.0f) play (0, e.position, 0.6f); }
void LightView::mouseUp (const juce::MouseEvent& e)
{
    if (const auto planet = std::exchange (pressed, {}); planet.isNotEmpty())
    {
        if (planetAt (e.position) == planet && onPlanet)
            onPlanet (planet);
        return;
    }
    play (0, e.position, 0.0f);
}

bool LightView::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey || ! onClose)
        return false;
    close();
    return true;
}

//==============================================================================
void LightView::timerCallback() { refresh(); }

juce::Point<float> LightView::placeOf (int whom) const
{
    return whom < 0 ? juce::Point<float> ((float) getWidth() * 0.5f, (float) sky.getBottom() - 10.0f)
                    : juce::Point<float> ((float) bandButton.getBounds().getCentreX(), (float) sky.getY());
}

void LightView::addDot (int source, juce::Point<float> at, float loud, juce::Colour colour)
{
    const auto time = now();
    bool joined = false;
    for (auto i = ribbon.rbegin(); i != ribbon.rend() && ! joined && time - i->time < 0.12; ++i)
        joined = i->source == source;
    ribbon.push_back ({ source, at, loud, colour, time, joined });
}

void LightView::refresh()
{
    const auto time = now();
    const auto dt = (float) juce::jlimit (0.0, 0.1, lastRefresh > 0.0 ? time - lastRefresh : 0.0);
    lastRefresh = time;
    const auto shown = instrument.getShown();
    tape.collect (instrument.getTapeFeed());
    showRecording();
    showGuitar (shown, time);

    const bool hadLight = ! ribbon.empty() || ! threads.empty();
    while (! ribbon.empty() && time - ribbon.front().time > ribbonSeconds)
        ribbon.pop_front();
    while (! threads.empty() && time - threads.front().time > threadSeconds)
        threads.pop_front();

    for (size_t i = 0; i < hands.size(); ++i)
    {
        auto& h = hands[i];
        if (h.loud <= 0.0f)
        {
            h.shining = false;
            continue;
        }
        h.shown = h.shining ? h.shown + (h.at - h.shown) * (1.0f - std::exp (-dt / 0.03f)) : h.at;
        h.shining = true;
        const auto height = (h.note.pitch - (float) jam::lowestNoteOf (instrument.getVoice())) / (float) jam::voiceRange;
        addDot (100 + (int) i, h.shown, h.loud, juce::Colour::fromHSL (std::fmod (1.0f + 0.92f - 0.43f * height, 1.0f), 0.7f, 0.78f, 1.0f));
    }

    const auto who = shown.speaker;
    if (who > 0)
    {
        // His own height: low notes low, high ones high.
        const auto low = who == (int) jam::Player::bass ? 34.0f : 62.0f;
        const auto u = juce::jlimit (0.0f, 1.0f, ((float) shown.spokenNote - low) / 28.0f);
        const auto y = (float) sky.getBottom() - 6.0f - u * ((float) sky.getHeight() * 0.88f);
        speakerY = who == lastSpeaker ? speakerY + (y - speakerY) * (1.0f - std::exp (-dt / 0.05f)) : y;
        addDot (who, { placeOf (who).x, speakerY }, 0.6f, colours[(size_t) who]);
    }
    lastSpeaker = who;
    // Who is heard, in words: the user must never have to guess.
    juce::StringArray heard;
    const auto yours = std::any_of (hands.begin(), hands.end(), [] (const Hand& h) { return h.loud > 0.0f; }) || shown.heardNote >= 0;
    if (yours)
        heard.add (zh ("你"));
    if (shown.guest)
        heard.add ((listening.isEmpty() ? zh ("AI 乐手") : listening) + zh ("（AI 乐手）"));
    else if (who >= 0)
        heard.add (zh (who == (int) jam::Player::strings && instrument.hasGuitarEar() ? "吉他手" : playerNames[who]) + zh ("（AURORA 内建，照规则接你）"));
    if (! heard.isEmpty())
    {
        youLine.setText (zh ("现在在弹：") + heard.joinIntoString (zh ("、")), juce::dontSendNotification);
        whoUntil = time + 2.0;
    }
    else if (time > whoUntil)
        youLine.setText (shown.playing ? zh ("伴奏在等你弹（AURORA 内建，照规则）") : juce::String(), juce::dontSendNotification);
    if (instrument.hasGuitarEar() && ! shown.playing && time - guitarNoteAt < 2.0 && instrument.getGuitarNotes() > 0 && ! bandStopped)
        youLine.setText (zh ("在听你的速度，马上进来"), juce::dontSendNotification);
    if (wasPlaying && ! shown.playing)
        caption.setText (zh ("伴奏停了。没人弹 45 秒会自己休息，你一弹就回来；是你关的，就再按「开始伴奏」。"), juce::dontSendNotification);
    if (shown.playing && ! wasPlaying && caption.getText().startsWith (zh ("伴奏停了")))
        caption.setText (zh ("伴奏开始了。想换曲风，按「更多」选，或跟大星球说「换蓝调」。"), juce::dontSendNotification);
    wasPlaying = shown.playing;

    for (const auto& p : planets)
        p->setSounding ((time < speakingUntil && p->getInfo().ai == speaking) || (talkSpeaks && p->getInfo().id == talkingTo) ? 1.0f : 0.0f);

    if (shown.exchange.count != exchanges)
    {
        exchanges = shown.exchange.count;
        const auto from = shown.exchange.from, to = shown.exchange.to;
        const auto nameOf = [this] (int p) { return zh (p == (int) jam::Player::strings && instrument.hasGuitarEar() ? "吉他手" : playerNames[p]); };
        threads.push_back ({ from, to, time });
        if (shown.guest)
            caption.setText (zh ("AI 乐手接你的话。"), juce::dontSendNotification);
        else if (to >= 0)
            caption.setText (zh ("伴奏的") + nameOf (to) + (from < 0 ? zh ("接你的话。") : zh ("回") + nameOf (from) + zh ("。")),
                             juce::dontSendNotification);
    }

    orb.setState (shown.playing ? ParticleOrb::State::play : talkingTo != "aurora" ? ParticleOrb::State::rest : talkSpeaks ? ParticleOrb::State::speak : ParticleOrb::State::listen);
    orb.setBeat (shown.step / 4.0, shown.playing);
    bandButton.setButtonText (zh (shown.playing ? "停止伴奏" : "开始伴奏"));
    juce::StringArray band;
    if (shown.playing)
    {
        band.add (zh (jam::styleName (instrument.getStyle())));
        if (shown.chord)
            band.add (juce::String (jam::chordName (*shown.chord)));
        band.add (keyName (instrument.getKey()));
        band.add (zh ("每分钟 ") + juce::String (juce::roundToInt (shown.bpm)) + zh (" 拍"));
        if (instrument.isFollowing())
            band.add (zh ("跟着专案"));
    }
    if (instrument.getGuest().isInvited())
        band.add (listening.isEmpty() ? zh ("在等 AI 乐手") : listening + zh (" 在一起弹"));
    tempo.setText (band.joinIntoString (zh (" · ")), juce::dontSendNotification);
    if (hadLight || ! ribbon.empty() || ! threads.empty())
        light.repaint();
}

void LightView::Light::paint (juce::Graphics& g)
{
    const auto time = now();
    const auto flow = (float) getWidth() * 0.16f;   // the ribbon flows away to the left

    // One path per piece of ribbon and age: soft and wide below, thin and bright on top.
    static constexpr float layers[][2] { { 15.0f, 0.10f }, { 6.0f, 0.26f }, { 1.9f, 0.9f } };
    const auto placeNow = [time, flow] (const Dot& d)
    {
        const auto age = (float) (time - d.time);
        return juce::Point<float> (d.at.x - age * flow, d.at.y + 5.0f * age / (float) ribbonSeconds * std::sin ((float) std::fmod (d.time * 5.0 + time * 1.5, 1000.0 * juce::MathConstants<double>::twoPi)));
    };
    for (const auto& layer : layers)
    {
        std::array<std::pair<int, juce::Point<float>>, 8> last;
        last.fill ({ -1, {} });
        for (const auto& d : view.ribbon)
        {
            const auto here = placeNow (d);
            auto* mine = &last[(size_t) (d.source >= 100 ? d.source - 100 + 4 : d.source)];
            if (d.joined && mine->first >= 0)
            {
                const auto age = (float) juce::jlimit (0.0, 1.0, (time - d.time) / ribbonSeconds);
                g.setColour (d.colour.withAlpha (layer[1] * std::pow (1.0f - age, 1.5f)));
                g.drawLine (juce::Line<float> (mine->second, here).withLengthenedEnd (0.4f), layer[0] * (0.35f + d.loud));
            }
            *mine = { 1, here };
        }
    }

    for (const auto& t : view.threads)
    {
        const auto age = (float) (time - t.time);
        const auto a = view.placeOf (t.from), b = view.placeOf (t.to);
        const juce::Point<float> over { (a.x + b.x) * 0.5f, juce::jmin (a.y, b.y) - 40.0f };
        const auto grown = juce::jlimit (0.0f, 1.0f, age / 0.4f), fade = juce::jlimit (0.0f, 1.0f, ((float) threadSeconds - age) / 0.5f);
        juce::Path p;
        p.startNewSubPath (a);
        for (int i = 1; i <= (int) (24.0f * grown); ++i)
        {
            const auto k = (float) i / 24.0f, m = 1.0f - k;
            p.lineTo (a * (m * m) + over * (2.0f * k * m) + b * (k * k));
        }
        g.setColour (theme::text.withAlpha (0.55f * fade));
        g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

//==============================================================================
void LightView::paint (juce::Graphics& g)
{
    const auto w = (float) getWidth(), h = (float) getHeight();
    juce::ColourGradient glow (theme::homeGlow, w * 0.5f, h * 0.44f, theme::homeEdge, w * 0.5f, h * 1.15f, true);
    glow.addColour (0.5, theme::homeMid);
    g.setGradientFill (glow);
    g.fillAll();

    juce::Random stars (77);
    for (int i = 0; i < 90; ++i)
    {
        const auto x = stars.nextFloat() * w, y = stars.nextFloat() * h, s = stars.nextFloat();
        g.setColour (theme::text.withAlpha (0.08f + 0.28f * s));
        g.fillEllipse (x, y, 1.0f + s, 1.0f + s);
    }
}

void LightView::resized()
{
    const auto w = getWidth(), h = getHeight();
    if (w <= 0 || h <= 0)
        return;
    auto row = getLocalBounds().removeFromTop (60).reduced (16, 10);
    // What one needs while playing, and nothing else. In the smallest window it only gets narrower.
    const auto fit = juce::jmin (1.0f, (float) row.getWidth() / 766.0f);
    const auto wide = [fit] (int width) { return juce::roundToInt ((float) width * fit); };
    const auto left = [&] (juce::Component& c, int width) { c.setBounds (row.removeFromLeft (wide (width))); row.removeFromLeft (wide (8)); };
    const auto right = [&] (juce::Component& c, int width) { c.setBounds (row.removeFromRight (wide (width))); row.removeFromRight (wide (8)); };
    left (guitarButton, 180);
    left (recordButton, 110);
    left (keepButton, 140);
    right (closeButton, 84);
    right (moreButton, 84);
    right (bandButton, 120);

    caption.setBounds (20, h - 42, w - 40, 26);
    sky = getLocalBounds().withTrimmedTop (64).withTrimmedBottom (48);
    conversation.setBounds (16, sky.getBottom() - h / 4, juce::jmin (380, w / 3), h / 4);

    const auto big = juce::jlimit (90, 300, juce::jmin (w / 5, sky.getHeight() * 2 / 5));
    orb.setBounds (juce::Rectangle<int> (big * 6 / 5, big * 6 / 5).withCentre ({ w / 2, sky.getY() + sky.getHeight() * 42 / 100 }));
    tempo.setBounds (orb.getBounds().withY (orb.getBottom() + 2).withHeight (22).expanded (180, 0));
    brainLine.setBounds (tempo.getBounds().withSizeKeepingCentre (260, 24));
    tempo.setBounds (tempo.getBounds().translated (0, 24));
    youLine.setBounds (juce::Rectangle<int> (juce::jmin (700, w - 40), 24).withCentre ({ w / 2, sky.getBottom() - 14 }));
    placePlanets();
    light.setBounds (getLocalBounds());
    light.toFront (false);
}
} // namespace aurora::desktop
