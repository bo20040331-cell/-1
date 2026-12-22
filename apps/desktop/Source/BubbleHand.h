// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/hand/HandPose.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::desktop
{
/** The user's hand on the screen: a child-sized hand made of soap bubble, after
    docs/design/HAND_CONTROL.md. Thin and clear in the middle, rainbow light at
    the edge, perfectly smooth, and it bends with the user's fingers. Lies over
    the whole window and never takes the mouse. */
class BubbleHand final : public juce::Component
{
public:
    BubbleHand();

    /** @param pointer where the hand points, in this component; @param closed lights the pointer up. */
    void show (const hand::HandPose&, juce::Point<float> pointer, bool closed);
    void hide();

    /** The hand as a picture, for a hand whose wrist-to-middle-finger length is `size` pixels.
        `origin` returns where the pose's pointer is in it. */
    static juce::Image render (const hand::HandPose&, float size, juce::Point<float>& origin);

    void paint (juce::Graphics&) override;

private:
    juce::Image picture;
    juce::Point<float> pointer, origin;
    bool closed = false;
    juce::Rectangle<int> area() const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BubbleHand)
};
} // namespace aurora::desktop
