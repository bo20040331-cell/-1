// SPDX-License-Identifier: AGPL-3.0-only

#include "../../apps/desktop/Source/Theme.h"

#include <catch2/catch_test_macros.hpp>

using aurora::desktop::theme::trackColour;

TEST_CASE ("Track palette assignment is stable and wraps after ten colours", "[ui][theme]")
{
    CHECK (trackColour (17) == trackColour (17));
    CHECK (trackColour (0) != trackColour (1));
    CHECK (trackColour (10) == trackColour (0));
}
