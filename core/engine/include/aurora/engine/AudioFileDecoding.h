// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <string>
#include <vector>

namespace aurora::engine
{

/** Audio read from a file, mixed down to one channel. */
struct DecodedMonoAudio
{
    core::Result result = core::Result::ok();
    std::vector<float> samples;   ///< average of all channels
    double sampleRate = 0.0;
};

/** Reads part of an audio file (WAV / AIFF / FLAC / Ogg) as mono, for
    analysis (M5b). Reads from offsetSeconds for lengthSeconds, but at most
    maxSeconds; a range past the end of the file stops at the end.

    Uses only JUCE file reading (its own format manager per call), so it is
    safe on any background thread and touches neither the Edit nor the audio
    thread. Checks `cancel` (may be null) between blocks and fails with
    "Cancelled" when it is set. */
DecodedMonoAudio decodeMonoAudio (const std::string& fileUtf8,
                                  double offsetSeconds,
                                  double lengthSeconds,
                                  double maxSeconds,
                                  const std::atomic<bool>* cancel = nullptr);

/** Decodes an MP3 to a WAV in `outputFolder`, preserving the source name and
    adding a numeric suffix rather than replacing an existing file. Writes to
    a temporary file first and checks `cancel` between blocks. Safe to call on
    a background thread; it does not access a project or the audio thread. */
core::Result convertMp3ToWav (const juce::File& source,
                              const juce::File& outputFolder,
                              juce::File& decodedWav,
                              const std::atomic<bool>* cancel = nullptr);

} // namespace aurora::engine
