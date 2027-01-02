// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/Synth.h"

#include <array>
#include <cstddef>
#include <vector>

namespace aurora::jam
{
/** Whose sound it is. */
enum class StudioPart : int { drums, bass, piano, strings, human, violin, lowVoice, guitar };
inline constexpr int numStudioParts = 8;

/** How loud a note was in the studio, as a MIDI velocity, and back. An odd velocity
    is a solo note and an even one accompaniment: they do not sound alike, and nobody
    hears a difference of one. */
int velocityOf (float level, bool solo) noexcept;
float levelOf (int velocity) noexcept;

/** The studio's own sounds, played from a track: what was recorded there sounds
    in the arrangement as it did. Audio thread, except prepare(). */
/** The echo behind your voice as the values of an equal-power delay effect. */
struct StudioEcho { float milliseconds, feedbackDb, mix; };
StudioEcho studioEcho() noexcept;

class StudioSound
{
public:
    /** Allocates. */
    void prepare (StudioPart, double sampleRate);
    /** @param sixteenth seconds; @param step sixteenth notes since the beginning of the bar.
        How long a note lasts is not known when it begins, but the players' habits are. */
    void noteOn (int pitch, int velocity, double sixteenth, int step) noexcept;
    void noteOff (int pitch) noexcept;
    void render (float* mono, std::size_t count) noexcept;      ///< adds
    void silence() noexcept;

private:
    bool isHand() const noexcept { return part >= StudioPart::human && part <= StudioPart::lowVoice; }

    StudioPart part = StudioPart::piano;
    double sampleRate = 48000.0;
    PlayerSounds sounds;
    struct Hand { SingingVoice voice; int pitch = -1; float last = 60.0f; std::size_t freeFor = 0; };
    std::array<Hand, 4> hands;
    std::array<float, 128> dry {}, wet {};
};
} // namespace aurora::jam
