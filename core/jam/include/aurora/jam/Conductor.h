// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/Song.h"

#include <optional>
#include <string>

namespace aurora::jam
{
/** What the user orders the players to do, in his own plain words. Only his words let
    a player from outside in or send him away: no AI can give this order. */
struct BandOrder
{
    std::optional<bool> guests;             ///< the AI players come in, or leave
    std::optional<bool> band;               ///< the accompaniment begins, or stops
    std::optional<Style> style;
    bool isWhole = false;                   ///< that was all he said; otherwise there is more for the brain

    bool empty() const noexcept { return ! guests && ! band && ! style; }
};

/** Questions, and talk about what was, order nothing. */
BandOrder orderIn (const std::string& words);
} // namespace aurora::jam
