// SPDX-License-Identifier: AGPL-3.0-only

#include "../../apps/desktop/Source/Theme.h"

#include <catch2/catch_test_macros.hpp>

using aurora::desktop::theme::trackColour;
using aurora::desktop::theme::clipAudio;
using aurora::desktop::theme::clipMidi;
using aurora::desktop::theme::clipVocal;

TEST_CASE ("Track palette assignment is stable and wraps after ten colours", "[ui][theme]")
{
    CHECK (trackColour (17) == trackColour (17));
    CHECK (trackColour (0) != trackColour (1));
    CHECK (trackColour (10) == trackColour (0));
}

TEST_CASE ("Clip colours identify clip type independently of track colours", "[ui][theme]")
{
    CHECK (clipAudio != clipMidi);
    CHECK (clipMidi != clipVocal);
    CHECK (clipAudio != clipVocal);
}
