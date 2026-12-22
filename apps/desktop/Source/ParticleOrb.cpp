// SPDX-License-Identifier: AGPL-3.0-only
#include "ParticleOrb.h"
#include <cmath>

namespace aurora::desktop
{
namespace
{
    constexpr int framesPerSecond = 30, idleChecksPerSecond = 2;
    constexpr int ringSegments = 180, maxParticleStep = 4;
    constexpr double slowFrameMs = 12.0, fastFrameMs = 4.0;

    const juce::Colour wine { 0xff8e3b54 }, rose { 0xffc98a9e }, lavender { 0xffb9a3e3 },
                       pale { 0xffe2d7f4 }, ringGrey { 0xffa9a2b6 };

    float glide (float from, float to, float amount) noexcept { return from + (to - from) * amount; }
}

ParticleOrb::Look ParticleOrb::lookFor (State s) noexcept
{
    switch (s)
    {
        case State::listen: return { 0.50f, 0.10f, 0.10f, 0.9f };
        case State::think:  return { 0.56f, 0.24f, 0.90f, 0.0f };
        case State::speak:  return { 0.66f, 0.26f, 0.20f, 0.8f };
        case State::play:   return { 0.68f, 0.32f, 0.35f, 1.0f };
        case State::rest:   break;
    }
    return { 0.62f, 0.16f, 0.12f, 0.12f };
}

ParticleOrb::ParticleOrb (bool isSmall) : small (isSmall)
{
    juce::Random random (20261222);   // the same cloud every time
    const int count = small ? 700 : 4000;
    particles.reserve ((size_t) count);
    for (int i = 0; i < count; ++i)
    {
        const auto y = 1.0f - 2.0f * ((float) i + 0.5f) / (float) count;
        const auto r = std::sqrt (1.0f - y * y);
        const auto a = std::fmod ((double) i * 2.39996323, juce::MathConstants<double>::twoPi);
        particles.push_back ({ (float) std::cos (a) * r, y, (float) std::sin (a) * r, random.nextFloat() });
    }

    juce::ColourGradient ramp (wine, 0, 0, pale, 1, 0, false);
    ramp.addColour (1.0 / 3.0, rose);
    ramp.addColour (2.0 / 3.0, lavender);
    for (size_t i = 0; i < colours.size(); ++i)
    {
        const auto c = ramp.getColourAtPosition ((double) i / (double) (colours.size() - 1));
        colours[i] = { (float) c.getRed(), (float) c.getGreen(), (float) c.getBlue() };
    }

    setOpaque (false);
}

ParticleOrb::~ParticleOrb() { stopTimer(); }

void ParticleOrb::setState (State s)
{
    if (state == s)
        return;
    state = s;
    if (reducedMotion)
    {
        look = lookFor (state);
        repaint();
    }
}

void ParticleOrb::setLevel (float newLevel)
{
    level = std::isfinite (newLevel) ? juce::jlimit (0.0f, 1.0f, newLevel) : 0.0f;
}

void ParticleOrb::setBeat (double beatPosition, bool isPlaying)
{
    beat = std::isfinite (beatPosition) ? beatPosition : 0.0;
    beatRunning = isPlaying;
}

void ParticleOrb::setReducedMotion (bool shouldReduce)
{
    if (reducedMotion == shouldReduce)
        return;
    reducedMotion = shouldReduce;
    look = lookFor (state);
    updateTimer();
    repaint();
}

float ParticleOrb::getPulse() const noexcept
{
    if (reducedMotion)
        return 0.0f;
    if (state == State::play && beatRunning)
        return look.pulse * std::exp (-4.0f * (float) (beat - std::floor (beat)));
    if (state == State::listen || state == State::speak)
        return look.pulse * shownLevel;
    return look.pulse * (0.5f + 0.5f * (float) std::sin (time * 1.3));
}

//==============================================================================
void ParticleOrb::resized()
{
    const auto w = (float) getWidth(), h = (float) getHeight();
    // Room for the ring (sideways) and the shadow (below) of the large orb.
    radius = juce::jmax (0.0f, small ? juce::jmin (w, h) * 0.42f : juce::jmin (w / 2.7f, h / 2.45f));
    centre = { w * 0.5f, small ? h * 0.5f : h * 0.47f };
    imageScale = 0.0f;
}

bool ParticleOrb::hitTest (int x, int y)
{
    return centre.getDistanceFrom ({ (float) x, (float) y }) <= radius * 1.05f;
}

void ParticleOrb::visibilityChanged() { updateTimer(); }
void ParticleOrb::parentHierarchyChanged() { updateTimer(); }

void ParticleOrb::updateTimer()
{
    if (reducedMotion || ! isVisible() || getParentComponent() == nullptr)
        stopTimer();
    else if (! isTimerRunning())
    {
        lastTick = 0.0;
        startTimerHz (framesPerSecond);
    }
}

void ParticleOrb::timerCallback()
{
    const auto* peer = getPeer();
    if (! isShowing() || peer == nullptr || peer->isMinimised())
    {
        lastTick = 0.0;
        startTimerHz (idleChecksPerSecond);   // nothing to draw: only look again now and then
        return;
    }
    if (getTimerInterval() > 1000 / framesPerSecond + 1)
        startTimerHz (framesPerSecond);

    const auto now = juce::Time::getMillisecondCounterHiRes();
    advance (lastTick > 0.0 ? juce::jlimit (0.0, 0.1, (now - lastTick) / 1000.0) : 0.0);
    lastTick = now;
    repaint();
}

void ParticleOrb::advance (double seconds)
{
    const auto dt = (float) seconds;
    const auto target = lookFor (state);
    const auto amount = 1.0f - std::exp (-7.0f * dt);   // settles in about 0.4 s
    look.radius = glide (look.radius, target.radius, amount);
    look.spread = glide (look.spread, target.spread, amount);
    look.spin   = glide (look.spin, target.spin, amount);
    look.pulse  = glide (look.pulse, target.pulse, amount);
    shownLevel  = glide (shownLevel, level, 1.0f - std::exp ((level > shownLevel ? -30.0f : -8.0f) * dt));
    yaw   = glide (yaw, targetYaw, amount);
    pitch = glide (pitch, targetPitch, amount);
    time += seconds;
    spinAngle = std::fmod (spinAngle + dt * (0.24f + look.spin * 1.6f), juce::MathConstants<float>::twoPi);
}

//==============================================================================
void ParticleOrb::mouseMove (const juce::MouseEvent& e)
{
    if (reducedMotion || radius <= 0.0f)
        return;
    targetYaw   = 0.35f * (e.position.x - centre.x) / radius;
    targetPitch = 0.25f * (e.position.y - centre.y) / radius;
}

void ParticleOrb::mouseExit (const juce::MouseEvent&) { targetYaw = targetPitch = 0.0f; }

void ParticleOrb::mouseDown (const juce::MouseEvent& e)
{
    dragged = false;
    dragStart = { targetYaw, targetPitch };
    if (e.mods.isPopupMenu() && onContextMenu)
        onContextMenu();
}

void ParticleOrb::mouseDrag (const juce::MouseEvent& e)
{
    if (! e.mouseWasDraggedSinceMouseDown())
        return;
    dragged = true;
    if (small || reducedMotion || radius <= 0.0f)
        return;
    targetYaw   = dragStart.x + 1.6f * (float) e.getDistanceFromDragStartX() / radius;
    targetPitch = juce::jlimit (-0.9f, 0.9f, dragStart.y + 1.2f * (float) e.getDistanceFromDragStartY() / radius);
}

void ParticleOrb::mouseUp (const juce::MouseEvent& e)
{
    targetYaw = targetPitch = 0.0f;
    if (! dragged && ! e.mods.isPopupMenu() && onClick)
        onClick();   // may delete this: keep it last
}

//==============================================================================
void ParticleOrb::rebuildImages (float scale)
{
    imageScale = scale;
    const auto w = juce::jmax (1, juce::roundToInt ((float) getWidth() * scale));
    const auto h = juce::jmax (1, juce::roundToInt ((float) getHeight() * scale));
    glassImage    = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    particleImage = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    shineImage    = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());

