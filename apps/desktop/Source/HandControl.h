// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "BubbleHand.h"
#include "aurora/hand/HandGestures.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <span>

namespace aurora::desktop
{
/** Works AURORA with the hands in front of the camera, next to mouse and keyboard.
    Hand poses go in; the mouse cursor follows one hand, and presses and drags
    go to AURORA's own windows only, so every button, fader, clip and orb reacts
    as it does to the mouse. It cannot click in other programs. The computer has
    one mouse cursor, so only one hand at a time presses; both may play an
    instrument. Message thread only.

    Where the poses come from (the camera) is not its business. */
class HandControl final : private juce::Timer
{
public:
    static constexpr int numHands = 2;

    /** What an instrument hears of a hand. */
    struct Playing
    {
        juce::Point<float> position;   ///< in the window
        float loudness = 0.0f;         ///< 0..1: open and reached forward is loud, a fist is silent
    };

    /** @param window the component the hands move over; they are drawn on top of it. */
    explicit HandControl (juce::Component& window);
    ~HandControl() override;

    void setEnabled (bool);
    bool isEnabled() const noexcept { return enabled; }

    /** One look at the hands; a hand keeps its place in the list. */
    void posesArrived (std::span<const hand::HandPose>);
    const hand::HandGestures::Output& getState (int index = 0) const noexcept { return hands[(size_t) index].state; }
    BubbleHand& getBubble (int index = 0) noexcept { return hands[(size_t) index].bubble; }

    /** Where the hands play instead of pressing, in the window. Unset: nowhere. */
    std::function<bool (juce::Point<float>)> isInstrumentAt;
    std::function<void (int hand, const Playing&)> onPlay;

private:
    struct Hand
    {
        BubbleHand bubble;
        hand::HandGestures gestures;
        hand::HandGestures::Output state;
        juce::Point<float> shown;               ///< in the window
        float open = 0.0f, usualSize = 0.0f, nearness = 1.0f;
        bool playing = false;
    };

    void timerCallback() override;
    void place (int index, double now, double seconds);
    void work (int index);
    void stopPlaying (int index);
    juce::Point<float> inWindow (hand::Point) const;
    void touch (juce::Point<float> screenPosition, bool down);
    void letGo();

    juce::Component& window;
    std::array<Hand, numHands> hands;
    int leader = -1;                            ///< the hand that has the mouse cursor
    juce::Component::SafePointer<juce::Component> target;   ///< the desktop window that got the press
    juce::Point<float> lastTouch;
    double lastLook = 0.0, lastLookTicks = 0.0, lastPlaced = 0.0;
    bool enabled = false, touching = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HandControl)
};
} // namespace aurora::desktop
