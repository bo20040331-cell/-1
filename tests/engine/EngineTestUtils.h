// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

// Helpers shared by the engine tests added from M2 on.

#include "aurora/project/ProjectFile.h"

#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>
#include <filesystem>

namespace aurora::tests
{
    /** Temporary folder, deleted at the end of the test. */
    struct TempFolder
    {
        TempFolder()  { folder.createDirectory(); }
        ~TempFolder() { folder.deleteRecursively(); }
        juce::File folder = juce::File::createTempFile ("aurora-engine-test");
    };

    /** A 440 Hz sine, 44.1 kHz stereo 16 bit. */
    inline juce::File writeSineWav (const juce::File& file, double seconds, float amplitude = 0.5f)
    {
        constexpr double sampleRate = 44100.0;
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto v = amplitude * (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * i / sampleRate);
            buffer.setSample (0, i, v);
            buffer.setSample (1, i, v);
        }

        REQUIRE (file.getParentDirectory().createDirectory());
        juce::WavAudioFormat wav;
        auto stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sampleRate, 2, 16, {}, 0));
        REQUIRE (writer != nullptr);
        stream.release();   // owned by the writer
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        return file;
    }

    inline std::filesystem::path toPath (const juce::File& f)
    {
        return project::ProjectFile::pathFromUtf8 (f.getFullPathName().toStdString());
    }
}
