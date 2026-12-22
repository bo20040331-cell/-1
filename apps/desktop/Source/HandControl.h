// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "BubbleHand.h"
#include "aurora/hand/HandGestures.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::desktop
{
/** Works AURORA with a hand in front of the camera, next to mouse and keyboard.
    Hand poses go in; the mouse cursor follows the hand, and presses and drags
    go to AURORA's own windows only, so every button, fader, clip and orb reacts
    as it does to the mouse. It cannot click in other programs. Message thread only.

    Where the poses come from (the camera) is not its business. */
class HandControl final
{
public:
    /** @param window the component the hand moves over; the hand is drawn on top of it. */
    explicit HandControl (juce::Component& window);
    ~HandControl();

    void setEnabled (bool);
    bool isEnabled() const noexcept { return enabled; }

    void poseArrived (const hand::HandPose&);
    const hand::HandGestures::Output& getState() const noexcept { return state; }
    BubbleHand& getBubble() noexcept { return bubble; }

private:
    void touch (juce::Point<float> screenPosition, bool down);
    void letGo();

    juce::Component& window;
    BubbleHand bubble;
    hand::HandGestures gestures;
    hand::HandGestures::Output state;
    juce::Component::SafePointer<juce::Component> target;   ///< the desktop window that got the press
    juce::Point<float> lastTouch;
    bool enabled = false, touching = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HandControl)
};
} // namespace aurora::desktop
