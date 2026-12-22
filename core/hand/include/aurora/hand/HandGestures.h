// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/hand/HandPose.h"

namespace aurora::hand
{
/** Turns looks at a hand into a pointer with one button: closing the hand (thumb
    and index finger together, or a fist) presses, opening it lets go. A short
    press is a click, a press that moves is a drag. Not thread-safe. */
class HandGestures
{
public:
    enum class Event { none, press, release, cancel };   ///< cancel: the hand was lost while pressing

    struct Output
    {
        bool visible = false, down = false;
        float x = 0.0f, y = 0.0f;   ///< 0..1 across the window
        Event event = Event::none;
    };

    Output update (const HandPose&);
    void reset();

    /** How far the hand is closed: about 0.2 pinched, 1 open. */
    static float openness (const HandPose&);

    static constexpr float closeBelow = 0.30f, openAbove = 0.45f;   ///< apart, so that it does not flutter
    static constexpr int framesToClose = 3;                         ///< a tenth of a second: odd frames are not a click
    static constexpr double lostAfterSeconds = 0.3;
    static constexpr float edge = 0.15f;     ///< the picture's border, unused: the hand need not leave the view
    static constexpr float stillRadius = 0.012f;   ///< a press that moves less is a click, not a drag

private:
    Point smooth (Point target, double dt);

    Output state;
    Point position, speed, pressedAt, offset;
    double lastTime = 0.0, lastSeen = 0.0;
    int closedFrames = 0;
    bool started = false, dragging = false;
};
} // namespace aurora::hand
