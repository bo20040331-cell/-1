// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/hand/HandGestures.h"

#include <algorithm>
#include <numbers>

namespace aurora::hand
{
float HandGestures::openness (const HandPose& p)
{
    const auto size = std::max (0.01f, p.size());
    const auto pinch = (p.points[4] - p.points[8]).length() / size;

    // A fist: every fingertip is folded back past its own middle joint. Compared
    // with that joint, not with the hand's size: a hand that leans towards the
    // camera looks short, but its fingers are still straight.
    float straightest = 0.0f;
    for (const std::size_t tip : { std::size_t { 8 }, std::size_t { 12 }, std::size_t { 16 }, std::size_t { 20 } })
        straightest = std::max (straightest, (p.points[tip] - p.points[0]).length()
                                               / std::max (0.001f, (p.points[tip - 2] - p.points[0]).length()));
    const auto fist = (straightest - 0.61f) * 0.88f;   // 0.3 at 0.95, 0.45 at 1.12
    return std::max (0.0f, std::min (pinch, fist));
}

void HandGestures::reset()
{
    *this = {};
}

/** One Euro filter: steady when the hand is still, quick when it moves. */
Point HandGestures::smooth (Point target, double dt)
{
    const auto alpha = [dt] (float cutoff)
    {
        const auto r = 2.0f * std::numbers::pi_v<float> * cutoff * (float) dt;
        return r / (r + 1.0f);
    };
    const auto moved = (target - position) * (float) (1.0 / dt);
    speed = speed + (moved - speed) * alpha (1.0f);
    position = position + (target - position) * alpha (1.2f + 6.0f * speed.length());
    return position;
}

HandGestures::Output HandGestures::update (const HandPose& pose)
{
    state.event = Event::none;
    if (! std::isfinite (pose.time) || (started && pose.time <= lastTime))
        return state;   // out of order: nothing new

    if (! pose.visible || ! pose.isValid())
    {
        lastTime = pose.time;
        if (state.visible && pose.time - lastSeen > lostAfterSeconds)
        {
            const bool wasDown = state.down;
            const auto last = state;
            reset();
            state.x = last.x;
            state.y = last.y;
            state.event = wasDown ? Event::cancel : Event::none;
        }
        return state;
    }

    const auto p = pose.pointer();
    const Point target { (p.x / pose.aspect - edge) / (1.0f - 2.0f * edge), (p.y - edge) / (1.0f - 2.0f * edge) };
    if (! state.visible)
    {
        position = target;
        speed = {};
        closedFrames = 0;
    }
    else
        smooth (target, std::clamp (pose.time - lastTime, 0.001, 0.2));
    started = true;
    lastTime = lastSeen = pose.time;
    state.visible = true;

    const auto open = openness (pose);
    if (! state.down)
    {
        closedFrames = open < closeBelow ? closedFrames + 1 : 0;
        if (closedFrames >= framesToClose)
        {
            state.down = true;
            state.event = Event::press;
            pressedAt = position;
            offset = {};
            dragging = false;
        }
    }
    else if (open > openAbove)
    {
        state.down = false;
        state.event = Event::release;   // where the press or drag was, not where the opening hand is
        closedFrames = 0;
        return state;
    }

    auto shown = position;
    if (state.down)
    {
        if (! dragging && (position - pressedAt).length() > stillRadius)
        {
            dragging = true;
            offset = pressedAt - position;   // starts from where it was, without a jump
        }
        shown = dragging ? position + offset : pressedAt;
    }
    state.x = std::clamp (shown.x, 0.0f, 1.0f);
    state.y = std::clamp (shown.y, 0.0f, 1.0f);
    return state;
}
} // namespace aurora::hand
