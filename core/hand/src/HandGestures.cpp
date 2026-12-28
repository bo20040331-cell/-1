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

/** Out of the camera's sight is like stepping out of a mirror: the hand goes on
    the way it was going, over the edge, and does not stop half way. */
void HandGestures::lost (double time)
{
    if (! state.visible)
        return;
    const auto gone = time - lastSeen;
    if (! state.leaving && gone > 0.1)
    {
        const auto side = [] (float place, float moving)
        {
            const auto p = place + 0.15f * std::clamp (moving, -1.0f, 1.0f);
            return p < 0.22f ? -1.0f : p > 0.78f ? 1.0f : 0.0f;
        };
        const Point to { side (raw.x / aspect, quick.x), side (raw.y, quick.y) };
        if (to.length() > 0.0f)
        {
            state.leaving = true;
            away = { to.x * std::clamp (std::abs (quick.x / reach.x), 0.9f, 2.5f),
                     to.y * std::clamp (std::abs (quick.y / reach.y), 0.9f, 2.5f) };
        }
    }
    if (gone > (state.leaving ? leavingSeconds : lostAfterSeconds))
    {
        const auto last = state;
        reset();
        started = true;
        lastTime = time;
        state.x = last.x;
        state.y = last.y;
        state.event = last.down ? Event::cancel : Event::none;
    }
}

HandGestures::Output HandGestures::update (const HandPose& pose)
{
    state.event = Event::none;
    if (! std::isfinite (pose.time) || (started && pose.time <= lastTime))
        return state;   // out of order: nothing new

    const auto now = pose.time;
    if (! pose.visible || ! pose.isValid())
    {
        const auto before = lastTime;
        lastTime = now;
        if (started && before > 0.0)
            lost (now);
        return state;
    }

    const bool fresh = ! state.visible;
    const auto q = pose.pointer();
    const auto dt = std::clamp (now - lastTime, 0.001, 0.2);
    const auto alpha = [dt] (float cutoff)
    {
        const auto r = 2.0f * std::numbers::pi_v<float> * cutoff * (float) dt;
        return r / (r + 1.0f);
    };
    aspect = pose.aspect;

    const auto before = hand;
    if (fresh)
    {
        size = pose.size();
        hand = raw = q;
        speed = quick = {};
        closedSince = openSince = -1.0;
        ready = false;
        pause = 0.033;
    }
    else
    {
        if (! state.down)
            size += (pose.size() - size) * (1.0f - (float) std::exp (-dt / 1.5));
        const auto per = 1.0f / (float) dt;
        speed = speed + ((q - hand) * per - speed) * alpha (1.0f);     // steady when still, quick when moving
        const auto moved = (q - raw) * per;
        const auto follow = [] (float old, float v, float a)
        {
            const auto to = old + (v - old) * a;                       // never faster than the hand itself
            return v * to <= 0.0f ? 0.0f : std::copysign (std::min (std::abs (to), std::abs (v) * 1.15f), to);
        };
        quick = { follow (quick.x, moved.x, alpha (5.0f)), follow (quick.y, moved.y, alpha (5.0f)) };
        const auto k = alpha (1.6f + 14.0f * std::hypot (speed.x / reach.x, speed.y / reach.y));
        hand = hand + (q - hand) * k;
        raw = q;
        pause += (std::clamp (now - lastSeen, 0.01, 0.09) - pause) * 0.2;
    }

    // How far the hand has to go for the whole screen.
    const auto pace = quick.length() / std::max (0.05f, size);
    const auto wantedGain = 0.5f + 0.5f * std::clamp ((pace - 0.6f) / 2.4f, 0.0f, 1.0f);
    gain = fresh ? wantedGain : gain + (wantedGain - gain) * alpha (6.0f);
    reach = { std::clamp (2.6f * size, 0.52f, 0.72f) / gain, std::clamp (1.75f * size, 0.36f, 0.5f) / gain };

    const auto within = [] (float v) { return std::clamp (v, -beyond, 1.0f + beyond); };
    const Point mirror { within ((q.x / aspect - edge) / (1.0f - 2.0f * edge)), within ((q.y - edge) / (1.0f - 2.0f * edge)) };
    if (fresh)
        at = mirror;                                                   // first seen: where the hand is in the picture
    else
    {
        if (state.leaving)
            at = Point { state.x, state.y } - (state.down ? offset : Point {});
        else
            at = at + Point { (hand.x - before.x) / reach.x, (hand.y - before.y) / reach.y };
        if (! state.down)   // while it moves it drifts to where a mirror would show it, so both edges stay on one side
            at = at + (mirror - at) * std::clamp (0.35f * (hand - before).length() / std::max (0.01f, size), 0.0f, 0.04f);
        at = { within (at.x), within (at.y) };
    }
    state.leaving = false;
    started = true;
    lastTime = lastSeen = now;
    state.visible = true;

    const auto open = openness (pose);
    ready = ready || open > 0.4f;      // a fist that just comes into view presses nothing
    if (! state.down)
    {
        if (open >= closeBelow || ! ready)
            closedSince = -1.0;
        else if (closedSince < 0.0)
            closedSince = now;
        if (closedSince >= 0.0 && (now - closedSince >= closeSeconds || pause > 0.055))
        {
            state.down = true;
            state.event = Event::press;
            pressedAt = at;
            pressedTime = now;
            offset = {};
            dragging = false;
            openSince = -1.0;
        }
    }
    else if (open <= openAbove)
        openSince = -1.0;
    else if (openSince < 0.0 && pause < 0.055)
    {
        openSince = now;                // stay put: maybe one odd picture
        return state;
    }
    else if (openSince < 0.0 || now - openSince >= openSeconds)
    {
        state.down = false;
        state.event = Event::release;   // where the press or drag was, not where the opening hand is
        closedSince = -1.0;
        at = { state.x, state.y };
        return state;
    }
    else
        return state;

    auto to = at;
    if (state.down)
    {
        const auto radius = now - pressedTime < slipSeconds ? slipRadius : stillRadius;
        if (! dragging && (at - pressedAt).length() > radius)
        {
            dragging = true;
            offset = pressedAt - at;    // starts from where it was, without a jump
        }
        to = dragging ? at + offset : pressedAt;
    }
    state.x = to.x;
    state.y = to.y;
    return state;
}

Point HandGestures::place (double now, double seconds)
{
    const auto dt = (float) std::clamp (seconds, 0.0, 0.1);
    const auto within = [] (float v) { return std::clamp (v, -beyond, 1.0f + beyond); };
    if (state.leaving)
    {
        state.x = within (state.x + away.x * dt);
        state.y = within (state.y + away.y * dt);
    }
    Point to { state.x, state.y };
    if (! state.leaving && (! state.down || dragging))
    {
        const Point v { quick.x / reach.x, quick.y / reach.y };
        const auto sure = std::clamp ((v.length() - 0.12f) / 0.4f, 0.0f, 1.0f);
        const auto ahead = (float) std::clamp (now - lastSeen + 0.035, 0.0, 0.045 + 0.6 * pause) * sure;
        to = { within (to.x + v.x * ahead), within (to.y + v.y * ahead) };
    }
    shown = hasShown ? shown + (to - shown) * (1.0f - std::exp (-dt / 0.022f)) : to;
    hasShown = state.visible;
    return shown;
}
} // namespace aurora::hand
