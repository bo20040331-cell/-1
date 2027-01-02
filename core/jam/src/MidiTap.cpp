// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/MidiTap.h"

#include <algorithm>
#include <cmath>

namespace aurora::jam
{
Player playerOf (Sound::Kind k) noexcept
{
    switch (k)
    {
        case Sound::Kind::kick:
        case Sound::Kind::snare:
        case Sound::Kind::hat:          return Player::drums;
        case Sound::Kind::bass:
        case Sound::Kind::soloBass:     return Player::bass;
        case Sound::Kind::piano:
        case Sound::Kind::soloPiano:    return Player::piano;
        case Sound::Kind::pad:
        case Sound::Kind::soloGuitar:
        case Sound::Kind::soloStrings:  return Player::strings;
    }
    return Player::piano;
}

MidiNote toMidi (const Sound& s) noexcept
{
    MidiNote m;
    const auto level = std::isfinite (s.level) ? s.level : 0.0f;
    m.velocity = std::clamp ((int) std::lround (level * 127.0f), 1, 127);
    m.seconds = std::isfinite (s.seconds) ? std::clamp ((double) s.seconds, 0.02, 8.0) : 0.1;

    switch (s.kind)
    {
        case Sound::Kind::kick:  m.channel = 10; m.note = 36; break;
        case Sound::Kind::snare: m.channel = 10; m.note = 38; break;
        case Sound::Kind::hat:   m.channel = 10; m.note = 42; break;
        default:
            m.channel = playerOf (s.kind) == Player::bass ? 2 : playerOf (s.kind) == Player::strings ? 3 : 1;
            m.note = std::clamp (s.pitch, 0, 127);
            break;
    }
    return m;
}
} // namespace aurora::jam
