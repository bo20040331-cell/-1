// SPDX-License-Identifier: AGPL-3.0-only
#include "HomeScreen.h"
#include "Theme.h"

namespace aurora::desktop
{
namespace
{
    juce::String zh (const char* utf8) { return juce::String::fromUTF8 (utf8); }

    juce::String lineFor (ParticleOrb::State state)
    {
        switch (state)
        {
            case ParticleOrb::State::listen: return zh ("在听，你弹。");
            case ParticleOrb::State::think:  return zh ("让我想一下。");
            case ParticleOrb::State::speak:  return zh ("听我说。");
            case ParticleOrb::State::play:   return zh ("我跟着你。");
            case ParticleOrb::State::rest:   break;
        }
        return zh ("我在。");
    }
}

//==============================================================================
HomeScreen::DockButton::DockButton (const juce::String& caption, Icon i) : juce::Button (caption), icon (i)
{
    setButtonText (caption);
}

void HomeScreen::DockButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    auto area = getLocalBounds().toFloat();
    if (highlighted || down || hasKeyboardFocus (false))
    {
        g.setColour (juce::Colours::white.withAlpha (down ? 0.09f : 0.05f));
        g.fillRoundedRectangle (area.reduced (2.0f), 10.0f);
    }

    const auto box = area.removeFromTop (area.getHeight() * 0.58f).withSizeKeepingCentre (24.0f, 24.0f).translated (0.0f, 4.0f);
    juce::Path p;   // drawn on a 24 x 24 grid
    switch (icon)
    {
        case Icon::add:
            p.startNewSubPath (12, 5);  p.lineTo (12, 19);
            p.startNewSubPath (5, 12);  p.lineTo (19, 12);
            break;
        case Icon::folder:
            p.startNewSubPath (3, 7);
            for (const auto& q : { juce::Point<float> (9, 7), { 11, 9 }, { 21, 9 }, { 21, 19 }, { 3, 19 } })
                p.lineTo (q);
            p.closeSubPath();
            break;
        case Icon::clock:
            p.addEllipse (4, 4, 16, 16);
            p.startNewSubPath (12, 8);  p.lineTo (12, 12);  p.lineTo (15, 14);
            break;
        case Icon::note:
            p.addEllipse (5, 15, 5, 4);
            p.addEllipse (14, 13, 5, 4);
            p.startNewSubPath (10, 17);  p.lineTo (10, 6);  p.lineTo (19, 4);  p.lineTo (19, 15);
            break;
        case Icon::sliders:
            for (const auto& q : { juce::Point<float> (9, 7), { 15, 12 }, { 8, 17 } })
            {
                p.startNewSubPath (4, q.y);        p.lineTo (q.x - 2, q.y);
                p.startNewSubPath (q.x + 2, q.y);  p.lineTo (20, q.y);
                p.addEllipse (q.x - 2, q.y - 2, 4, 4);
            }
            break;
        case Icon::spark:
            p.startNewSubPath (12, 3);
            p.quadraticTo (12, 12, 21, 12);  p.quadraticTo (12, 12, 12, 21);
            p.quadraticTo (12, 12, 3, 12);   p.quadraticTo (12, 12, 12, 3);
            p.closeSubPath();
            break;
    }
    p.applyTransform (juce::AffineTransform::scale (box.getWidth() / 24.0f).translated (box.getX(), box.getY()));
    if (getToggleState())
    {
        g.setColour (theme::accent.withAlpha (0.45f));
        g.fillPath (p);
    }
    g.setColour (icon == Icon::add ? theme::wineSoft : theme::accent);
    g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setColour (highlighted ? theme::text : theme::dimText);
    g.setFont (juce::FontOptions (15.0f));
    g.drawText (getButtonText(), area, juce::Justification::centred, false);
}

//==============================================================================
juce::String HomeScreen::greetingFor (int hour)
{
    return zh (hour < 5 ? "夜深了，今天想做什么？" : hour < 11 ? "早安，今天想做什么？"
             : hour < 18 ? "午安，今天想做什么？" : "晚安，今天想做什么？");
}

