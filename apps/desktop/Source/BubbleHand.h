// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/hand/HandPose.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::desktop
{
/** One hand of the user on the screen: a child-sized hand made of soap bubble, after
    docs/design/HAND_CONTROL.md. Thin and clear in the middle, rainbow light at
    the edge, perfectly smooth, and it bends with the user's fingers.

    Seen through the user's own eyes, not in a mirror: it reaches in from below,
    its fingers point into the screen, and it gets smaller as the user reaches
    further. Lies over the whole window and never takes the mouse. */
class BubbleHand final : public juce::Component
{
public:
    BubbleHand();

    /** @param pointer where the hand points, in this component
        @param closed lights the pointer up
        @param nearness 1 is the usual distance from the eyes, less is further away */
    void show (const hand::HandPose&, juce::Point<float> pointer, bool closed, float nearness = 1.0f);
    /** The same hand somewhere else, between two looks of the camera. */
    void moveTo (juce::Point<float> pointer);
    void hide();

    /** The hand as a picture, for a hand whose wrist-to-middle-finger length is `size` pixels.
        `body` points from the hand towards the user; `origin` returns where the pose's pointer is in it. */
    static juce::Image render (const hand::HandPose&, float size, juce::Point<float> body, juce::Point<float>& origin);

    void paint (juce::Graphics&) override;

private:
    juce::Image picture;
    juce::Point<float> pointer, origin;
    bool closed = false;
    juce::Rectangle<int> area() const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BubbleHand)
};
} // namespace aurora::desktop
