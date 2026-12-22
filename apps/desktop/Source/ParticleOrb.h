// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>
#include <vector>

namespace aurora::desktop
{
/** AURORA's face: a glass sphere holding a drifting cloud of light, with a
    tilted ring of light around it.

    Purely visual. Message thread only; it never touches the audio thread, the
    owner feeds it a state, a level and the beat position. Particles are written
    straight into a preallocated image, so animating allocates no particle data. */
class ParticleOrb final : public juce::Component,
                          private juce::Timer
{
public:
    enum class State { rest, listen, think, speak, play };

    /** What makes one orb different from another. The default is AURORA itself. */
    struct Style
    {
        struct Ring { float size, lean, roll, width; };   ///< size in sphere radii; angles in radians

        juce::Colour deep { 0xff8e3b54 }, middle { 0xffc98a9e }, high { 0xffb9a3e3 }, light { 0xffe2d7f4 },   ///< the cloud, dark to bright
                     ring { 0xffa9a2b6 };
        std::vector<Ring> rings;         ///< empty: AURORA's own ring
        double startTime = 0.0;          ///< so that two orbs do not move alike

        /** A look of its own for a planet: random, but always the same for the same seed. */
        static Style planet (juce::int64 seed);
    };

    /** @param small the corner orb: fewer particles, ring kept inside the bounds. */
    explicit ParticleOrb (bool small);
    /** A planet: the same sphere as the corner orb in its own colours and rings, with fewer frames. */
    explicit ParticleOrb (const Style&);
    ~ParticleOrb() override;

    void setState (State);
    State getState() const noexcept { return state; }
    std::size_t getNumParticles() const noexcept { return particles.size(); }

    /** Microphone or voice level, 0..1. Used while listening and speaking. */
    void setLevel (float newLevel);

    /** Position in beats; the orb pulses on each beat while State::play. */
    void setBeat (double beatPosition, bool isPlaying);

    /** Stops the movement; state changes still show, without animation. */
    void setReducedMotion (bool);

    /** Called for a click that was not a drag. */
    std::function<void()> onClick;
    /** Called for a right click. */
    std::function<void()> onContextMenu;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool hitTest (int x, int y) override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    /** Moves the animation on by a fixed time; for tests and still pictures. */
    void advance (double seconds);

private:
    struct Particle { float x, y, z, depth; };
    struct Look { float radius, spread, spin, pulse; };

    ParticleOrb (bool small, bool planet, const Style&);
    static Look lookFor (State) noexcept;
    void timerCallback() override;
    void updateTimer();
    void rebuildImages (float scale);
    void drawParticles();
    void drawRing (juce::Graphics&, const Style::Ring&, bool behind) const;
    int activeFramesPerSecond() const noexcept { return planet ? 15 : 30; }
    void splat (juce::Image::BitmapData&, float x, float y, float size, float strength, int colour) const;
    float getPulse() const noexcept;

    const bool small, planet;
    const Style style;
    std::vector<Style::Ring> rings;
    State state = State::rest;
    Look look = lookFor (State::rest);
    bool reducedMotion = false, beatRunning = false, dragged = false;
    float level = 0.0f, shownLevel = 0.0f;
    double beat = 0.0, time = 0.0, lastTick = 0.0;
    float spinAngle = 0.0f, yaw = 0.0f, pitch = 0.0f, targetYaw = 0.0f, targetPitch = 0.0f;
    juce::Point<float> dragStart;

    juce::Point<float> centre;
    float radius = 0.0f, imageScale = 0.0f;
    int particleStep = 1;
    double averageMs = 0.0;

    std::vector<Particle> particles;
    std::array<std::array<float, 3>, 24> colours {};
    juce::Image glassImage, particleImage, shineImage;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ParticleOrb)
};
} // namespace aurora::desktop