HomeScreen::HomeScreen()
    : newButton (zh ("新建"), DockButton::Icon::add), openButton (zh ("打开"), DockButton::Icon::folder),
      recentButton (zh ("接着做"), DockButton::Icon::clock), lightButton (zh ("即兴工作室"), DockButton::Icon::note),
      claudeButton (zh ("交给 Claude"), DockButton::Icon::spark), settingsButton (zh ("音讯设置"), DockButton::Icon::sliders)
{
    setOpaque (true);

    const auto setUp = [this] (juce::Label& label, float size, juce::Colour colour, juce::Justification justification)
    {
        label.setFont (juce::FontOptions (size));
        label.setColour (juce::Label::textColourId, colour);
        label.setJustificationType (justification);
        label.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (label);
    };
    addAndMakeVisible (orb);
    setUp (clock, 54.0f, theme::text, juce::Justification::centred);
    setUp (greeting, 17.0f, theme::dimText, juce::Justification::centred);
    setUp (spokenLine, 18.0f, theme::dimText, juce::Justification::centred);
    setUp (brainLine, 15.0f, theme::dimText, juce::Justification::centred);

    setUp (connectionLine, 14.0f, theme::dimText, juce::Justification::centred);
    connectButton.setColour (juce::TextButton::buttonColourId, theme::button);
    connectButton.setColour (juce::TextButton::textColourOffId, theme::text);
    connectButton.onClick = [this] { if (onConnect) onConnect(); };
    addChildComponent (connectButton);

    newButton.onClick = [this] { if (onNew) onNew(); };
    openButton.onClick = [this] { if (onOpen) onOpen(); };
    recentButton.onClick = [this] { showRecentMenu(); };
    lightButton.onClick = [this] { if (onLight) onLight(); };
    claudeButton.onClick = [this] { if (onClaude) onClaude(); };
    settingsButton.onClick = [this] { if (onSettings) onSettings(); };
    for (auto* b : { &newButton, &openButton, &recentButton, &lightButton, &claudeButton, &settingsButton })
        addAndMakeVisible (b);

    resumeButton.setColour (juce::TextButton::buttonColourId, theme::button);
    resumeButton.setColour (juce::TextButton::textColourOffId, theme::text);
    resumeButton.onClick = [this] { if (onResume) onResume(); };
    addChildComponent (resumeButton);

    spokenLine.setText (lineFor (state), juce::dontSendNotification);
    showBrain();
    updateClock();
}

void HomeScreen::setState (ParticleOrb::State newState, AuroraPresence newPresence)
{
    orb.setState (newState);
    if (state != newState)
    {
        state = newState;
        spokenLine.setText (lineFor (state), juce::dontSendNotification);
    }
    if (presence != newPresence)
    {
        presence = newPresence;
        showBrain();
    }
}

void HomeScreen::showBrain()
{
    showAuroraPresence (presence, brainLine, orb);
}

void HomeScreen::setAgents (const std::vector<AgentInfo>& agents)
{
    std::vector<AgentInfo> connectedOnes;
    for (const auto& a : agents)
        if (a.connected)
            connectedOnes.push_back (a);

    bool same = connectedOnes.size() == planets.size();
    for (size_t i = 0; same && i < planets.size(); ++i)
        same = planets[i]->getInfo() == connectedOnes[i];
    if (same)
        return;

    planets.clear();
    for (const auto& a : connectedOnes)
    {
        auto p = std::make_unique<PlanetButton> (a);
        p->setReducedMotion (reducedMotion);
        p->onClick = [this, id = a.id] { if (onAgent) onAgent (id); };
        addAndMakeVisible (*p);
        planets.push_back (std::move (p));
    }
    placePlanets();
}

void HomeScreen::setConnections (const juce::String& line, bool canConnect)
{
    if (line == connectionLine.getText() && canConnect == connectButton.isVisible())
        return;
    connectionLine.setText (line, juce::dontSendNotification);
    connectionLine.setTooltip (line);
    connectButton.setVisible (canConnect);
    placeConnections();
}

/** One row between Aurora's own line and the dock: the words, then the button. */
void HomeScreen::placeConnections()
{
    auto row = juce::Rectangle<int> (0, dock.getY() - 32, getWidth(), 28).reduced (16, 0);
    if (! connectButton.isVisible())
    {
        connectionLine.setBounds (row);
        return;
    }
    const auto words = juce::roundToInt (juce::GlyphArrangement::getStringWidth (connectionLine.getFont(), connectionLine.getText())) + 24;
    row = row.withSizeKeepingCentre (juce::jmin (row.getWidth(), words + 96), 28);
    connectButton.setBounds (row.removeFromRight (90));
    connectionLine.setBounds (row.withTrimmedRight (6));
}

void HomeScreen::setReducedMotion (bool reduced)
{
    reducedMotion = reduced;
    orb.setReducedMotion (reduced);
    for (auto& p : planets)
        p->setReducedMotion (reduced);
}

/** Beside the orb, left and right in turn, at a height and distance of its own. */
void HomeScreen::placePlanets()
{
    const auto centre = orb.getBounds().getCentre().toFloat();
    const auto radius = (float) orb.getWidth() / 2.7f;
    static constexpr float heights[] { -0.35f, 0.30f, 0.75f, -0.85f };
    for (size_t i = 0; i < planets.size(); ++i)
    {
        juce::Random random (PlanetButton::seedFor (planets[i]->getInfo().id));
        const auto side = i % 2 == 0 ? 1.0f : -1.0f;
        const auto column = (float) (i / 8);
        const auto size = 84 + random.nextInt (30);
        const auto x = centre.x + side * (radius * (1.62f + 0.18f * random.nextFloat()) + 110.0f * column);
        const auto y = centre.y + radius * (heights[(i / 2) % 4] + (side < 0.0f ? 0.12f : 0.0f));
        planets[i]->setBounds (juce::Rectangle<float> (118.0f, (float) (size + PlanetButton::labelHeight))
                                   .withCentre ({ x, y }).toNearestInt().constrainedWithin (getLocalBounds()));
    }
}

