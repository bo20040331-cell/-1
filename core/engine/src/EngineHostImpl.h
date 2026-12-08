// SPDX-License-Identifier: AGPL-3.0-only
// Private to core/engine: the Tracktion side of EngineHost.
#pragma once

#include "aurora/engine/EngineHost.h"

#include <tracktion_engine/tracktion_engine.h>

namespace aurora::engine
{

struct EngineHost::Impl
{
    std::unique_ptr<tracktion::Engine> engine;
};

} // namespace aurora::engine
