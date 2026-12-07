// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/engine/EngineHost.h"

namespace aurora::tests
{
    /** The one EngineHost of the test run (AGENTS.md §12), created in EngineTestMain.cpp. */
    engine::EngineHost& getEngineHost();
}