void HomeScreen::showRecentMenu()
{
    juce::PopupMenu menu;
    for (int i = 0; i < recentPaths.size(); ++i)
        menu.addItem (i + 1, juce::File (recentPaths[i]).getFileNameWithoutExtension());
    if (recentPaths.isEmpty())
        menu.addItem (1000, zh ("还没有最近的专案"), false);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&recentButton),
                        [safe = juce::Component::SafePointer<HomeScreen> (this), paths = recentPaths] (int id)
    {
        if (safe != nullptr && id > 0 && id <= paths.size() && safe->onRecent)
            safe->onRecent (juce::File (paths[id - 1]));
    });
}

void HomeScreen::visibilityChanged()
{
    if (isVisible())
    {
        updateClock();
        startTimer (1000);
    }
    else
    {
        stopTimer();
    }
}

void HomeScreen::timerCallback() { updateClock(); }

void HomeScreen::setClaudeActing (bool acting)
{
    claudeButton.setToggleState (acting, juce::dontSendNotification);
    claudeButton.setButtonText (zh (acting ? "Claude 能动手" : "交给 Claude"));
}

void HomeScreen::updateClock()
{
    const auto now = juce::Time::getCurrentTime();
    clock.setText (now.formatted ("%H:%M"), juce::dontSendNotification);
    greeting.setText (greetingFor (now.getHours()), juce::dontSendNotification);
}

void HomeScreen::resized()
{
    const auto w = getWidth(), h = getHeight();
    if (w <= 0 || h <= 0)
        return;

    const auto radius = juce::jmin ((float) w * 0.36f, (float) h * 0.27f);
    const auto orbHeight = radius * 2.45f;
    orb.setBounds (juce::Rectangle<float> ((float) w * 0.5f - radius * 1.35f, (float) h * 0.47f - orbHeight * 0.47f,
                                           radius * 2.7f, orbHeight).toNearestInt());

    const auto top = juce::jlimit (8, 48, h / 20);
    clock.setBounds (0, top, w, 56);
    greeting.setBounds (0, top + 54, w, 26);
    resumeButton.setBounds (16, 44, 120, 36);

    dock = juce::Rectangle<int> (juce::jmin (720, w), 88).withPosition ((w - juce::jmin (720, w)) / 2, h - 88);
    spokenLine.setBounds (0, juce::jmin (juce::roundToInt ((float) h * 0.78f), dock.getY() - 86), w, 28);
    brainLine.setBounds (0, spokenLine.getBottom(), w, 24);
    placeConnections();
    const auto each = juce::jmin (110, dock.getWidth() / 6);
    auto row = dock.withSizeKeepingCentre (each * 6, 76);
    for (auto* b : { &newButton, &openButton, &recentButton, &lightButton, &claudeButton, &settingsButton })
        b->setBounds (row.removeFromLeft (each));

    placePlanets();
    drawBackground();
}

void HomeScreen::drawBackground()
{
    // The orb repaints 30 times a second over this, so it is drawn once.
    const auto w = (float) getWidth(), h = (float) getHeight();
    background = juce::Image (juce::Image::RGB, getWidth(), getHeight(), false);
    juce::Graphics g (background);

    juce::ColourGradient sky (theme::homeGlow, w * 0.5f, h * 0.42f, theme::homeEdge, w * 0.5f + juce::jmax (w, h) * 0.65f, h * 0.42f, true);
    sky.addColour (0.45, theme::homeMid);
    g.setGradientFill (sky);
    g.fillAll();

    juce::Random random (0x41555242);
    for (int i = 0; i < 70; ++i)
    {
        const auto x = random.nextFloat() * w, y = random.nextFloat() * h, bright = random.nextFloat();
        g.setColour (theme::text.withAlpha (0.10f + 0.32f * bright));
        g.fillEllipse (x, y, 1.0f + bright, 1.0f + bright);
    }

    juce::Path shape;
    const auto d = dock.toFloat();
    shape.addRoundedRectangle (d.getX(), d.getY(), d.getWidth(), d.getHeight() + 40.0f, d.getWidth() * 0.5f, 46.0f, true, true, false, false);
    g.setGradientFill ({ theme::controlStrip, 0.0f, d.getY(), juce::Colour (0xff262230), 0.0f, d.getBottom(), false });
    g.fillPath (shape);
}

void HomeScreen::paint (juce::Graphics& g)
{
    g.drawImageAt (background, 0, 0);
}
} // namespace aurora::desktop
