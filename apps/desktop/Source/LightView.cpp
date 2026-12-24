// SPDX-License-Identifier: AGPL-3.0-only
#include "LightView.h"
#include "Theme.h"

#include <cmath>

namespace aurora::desktop
{
namespace
{
    juce::String zh (const char* utf8) { return juce::String::fromUTF8 (utf8); }

    constexpr const char* playerNames[] { "鼓手", "贝斯手", "钢琴手", "弦乐手" };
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

    AgentInfo playerInfo (size_t i, bool plays)
    {
        return { playerIds[i], AgentInfo::player, zh (playerNames[i]), zh (plays ? "点一下，先休息" : "休息中，点一下回来"), plays };
    }
}

LightView::LightView (jam::LightInstrument& i) : instrument (i)
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setTitle (zh ("光琴"));
    orb.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (orb);
    for (size_t p = 0; p < planets.size(); ++p)
    {
        planets[p] = std::make_unique<PlanetButton> (playerInfo (p, true));
        planets[p]->onClick = [this, p]
        {
            const bool plays = ! instrument.getPlayer ((jam::Player) p);
            instrument.setPlayer ((jam::Player) p, plays);
            planets[p]->setInfo (playerInfo (p, plays));
            caption.setText (zh (playerNames[p]) + zh (plays ? "回来了。" : "先休息。"), juce::dontSendNotification);
        };
        addAndMakeVisible (*planets[p]);
        colours[p] = ParticleOrb::Style::planet (PlanetButton::seedFor (playerIds[p])).high;
    }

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

    lowerButton.setTitle (zh ("降半音"));
    higherButton.setTitle (zh ("升半音"));
    const auto shift = [this] (int by)
    {
        auto k = instrument.getKey();
        k.tonic = (k.tonic + by + 12) % 12;
        instrument.setKey (k);
        showSettings();
    };
    lowerButton.onClick = [shift] { shift (-1); };
    higherButton.onClick = [shift] { shift (1); };
    keyButton.onClick = [this]
    {
        auto k = instrument.getKey();
        k.minor = ! k.minor;
        instrument.setKey (k);
        showSettings();
    };
    voiceButton.onClick = [this]
    {
        instrument.setVoice ((jam::VoiceKind) (((int) instrument.getVoice() + 1) % jam::numVoiceKinds));
        for (auto& h : hands)
            h.guide.reset();
        showSettings();
    };
    bandButton.onClick = [this]
    {
        if (instrument.getShown().playing)
            instrument.stopBand();
        else
            instrument.startBand();
    };
    cameraButton.onClick = [this] { if (onCamera) onCamera(); };
    midiButton.setTooltip (zh ("把团员弹的音送到别的乐器，例如 iPad 上的 GarageBand"));
    midiButton.onClick = [this] { showMidiMenu(); };
    closeButton.setButtonText (zh ("收起"));
    closeButton.setColour (juce::TextButton::buttonColourId, theme::wine);
    closeButton.onClick = [this] { if (onClose) onClose(); };
    for (auto* b : { &lowerButton, &keyButton, &higherButton, &voiceButton, &bandButton, &cameraButton, &closeButton })
    {
        b->setWantsKeyboardFocus (true);
        addAndMakeVisible (b);
    }
    midiButton.setWantsKeyboardFocus (true);
    addChildComponent (midiButton);
    addAndMakeVisible (light);
    setCameraOn (false);
    showSettings();
}

LightView::~LightView()
{
    instrument.setOpen (false);
}

void LightView::showSettings()
{
    keyButton.setButtonText (keyName (instrument.getKey()));
    voiceButton.setButtonText (zh (voiceNames[(int) instrument.getVoice()]));
    if (midiOutput != nullptr)
        midiButton.setButtonText (midiOutput->isOpen() ? "MIDI: " + midiOutput->getName() : zh ("MIDI 输出"));
}

void LightView::setMidiOutput (MidiBandOutput* out, jam::MidiTap* tap)
{
    midiOutput = out;
    midiTap = tap;
    midiButton.setVisible (out != nullptr && tap != nullptr);
    showSettings();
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
        showSettings();
    });
    for (const auto& port : ports)
        menu.addItem (port.name, true, midiOutput->getIdentifier() == port.identifier, [this, id = port.identifier, name = port.name]
        {
            if (! midiOutput->open (id))
                showMessage (zh ("打不开 ") + name + zh ("，换一个试试"));
            showSettings();
        });
    if (ports.isEmpty())
        menu.addItem (zh ("找不到 MIDI 输出。要连 iPad，先在电脑装网络 MIDI（见说明）"), false, false, [] {});

    menu.addSectionHeader (zh ("谁的音送出去"));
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

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&midiButton));
}

void LightView::settingsChanged()
{
    showSettings();
    for (size_t p = 0; p < planets.size(); ++p)
        planets[p]->setInfo (playerInfo (p, instrument.getPlayer ((jam::Player) p)));
}

void LightView::setCameraOn (bool on)
{
    cameraButton.setButtonText (zh (on ? "关掉相机" : "开相机，用手弹"));
}

