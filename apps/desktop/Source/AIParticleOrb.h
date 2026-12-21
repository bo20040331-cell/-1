// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>

namespace aurora::desktop
{
enum class OrbState { resting, listening, thinking, speaking, playing };

/** Precomputed, depth sorted particle orb. Animation runs on the message thread at 30 Hz. */
class AIParticleOrb final : public juce::Component, private juce::Timer
{
public:
    AIParticleOrb();
    void setState (OrbState);
    OrbState getState() const noexcept { return state; }
    void setReducedMotion (bool);
    bool isReducedMotion() const noexcept { return reducedMotion; }
    std::function<void()> onClick;
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent& e) override { if (e.mouseWasClicked() && onClick) onClick(); }
private:
    struct Dot { float x, y, z, energy; };
    void timerCallback() override;
    std::array<Dot, 4000> dots {};
    OrbState state = OrbState::resting;
    float phase = 0.0f, blend = 0.0f, targetBlend = 0.0f;
    bool reducedMotion = false;
};
}