    const auto ball = juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (centre);
    const auto scaled = juce::AffineTransform::scale (scale);

    {
        juce::Graphics g (glassImage);
        g.addTransform (scaled);

        if (! small)   // the soft shadow under the sphere
        {
            juce::Graphics::ScopedSaveState save (g);
            const auto y = centre.y + radius * 1.12f;
            g.addTransform (juce::AffineTransform::scale (1.0f, 0.1f, centre.x, y));
            g.setGradientFill ({ juce::Colour (0xbb0b0910), centre.x, y, juce::Colour (0x000b0910), centre.x + radius, y, true });
            g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre ({ centre.x, y }));
        }

        juce::ColourGradient body (juce::Colour (0xcc4a4060), centre.x - radius * 0.3f, centre.y - radius * 0.38f,
                                   juce::Colour (0xd815121c), centre.x + radius * 0.75f, centre.y + radius * 0.75f, true);
        body.addColour (0.5, juce::Colour (0xb82a2437));
        g.setGradientFill (body);
        g.fillEllipse (ball);

        juce::ColourGradient glow (rose.withAlpha (0.36f), centre.x, centre.y, wine.withAlpha (0.0f), centre.x + radius * 0.62f, centre.y, true);
        glow.addColour (0.4, wine.withAlpha (0.26f));
        g.setGradientFill (glow);
        g.fillEllipse (ball);
    }

    juce::Graphics g (shineImage);
    g.addTransform (scaled);

    juce::ColourGradient rim (lavender.withAlpha (0.0f), centre.x, centre.y, lavender.withAlpha (0.36f), centre.x + radius, centre.y, true);
    rim.addColour (0.82, lavender.withAlpha (0.0f));
    rim.addColour (0.96, lavender.withAlpha (0.12f));
    g.setGradientFill (rim);
    g.fillEllipse (ball);

    {
        juce::Graphics::ScopedSaveState save (g);
        const juce::Point<float> p { centre.x - radius * 0.42f, centre.y - radius * 0.62f };
        const auto r = radius * 0.4f;
        g.addTransform (juce::AffineTransform::scale (1.0f, 0.42f, p.x, p.y).rotated (-0.6f, p.x, p.y));
        g.setGradientFill ({ juce::Colours::white.withAlpha (0.26f), p.x, p.y, juce::Colours::white.withAlpha (0.0f), p.x + r, p.y, true });
        g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (p));
    }

    juce::Path bounce;
    bounce.addCentredArc (centre.x, centre.y, radius * 0.965f, radius * 0.965f, 0.0f, 1.65f, 2.65f, true);
    g.setColour (rose.withAlpha (0.42f));
    g.strokePath (bounce, juce::PathStrokeType (small ? 1.0f : 1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void ParticleOrb::splat (juce::Image::BitmapData& data, float x, float y, float size, float strength, int colour) const
{
    // A soft round dot, added to what is there. Premultiplied, and the alpha is
    // the brightest channel, so overlapping dots glow instead of covering.
    const auto r = juce::jmax (0.6f, size * 0.5f);
    const auto x0 = juce::jmax (0, (int) std::floor (x - r)), x1 = juce::jmin (data.width - 1, (int) std::ceil (x + r));
    const auto y0 = juce::jmax (0, (int) std::floor (y - r)), y1 = juce::jmin (data.height - 1, (int) std::ceil (y + r));
    const auto& c = colours[(size_t) colour];
    const auto inverse = 1.0f / (r * r);

    for (int py = y0; py <= y1; ++py)
        for (int px = x0; px <= x1; ++px)
        {
            const auto dx = (float) px - x, dy = (float) py - y;
            const auto fall = 1.0f - (dx * dx + dy * dy) * inverse;
            if (fall <= 0.0f)
                continue;
            const auto k = strength * fall * fall;
            auto* pixel = reinterpret_cast<juce::PixelARGB*> (data.getPixelPointer (px, py));
            const auto red   = juce::jmin (255, pixel->getRed()   + (int) (c[0] * k));
            const auto green = juce::jmin (255, pixel->getGreen() + (int) (c[1] * k));
            const auto blue  = juce::jmin (255, pixel->getBlue()  + (int) (c[2] * k));
            pixel->setARGB ((juce::uint8) juce::jmax (red, green, blue), (juce::uint8) red, (juce::uint8) green, (juce::uint8) blue);
        }
}

void ParticleOrb::drawParticles()
{
    particleImage.clear (particleImage.getBounds());
    juce::Image::BitmapData data (particleImage, juce::Image::BitmapData::readWrite);

    const auto t = (float) std::fmod (time, 7200.0);
    const auto pulse = getPulse();
    const auto tilt = 0.42f + pitch + 0.12f * std::sin (t * 0.31f);
    const auto cosTilt = std::cos (tilt), sinTilt = std::sin (tilt);
    const auto cx = centre.x * imageScale, cy = centre.y * imageScale, r = radius * imageScale;
    const auto dot = imageScale * (small ? 0.85f : juce::jlimit (0.8f, 1.6f, radius / 190.0f));

    // Adding light gives the same result in any order, so no depth sort is needed.
    for (size_t i = 0; i < particles.size(); i += (size_t) particleStep)
    {
        const auto& p = particles[i];
        const auto e = p.depth;
        const auto slow = std::sin (p.x * 2.6f + t * 0.9f) + std::sin (p.y * 3.4f - t * 0.7f) + std::sin (p.z * 3.0f + t * 0.5f + p.x * 2.0f);
        const auto fine = std::sin (p.x * 5.1f - t * 1.1f + e * 3.0f) + std::sin (p.z * 4.3f + p.y * 5.0f + t * 0.8f);
        auto k = (look.radius + pulse * 0.13f) * (0.06f + 0.94f * std::pow (e, 0.8f))
                 * std::exp ((slow * 0.36f + fine * 0.17f) * (0.6f + look.spread * 2.6f) * (0.35f + e));
        k = 0.9f * k / std::sqrt (std::sqrt (1.0f + k * k * k * k));   // never leaves the glass

        const auto turn = e * 1.5f * std::sin (t * 0.23f) + spinAngle + yaw;
        const auto c = std::cos (turn), s = std::sin (turn);
        const auto x = (p.x * c + p.z * s) * k, z0 = (p.z * c - p.x * s) * k;
        const auto y0 = (p.y + 0.12f * std::sin (p.x * 3.0f + t)) * k;
        const auto y = y0 * cosTilt - z0 * sinTilt, z = z0 * cosTilt + y0 * sinTilt;
        const auto perspective = 0.86f * 2.1f / (2.1f - z);

        const auto depth = juce::jlimit (0.0f, 1.0f, (z + 1.0f) * 0.5f), near = depth * depth;
        const auto colour = juce::jlimit (0, 23, (int) ((k * 0.95f + depth * 0.34f - 0.06f - pulse * 0.12f) * 24.0f));
        const auto px = cx + x * perspective * r, py = cy + y * perspective * r;
        splat (data, px, py, dot * (1.7f + near * near * 8.0f), 0.10f + 0.42f * near, colour);
        if (depth > 0.4f)
            splat (data, px, py, dot * (1.5f + near * 1.6f), 0.25f + 0.65f * near, colour);
    }
}

void ParticleOrb::drawRing (juce::Graphics& g, bool behind) const
{
    const auto t = (float) std::fmod (time, 7200.0);
    const auto lean = 0.30f + pitch * 0.6f + 0.05f * std::sin (t * 0.4f);
    const auto size = radius * (small ? 0.92f : 1.12f), roll = 0.22f;
    const auto step = juce::MathConstants<float>::twoPi / (float) ringSegments;

    const auto project = [&] (float angle, float& z)
    {
        const auto x = std::cos (angle), depth = std::sin (angle);
        const auto y = depth * std::sin (lean);
        z = depth * std::cos (lean);
        const auto k = size * 2.13f / (2.13f - z);
        return juce::Point<float> { centre.x + (x * std::cos (roll) - y * std::sin (roll)) * k,
                                    centre.y + (x * std::sin (roll) + y * std::cos (roll)) * k };
    };

    float z = 0.0f, nextZ = 0.0f;
    auto from = project (0.0f, z);
    for (int i = 0; i < ringSegments; ++i)
    {
        const auto angle = (float) i * step;
        const auto to = project (angle + step, nextZ);
        if ((z + nextZ < 0.0f) == behind)
        {
            const auto light = std::pow (0.5f + 0.5f * std::cos (angle - t * 0.7f), 6.0f);
            const auto near = 2.13f / (2.13f - z);
            g.setColour (ringGrey.interpolatedWith (pale, light)
                             .withAlpha (behind ? 0.14f + 0.30f * light : 0.34f + 0.66f * light));
            // A little longer than its share, so that no gap shows between two pieces.
            const juce::Line<float> piece (from, to);
            g.drawLine (piece.withLengthenedEnd (0.35f), (small ? 0.8f : 1.0f) * near * near * (0.6f + 0.7f * light));
        }
        from = to;
        z = nextZ;
    }
}

void ParticleOrb::paint (juce::Graphics& g)
{
    if (radius < 4.0f)
        return;

    const auto start = juce::Time::getMillisecondCounterHiRes();
    const auto scale = juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (! juce::approximatelyEqual (scale, imageScale) || particleImage.isNull())
        rebuildImages (scale);

    const auto toComponent = juce::AffineTransform::scale (1.0f / imageScale);
    drawParticles();
    g.setOpacity (1.0f);
    g.drawImageTransformed (glassImage, toComponent);
    drawRing (g, true);
    g.setOpacity (1.0f);   // images take the opacity of the last colour, which was the ring's
    g.drawImageTransformed (particleImage, toComponent);
    g.drawImageTransformed (shineImage, toComponent);
    drawRing (g, false);

    // A slow machine draws fewer particles before it drops frames.
    averageMs += (juce::Time::getMillisecondCounterHiRes() - start - averageMs) * 0.05;
    if (averageMs > slowFrameMs && particleStep < maxParticleStep)      { ++particleStep; averageMs = 8.0; }
    else if (averageMs < fastFrameMs && particleStep > 1)               { --particleStep; averageMs = 8.0; }
}
} // namespace aurora::desktop
