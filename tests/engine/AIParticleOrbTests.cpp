// SPDX-License-Identifier: AGPL-3.0-only
#include "../../apps/desktop/Source/AIParticleOrb.h"
#include <catch2/catch_test_macros.hpp>

using aurora::desktop::AIParticleOrb;
using aurora::desktop::OrbState;

TEST_CASE ("AI orb accepts the five assistant states", "[ui][orb]")
{
    AIParticleOrb orb;
    for (const auto state : { OrbState::resting, OrbState::listening, OrbState::thinking,
                              OrbState::speaking, OrbState::playing })
    {
        orb.setState (state);
        CHECK (orb.getState() == state);
    }
}

TEST_CASE ("AI orb reduced motion can be enabled and disabled", "[ui][orb]")
{
    AIParticleOrb orb;
    CHECK_FALSE (orb.isReducedMotion());
    orb.setReducedMotion (true);
    CHECK (orb.isReducedMotion());
    orb.setReducedMotion (false);
    CHECK_FALSE (orb.isReducedMotion());
}
