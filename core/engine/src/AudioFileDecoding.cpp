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

core::Result convertMp3ToWav (const juce::File& source, const juce::File& outputFolder, juce::File& decodedWav,
                              const std::atomic<bool>* cancel)
{
    decodedWav = juce::File();
    if (! source.existsAsFile() || ! source.hasFileExtension ("mp3"))
        return core::Result::fail ("Choose an existing MP3 file");

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (source));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels == 0 || reader->lengthInSamples <= 0)
        return core::Result::fail ("Could not decode MP3 file " + source.getFileName().toStdString());

    if (! outputFolder.createDirectory() || ! outputFolder.hasWriteAccess())
        return core::Result::fail ("Cannot write decoded WAV files to " + outputFolder.getFullPathName().toStdString());

    const auto stem = source.getFileNameWithoutExtension();
    auto target = outputFolder.getChildFile (stem + ".wav");
    int suffix = 2;
    while (target.existsAsFile() || target.isDirectory())
        target = outputFolder.getChildFile (stem + " " + juce::String (suffix++) + ".wav");

    const auto temporary = outputFolder.getChildFile (stem + "." + juce::Uuid().toString() + ".decoding.wav");
    juce::WavAudioFormat wav;
    auto output = temporary.createOutputStream();
    if (output == nullptr)
        return core::Result::fail ("Cannot create a temporary WAV file for " + source.getFileName().toStdString());

    auto writer = std::unique_ptr<juce::AudioFormatWriter> (
        wav.createWriterFor (output.get(), reader->sampleRate, reader->numChannels, 24,
                             juce::StringPairArray(), 0));
    if (writer != nullptr)
        output.release();   // owned by the writer now
    if (writer == nullptr)
    {
        output.reset();
        temporary.deleteFile();
        return core::Result::fail ("Could not create a WAV decoder output for " + source.getFileName().toStdString());
    }

    auto fail = [&] (std::string message)
    {
        writer.reset();
        temporary.deleteFile();
        return core::Result::fail (std::move (message));
    };

    constexpr int blockSize = 65536;
    juce::AudioBuffer<float> block ((int) reader->numChannels, blockSize);
    for (juce::int64 position = 0; position < reader->lengthInSamples;)
    {
        if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
            return fail ("Cancelled");

        const auto samples = (int) std::min<juce::int64> (blockSize, reader->lengthInSamples - position);
        if (! reader->read (&block, 0, samples, position, true, true)
            || ! writer->writeFromAudioSampleBuffer (block, 0, samples))
            return fail ("Could not decode " + source.getFileName().toStdString() + " into a WAV file");
        position += samples;
    }

    writer.reset();   // close the WAV before publishing it
    if (cancel != nullptr && cancel->load (std::memory_order_relaxed))
    {
        temporary.deleteFile();
        return core::Result::fail ("Cancelled");
    }

    // Do not replace an asset that appeared while this file was being written.
    while (target.existsAsFile() || target.isDirectory())
        target = outputFolder.getChildFile (stem + " " + juce::String (suffix++) + ".wav");
    if (! temporary.moveFileTo (target))
    {
        temporary.deleteFile();
        return core::Result::fail ("Could not save decoded WAV file " + target.getFileName().toStdString());
    }

    decodedWav = target;
    return core::Result::ok();
}

} // namespace aurora::engine
