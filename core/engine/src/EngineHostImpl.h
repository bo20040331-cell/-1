// SPDX-License-Identifier: AGPL-3.0-only
// Private to core/engine. Lets EditSession reach the Tracktion Engine that
// EngineHost owns. Only a forward declaration: the Tracktion headers are
// included by the .cpp files alone.
#pragma once

#include "aurora/engine/EngineHost.h"

namespace tracktion { inline namespace engine { class Engine; } }

namespace aurora::engine
{

/** The Tracktion Engine owned by an EngineHost (defined in EngineHost.cpp). */
struct EngineHostAccess
{
    static tracktion::Engine& getEngine (EngineHost&);
};

} // namespace aurora::engine
