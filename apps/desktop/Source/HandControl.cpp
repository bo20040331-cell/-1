// SPDX-License-Identifier: AGPL-3.0-only
#include "HandControl.h"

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
    window.addChildComponent (bubble);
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
    gestures.reset();
    state = {};
    bubble.hide();
}

void HandControl::poseArrived (const hand::HandPose& pose)
{
    if (! enabled)
        return;

    state = gestures.update (pose);
    const auto local = juce::Point<float> (state.x * (float) window.getWidth(), state.y * (float) window.getHeight());
    if (! state.visible)
    {
        letGo();
        bubble.hide();
        return;
    }

    bubble.setBounds (window.getLocalBounds());
    if (pose.visible && pose.isValid())
        bubble.show (pose, local, state.down);
    bubble.toFront (false);

    const auto screen = window.localPointToGlobal (local);
    juce::Desktop::setMousePosition (screen.roundToInt());
    switch (state.event)
    {
        case hand::HandGestures::Event::press:   touch (screen, true); break;
        case hand::HandGestures::Event::release:
        case hand::HandGestures::Event::cancel:  letGo(); break;
        case hand::HandGestures::Event::none:
            if (touching)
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
