// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/AudioFileDecoding.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace aurora::engine
{

DecodedMonoAudio decodeMonoAudio (const std::string& fileUtf8, double offsetSeconds, double lengthSeconds,
                                  double maxSeconds, const std::atomic<bool>* cancel)
{
    DecodedMonoAudio out;
    auto fail = [&out] (std::string message)
    {
        out.result = core::Result::fail (std::move (message));
        out.samples.clear();
        out.sampleRate = 0.0;
        return out;
    };

    if (! (std::isfinite (offsetSeconds) && offsetSeconds >= 0.0 && std::isfinite (lengthSeconds) && lengthSeconds > 0.0
           && maxSeconds > 0.0))
        return fail ("Invalid audio range");

    const juce::File file (juce::String::fromUTF8 (fileUtf8.c_str()));
    if (! file.existsAsFile())
        return fail ("Audio file not found: " + file.getFileName().toStdString());

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels == 0)
        return fail ("Not a readable audio file: " + file.getFileName().toStdString());

    const double rate = reader->sampleRate;
    const auto start = static_cast<juce::int64> (std::llround (offsetSeconds * rate));
    const auto wanted = static_cast<juce::int64> (std::llround (std::min (lengthSeconds, maxSeconds) * rate));
    const auto available = std::max<juce::int64> (0, reader->lengthInSamples - start);
    const auto total = std::min (wanted, available);

    out.sampleRate = rate;
    out.samples.reserve (static_cast<size_t> (std::max<juce::int64> (0, total)));

    constexpr int blockSize = 65536;
    const auto numChannels = static_cast<int> (reader->numChannels);
    juce::AudioBuffer<float> block (numChannels, blockSize);
    const float scale = 1.0f / static_cast<float> (numChannels);

    for (juce::int64 done = 0; done < total;)
    {
        if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
            return fail ("Cancelled");

        const auto n = static_cast<int> (std::min<juce::int64> (blockSize, total - done));
        if (! reader->read (&block, 0, n, start + done, true, true))
            return fail ("Could not read " + file.getFileName().toStdString());

        for (int i = 0; i < n; ++i)
        {
            float sum = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                sum += block.getSample (ch, i);
            out.samples.push_back (sum * scale);
        }

        done += n;
    }

    return out;
}

} // namespace aurora::engine
