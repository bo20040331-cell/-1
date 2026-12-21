// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

namespace aurora::desktop
{
/** Small public contract for the replaceable assistant orb renderer. */
class ParticleOrb final : public juce::Component, private juce::Timer
{
public:
    enum class State { rest, listen, think, speak, play };

    explicit ParticleOrb (bool small);
    void setState (State);
    void setLevel (float level /* 0..1 */);
    void setBeat (double beatPosition, bool playing);
    void setReducedMotion (bool);

private:
    friend struct ParticleOrbTestAccess;
    struct Dot { float x, y, z, energy; };
    void timerCallback() override;
    void paint (juce::Graphics&) override;

    std::array<Dot, 4000> dots {};
    std::size_t pointCount = dots.size();
    State state = State::rest;
    float phase = 0.0f, blend = 0.12f, targetBlend = 0.12f, level = 0.0f;
    double beatPosition = 0.0;
    bool beatPlaying = false, reducedMotion = false;
};
}
