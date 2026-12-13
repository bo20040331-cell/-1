// SPDX-License-Identifier: AGPL-3.0-only
// M5b: reading a clip's audio for analysis, and the analysis of what was read.
#include "EngineTestUtils.h"

#include "../analysis/TestSignals.h"

#include "aurora/analysis/AudioAnalysis.h"
#include "aurora/engine/AudioFileDecoding.h"

#include <catch2/catch_approx.hpp>

#include <algorithm>

using namespace aurora;

namespace
{
    /** Writes channels (all the same length) as a 32-bit float WAV, so values read back exactly. */
    juce::File writeFloatWav (const juce::File& file, const std::vector<std::vector<float>>& channels, double sampleRate)
    {
        juce::AudioBuffer<float> buffer ((int) channels.size(), (int) channels[0].size());
        for (size_t ch = 0; ch < channels.size(); ++ch)
            for (size_t i = 0; i < channels[ch].size(); ++i)
                buffer.setSample ((int) ch, (int) i, channels[ch][i]);

        REQUIRE (file.getParentDirectory().createDirectory());
        juce::WavAudioFormat wav;
        auto stream = file.createOutputStream();
        REQUIRE (stream != nullptr);
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sampleRate,
                                                                              (unsigned int) channels.size(), 32, {}, 0));
        REQUIRE (writer != nullptr);
        stream.release();
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        return file;
    }

    std::string utf8 (const juce::File& f) { return f.getFullPathName().toStdString(); }
}

TEST_CASE ("decodeMonoAudio reads the requested range, mixed to mono", "[engine][analysis]")
{
    tests::TempFolder temp;
    constexpr double rate = 1000.0 * 8;   // 8 kHz keeps the file small
    std::vector<float> left (16000), right (16000);
    for (size_t i = 0; i < left.size(); ++i)
    {
        left[i] = (float) i / 16000.0f;   // a ramp, so positions can be checked
        right[i] = 0.5f;
    }
    // Non-ASCII name: the path goes through UTF-8.
    const auto file = writeFloatWav (temp.folder.getChildFile (juce::String::fromUTF8 ("分析 ramp.wav")), { left, right }, rate);

    const auto all = engine::decodeMonoAudio (utf8 (file), 0.0, 10.0, 600.0);
    REQUIRE (all.result.wasOk());
    CHECK (all.sampleRate == rate);
    CHECK (all.samples.size() == 16000);   // a range past the end stops at the end
    CHECK (all.samples[0] == Catch::Approx (0.25f));
    CHECK (all.samples[8000] == Catch::Approx ((0.5f + 0.5f) / 2.0f));

    const auto part = engine::decodeMonoAudio (utf8 (file), 0.5, 1.0, 600.0);   // samples 4000..11999
    REQUIRE (part.result.wasOk());
    CHECK (part.samples.size() == 8000);
    CHECK (part.samples.front() == Catch::Approx ((4000.0f / 16000.0f + 0.5f) / 2.0f));

    const auto capped = engine::decodeMonoAudio (utf8 (file), 0.0, 2.0, 0.25);   // maxSeconds wins
    REQUIRE (capped.result.wasOk());
    CHECK (capped.samples.size() == 2000);

    const auto pastEnd = engine::decodeMonoAudio (utf8 (file), 5.0, 1.0, 600.0);
    REQUIRE (pastEnd.result.wasOk());
    CHECK (pastEnd.samples.empty());
}

TEST_CASE ("decodeMonoAudio fails cleanly", "[engine][analysis]")
{
    tests::TempFolder temp;
    const auto missing = engine::decodeMonoAudio (utf8 (temp.folder.getChildFile ("missing.wav")), 0.0, 1.0, 600.0);
    CHECK (missing.result.failed());
    CHECK (missing.samples.empty());

    const auto notAudio = temp.folder.getChildFile ("notes.txt");
    REQUIRE (notAudio.replaceWithText ("not audio"));
    CHECK (engine::decodeMonoAudio (utf8 (notAudio), 0.0, 1.0, 600.0).result.failed());

    const auto wav = tests::writeSineWav (temp.folder.getChildFile ("sine.wav"), 1.0);
    CHECK (engine::decodeMonoAudio (utf8 (wav), -1.0, 1.0, 600.0).result.failed());
    CHECK (engine::decodeMonoAudio (utf8 (wav), 0.0, 0.0, 600.0).result.failed());

    std::atomic<bool> cancel { true };
    const auto cancelled = engine::decodeMonoAudio (utf8 (wav), 0.0, 1.0, 600.0, &cancel);
    CHECK (cancelled.result.getError() == "Cancelled");
    CHECK (cancelled.samples.empty());
}

TEST_CASE ("MP3 import conversion writes an audible WAV and never overwrites it", "[engine][audio][mp3]")
{
    tests::TempFolder temp;
    const auto source = juce::File (AURORA_TEST_SOURCE_DIR).getChildFile ("engine/fixtures/test-tone.mp3");
    REQUIRE (source.existsAsFile());
    CHECK (source.getFileExtension() == ".mp3");

    juce::File wav;
    REQUIRE (engine::convertMp3ToWav (source, temp.folder, wav).wasOk());
    CHECK (wav.getFileName() == "test-tone.wav");
    CHECK (wav.existsAsFile());

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (wav));
    REQUIRE (reader != nullptr);
    CHECK (reader->sampleRate == Catch::Approx (44100.0));
    CHECK (reader->lengthInSamples > 20000);

    const auto count = (int) std::min<juce::int64> (reader->lengthInSamples, 4410);
    juce::AudioBuffer<float> samples ((int) reader->numChannels, count);
    REQUIRE (reader->read (&samples, 0, count, 0, true, true));
    float peak = 0.0f;
    for (int channel = 0; channel < samples.getNumChannels(); ++channel)
        peak = std::max (peak, samples.getMagnitude (channel, 0, count));
    CHECK (peak > 0.1f);

    juce::File secondWav;
    REQUIRE (engine::convertMp3ToWav (source, temp.folder, secondWav).wasOk());
    CHECK (secondWav.getFileName() == "test-tone 2.wav");
    CHECK (source.existsAsFile());
}

TEST_CASE ("Tempo and key of a decoded file", "[engine][analysis]")
{
    tests::TempFolder temp;
    constexpr double rate = 44100.0;
    namespace sig = analysis::testsignals;

    // 12 s: a 128 BPM click track mixed with an E minor chord progression; stereo.
    auto music = sig::chordProgression (4, true, 12.0, rate);
    const auto clicks = sig::clickTrack (128.0, 12.0, rate);
    for (size_t i = 0; i < music.size(); ++i)
        music[i] += 0.6f * clicks[i];

    const auto file = writeFloatWav (temp.folder.getChildFile ("song.wav"), { music, music }, rate);
    const auto audio = engine::decodeMonoAudio (utf8 (file), 0.0, 12.0, 600.0);
    REQUIRE (audio.result.wasOk());

    const auto tempo = analysis::estimateTempo (audio.samples, audio.sampleRate);
    REQUIRE (tempo.status == analysis::AnalysisStatus::ok);
    CHECK (tempo.bpm == Catch::Approx (128.0).margin (0.5));

    const auto key = analysis::estimateKey (audio.samples, audio.sampleRate);
    REQUIRE (key.status == analysis::AnalysisStatus::ok);
    CHECK (key.name() == "E minor");
}