void LightView::setReducedMotion (bool reduced)
{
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
    instrument.setOpen (shouldBeOpen);
    setVisible (shouldBeOpen);
    if (shouldBeOpen)
    {
        caption.setText (zh ("手张开就出声，越高音越高。你停下来，他们就接你的话。没开相机，用滑鼠按住拖也行。"), juce::dontSendNotification);
        lastRefresh = 0.0;
        startTimerHz (60);
        if (isShowing())
            grabKeyboardFocus();
    }
    else
        stopTimer();
}

bool LightView::isSkyAt (juce::Point<float> p) const
{
    return isVisible() && p.y > (float) sky.getY() && p.y < (float) getHeight() && p.x > 0.0f && p.x < (float) getWidth();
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

void LightView::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isLeftButtonDown() && isSkyAt (e.position))
        play (0, e.position, 0.6f);
}
void LightView::mouseDrag (const juce::MouseEvent& e) { if (hands[0].loud > 0.0f) play (0, e.position, 0.6f); }
void LightView::mouseUp (const juce::MouseEvent& e)   { play (0, e.position, 0.0f); }

bool LightView::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey || ! onClose)
        return false;
    onClose();
    return true;
}

//==============================================================================
void LightView::timerCallback() { refresh(); }

juce::Point<float> LightView::placeOf (int whom) const
{
    return whom < 0 ? juce::Point<float> ((float) getWidth() * 0.5f, (float) sky.getBottom() - 10.0f)
                    : planets[(size_t) whom]->getBounds().toFloat().getCentre().translated (0.0f, -(float) PlanetButton::labelHeight * 0.5f);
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
        const auto planet = placeOf (who);
        const auto reach = (float) planets[(size_t) who]->getWidth() * 0.42f;
        addDot (who, { planet.x + (planet.x < (float) getWidth() * 0.5f ? reach : -reach), speakerY }, 0.6f, colours[(size_t) who]);
    }
    lastSpeaker = who;
    for (size_t p = 0; p < planets.size(); ++p)
        planets[p]->setSounding ((int) p == who ? 1.0f : 0.0f);

    if (shown.exchange.count != exchanges)
    {
        exchanges = shown.exchange.count;
        const auto from = shown.exchange.from, to = shown.exchange.to;
        threads.push_back ({ from, to, time });
        if (to >= 0)
            caption.setText (zh (playerNames[to]) + (from < 0 ? zh ("接你的话。") : zh ("回") + zh (playerNames[from]) + zh ("。")),
                             juce::dontSendNotification);
    }

    orb.setState (shown.playing ? ParticleOrb::State::play : ParticleOrb::State::rest);
    orb.setBeat (shown.step / 4.0, shown.playing);
    bandButton.setButtonText (zh (shown.playing ? "他们先停" : "他们开始"));
    tempo.setText (shown.playing ? zh ("每分钟 92 拍") : juce::String(), juce::dontSendNotification);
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
    closeButton.setBounds (row.removeFromRight (84));
    row.removeFromRight (16);
    cameraButton.setBounds (row.removeFromRight (150));
    row.removeFromRight (8);
    bandButton.setBounds (row.removeFromRight (100));
    row.removeFromRight (8);
    if (midiButton.isVisible())
    {
        midiButton.setBounds (row.removeFromRight (150));
        row.removeFromRight (8);
    }
    row.removeFromRight (8);
    voiceButton.setBounds (row.removeFromRight (84));
    row.removeFromRight (8);
    higherButton.setBounds (row.removeFromRight (44));
    row.removeFromRight (4);
    keyButton.setBounds (row.removeFromRight (96));
    row.removeFromRight (4);
    lowerButton.setBounds (row.removeFromRight (44));

    caption.setBounds (20, h - 56, w - 40, 30);
    sky = getLocalBounds().withTrimmedTop (64).withTrimmedBottom (64);

    // Everybody in a half circle around you.
    const auto big = juce::jlimit (90, 300, juce::jmin (w / 5, sky.getHeight() * 2 / 5));
    orb.setBounds (juce::Rectangle<int> (big * 6 / 5, big * 6 / 5).withCentre ({ w / 2, sky.getY() + sky.getHeight() * 42 / 100 }));
    tempo.setBounds (orb.getBounds().withY (orb.getBottom() + 2).withHeight (22).expanded (40, 0));
    static constexpr float seats[][2] { { 0.12f, 0.62f }, { 0.27f, 0.22f }, { 0.73f, 0.22f }, { 0.88f, 0.62f } };
    const auto size = juce::jlimit (80, 190, juce::jmin (w / 8, sky.getHeight() / 3));
    for (size_t i = 0; i < planets.size(); ++i)
        planets[i]->setBounds (juce::Rectangle<int> (juce::jmax (110, size), size + PlanetButton::labelHeight)
                                   .withCentre ({ juce::roundToInt (seats[i][0] * (float) w), sky.getY() + juce::roundToInt (seats[i][1] * (float) sky.getHeight()) }));
    light.setBounds (getLocalBounds());
    light.toFront (false);
}
} // namespace aurora::desktop
