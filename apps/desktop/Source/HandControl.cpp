// SPDX-License-Identifier: AGPL-3.0-only
#include "HandControl.h"

#include <cmath>
#include <utility>

namespace aurora::desktop
{
namespace
{
    // JUCE drops touches on a computer without a touch screen, so the hand is a
    // pen: a pointer of its own, apart from the mouse. JUCE asks the system where
    // the cursor is (menus, "is it still over the button?"), so the real cursor
    // goes along with the hand.
    constexpr auto source = juce::MouseInputSource::InputSourceType::pen;
}

HandControl::HandControl (juce::Component& w) : window (w)
{
    for (auto& h : hands)
        window.addChildComponent (h.bubble);
}

HandControl::~HandControl()
{
    setEnabled (false);
}

void HandControl::setEnabled (bool shouldBeOn)
{
    if (enabled == shouldBeOn)
        return;
    enabled = shouldBeOn;
    letGo();
    leader = -1;
    lastLook = 0.0;
    for (int i = 0; i < numHands; ++i)
    {
        stopPlaying (i);
        auto& h = hands[(size_t) i];
        h.gestures.reset();
        h.state = {};
        h.usualSize = 0.0f;
        h.bubble.hide();
    }
    if (enabled)
        startTimerHz (60);
    else
        stopTimer();
}

juce::Point<float> HandControl::inWindow (hand::Point p) const
{
    return { p.x * (float) window.getWidth(), p.y * (float) window.getHeight() };
}

void HandControl::posesArrived (std::span<const hand::HandPose> poses)
{
    if (! enabled)
        return;

    const auto count = juce::jmin ((int) poses.size(), numHands);
    double now = 0.0;
    for (int i = 0; i < count; ++i)
        now = juce::jmax (now, poses[(size_t) i].time);
    const auto seconds = lastLook > 0.0 ? now - lastLook : 0.0;
    const auto sincePlaced = lastPlaced > 0.0 ? now - lastPlaced : 1.0 / 30.0;
    lastLook = lastPlaced = now;
    lastLookTicks = juce::Time::getMillisecondCounterHiRes();

    for (int i = 0; i < count; ++i)
    {
        const auto& pose = poses[(size_t) i];
        auto& h = hands[(size_t) i];
        h.state = h.gestures.update (pose);
        if (! h.state.visible)
        {
            h.usualSize = 0.0f;
            h.bubble.hide();
            stopPlaying (i);
            if (leader == i)
            {
                letGo();
                leader = -1;
            }
            continue;
        }
        const auto p = h.gestures.place (now, sincePlaced);
        h.shown = inWindow (h.state.event == hand::HandGestures::Event::press ? hand::Point { h.state.x, h.state.y } : p);

        if (pose.visible && pose.isValid())
        {
            h.open = hand::HandGestures::openness (pose);
            // Reaching forward brings the hand closer to the camera and further from the eyes.
            const auto size = juce::jmax (pose.size(), 1.3f * (pose.points[5] - pose.points[17]).length());
            const auto part = [seconds] (double time) { return (float) (1.0 - std::exp (-seconds / time)); };
            if (h.usualSize <= 0.0f)
            {
                h.usualSize = size;
                h.nearness = 1.0f;
            }
            h.usualSize += (size - h.usualSize) * part (8.0);
            h.nearness += (juce::jlimit (0.66f, 1.34f, std::pow (h.usualSize / size, 0.9f)) - h.nearness) * part (0.25);
            h.bubble.setBounds (window.getLocalBounds());
            h.bubble.show (pose, h.shown, h.state.down, h.nearness);
            h.bubble.toFront (false);
        }
        else
            h.bubble.moveTo (h.shown);
        work (i);
        if (! enabled)
            return;   // what the hand pressed may have switched it off
    }
}

/** Between two looks: the camera has fewer pictures than the screen. */
void HandControl::timerCallback()
{
    if (lastLook <= 0.0)
        return;
    const auto now = lastLook + (juce::Time::getMillisecondCounterHiRes() - lastLookTicks) * 0.001;
    const auto seconds = now - lastPlaced;
    if (seconds <= 0.004)
        return;
    lastPlaced = now;
    for (int i = 0; i < numHands && enabled; ++i)
    {
        auto& h = hands[(size_t) i];
        if (! h.state.visible)
            continue;
        h.shown = inWindow (h.gestures.place (now, seconds));
        h.bubble.moveTo (h.shown);
        h.state.event = hand::HandGestures::Event::none;
        work (i);
    }
}

void HandControl::stopPlaying (int index)
{
    auto& h = hands[(size_t) index];
    if (std::exchange (h.playing, false) && onPlay)
        onPlay (index, { h.shown, 0.0f });
}

/** Lets a hand play, press or drag where it is now. */
void HandControl::work (int index)
{
    auto& h = hands[(size_t) index];
    if (! (leader == index && touching) && isInstrumentAt && isInstrumentAt (h.shown))
    {
        if (leader == index)
            leader = -1;
        h.playing = true;
        const auto wide = h.state.down || h.state.leaving ? 0.0f : juce::jlimit (0.0f, 1.0f, (h.open - 0.3f) / 0.3f);
        const auto forward = juce::jlimit (0.5f, 1.4f, 1.0f + (1.0f - h.nearness) * 1.3f);
        if (onPlay)
            onPlay (index, { h.shown, juce::jlimit (0.0f, 1.0f, 0.75f * wide * forward) });
        return;
    }
    stopPlaying (index);

    if (leader < 0)
        leader = index;
    if (leader != index)
        return;
    const auto screen = window.localPointToGlobal (h.shown);
    const bool inside = window.getLocalBounds().toFloat().contains (h.shown);
    if (inside && ! h.state.leaving)
        juce::Desktop::setMousePosition (screen.roundToInt());
    switch (h.state.event)
    {
        case hand::HandGestures::Event::press:
            if (inside)
                touch (screen, true);
            break;
        case hand::HandGestures::Event::release:
        case hand::HandGestures::Event::cancel:
            letGo();
            break;
        case hand::HandGestures::Event::none:
            if (touching && ! h.state.leaving)
                touch (screen, true);
            break;
    }
}

void HandControl::letGo()
{
    if (std::exchange (touching, false))
        touch (lastTouch, false);
    target = nullptr;
}

/** May run anything the click does, also closing windows: touches nothing after the event. */
void HandControl::touch (juce::Point<float> screen, bool down)
{
    const auto send = [this, screen] (bool pressed)
    {
        if (auto* peer = target != nullptr ? target->getPeer() : nullptr)
            peer->handleMouseEvent (source, peer->globalToLocal (screen) / target->getDesktopScaleFactor(),
                                    pressed ? juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier) : juce::ModifierKeys(),
                                    juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                                    juce::Time::currentTimeMillis());
    };

    lastTouch = screen;
    if (down && ! touching)
    {
        // The top window there: an open menu lies over the main window.
        auto* hit = juce::Desktop::getInstance().findComponentAt (screen.roundToInt());
        target = hit != nullptr ? hit->getTopLevelComponent() : nullptr;
        touching = target != nullptr;
        send (false);   // over it first: a press goes to whatever the pointer was over
    }
    send (down);
}
} // namespace aurora::desktop
