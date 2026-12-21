// SPDX-License-Identifier: AGPL-3.0-only
#include "../../apps/desktop/Source/ParticleOrb.h"
#include <catch2/catch_test_macros.hpp>

namespace aurora::desktop
{
struct ParticleOrbTestAccess
{
    static std::size_t pointCount (const ParticleOrb& orb) { return orb.pointCount; }
};
}

TEST_CASE ("Particle orb accepts its state and motion interface", "[ui][orb]")
{
    aurora::desktop::ParticleOrb orb (false);
    for (const auto state : { aurora::desktop::ParticleOrb::State::rest,
                              aurora::desktop::ParticleOrb::State::listen,
                              aurora::desktop::ParticleOrb::State::think,
                              aurora::desktop::ParticleOrb::State::speak,
                              aurora::desktop::ParticleOrb::State::play })
    {
        orb.setState (state);
    }
    orb.setLevel (0.4f);
    orb.setLevel (1.5f);
    orb.setBeat (12.5, true);
    orb.setBeat (0.0, false);
    orb.setReducedMotion (true);
    orb.setReducedMotion (false);
    SUCCEED();
}

TEST_CASE ("Small particle orb stores fewer points", "[ui][orb]")
{
    const aurora::desktop::ParticleOrb full (false);
    const aurora::desktop::ParticleOrb small (true);
    CHECK (aurora::desktop::ParticleOrbTestAccess::pointCount (small)
           < aurora::desktop::ParticleOrbTestAccess::pointCount (full));
}
