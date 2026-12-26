// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::desktop
{
/** How much of Aurora is here. Aurora is one: the helper inside AURORA that
    understands typed commands and the brain that plays along are the same
    Aurora to the user, never two planets (docs/AI_AGENT.md). */
enum class AuroraPresence
{
    away,           ///< neither brain nor helper
    commandsOnly,   ///< the helper listens to commands; no brain to play with
    waking,         ///< the brain's program was started and is not connected yet
    here            ///< the brain is connected
};

inline AuroraPresence auroraPresence (bool brainConnected, bool brainWaking, bool hasHelper) noexcept
{
    return brainConnected ? AuroraPresence::here
         : brainWaking    ? AuroraPresence::waking
         : hasHelper      ? AuroraPresence::commandsOnly : AuroraPresence::away;
}

/** The line under Aurora's planet and the planet's brightness. */
inline void showAuroraPresence (AuroraPresence p, juce::Label& line, juce::Component& orb)
{
    const auto* text = p == AuroraPresence::here         ? "● Aurora，已接上"
                     : p == AuroraPresence::waking       ? "○ Aurora，正在醒来"
                     : p == AuroraPresence::commandsOnly ? "○ Aurora，听得懂指令，还不能即兴"
                                                         : "○ Aurora，还没接上";
    line.setText (juce::String::fromUTF8 (text), juce::dontSendNotification);
    line.setColour (juce::Label::textColourId, p == AuroraPresence::here ? theme::wineSoft : theme::dimText);
    orb.setAlpha (p == AuroraPresence::here ? 1.0f : p == AuroraPresence::away ? 0.5f : 0.7f);
}
} // namespace aurora::desktop
