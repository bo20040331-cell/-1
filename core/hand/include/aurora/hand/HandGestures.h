// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/hand/HandPose.h"

namespace aurora::hand
{
/** Turns looks at a hand into a pointer with one button: closing the hand (thumb
    and index finger together, or a fist) presses, opening it lets go. A short
    press is a click, a press that moves is a drag. One per hand. Not thread-safe.

    The pointer works like a good mouse, not like a map of the picture: a slow
    hand is precise, a quick one gets across the screen, wherever the hand is.
    It may go over the window's edge, as somebody steps out of a mirror. */
class HandGestures
{
public:
    enum class Event { none, press, release, cancel };   ///< cancel: the hand was lost while pressing

    struct Output
    {
        bool visible = false, down = false;
        bool leaving = false;       ///< out of the camera's sight, on its way over the edge
        float x = 0.0f, y = 0.0f;   ///< 0..1 across the window; up to `beyond` outside it
        Event event = Event::none;
        bool isInside() const noexcept { return visible && x >= 0.0f && x <= 1.0f && y >= 0.0f && y <= 1.0f; }
    };

    Output update (const HandPose&);
    void reset();

    /** Where to show the hand now, between two looks: the camera is a little late
        and has few pictures. @param seconds since the last call */
    Point place (double now, double seconds);

    /** How far the hand is closed: about 0.2 pinched, 0.6 open. */
    static float openness (const HandPose&);

    static constexpr float closeBelow = 0.32f, openAbove = 0.48f;   ///< apart, so that it does not flutter
    static constexpr double closeSeconds = 0.06, openSeconds = 0.07; ///< one odd picture is neither a click nor a drop
    static constexpr double lostAfterSeconds = 0.7, leavingSeconds = 0.9;
    static constexpr float edge = 0.2f;            ///< the picture's border: the window's edge lies inside it
    static constexpr float beyond = 0.5f;
    static constexpr float stillRadius = 0.016f;   ///< a press that moves less is a click, not a drag
    static constexpr float slipRadius = 0.045f;    ///< the same for the first moment: closing the fingers moves the hand
    static constexpr double slipSeconds = 0.35;

private:
    void lost (double time);

    Output state;
    Point hand, raw, at, speed, quick, reach { 1.0f, 1.0f }, pressedAt, offset, away, shown;
    float size = 0.2f, gain = 1.0f, aspect = 4.0f / 3.0f;
    double lastTime = 0.0, lastSeen = 0.0, closedSince = -1.0, openSince = -1.0, pressedTime = 0.0, pause = 0.033;
    bool started = false, ready = false, dragging = false, hasShown = false;
};
} // namespace aurora::hand
