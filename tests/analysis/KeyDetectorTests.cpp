// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/analysis/AudioAnalysis.h"

#include "TestSignals.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <limits>

using namespace aurora::analysis;
namespace sig = aurora::analysis::testsignals;

TEST_CASE ("Key of a major chord progression in every key", "[analysis][key]")
{
    const int tonic = GENERATE (range (0, 12));
    const auto result = estimateKey (sig::chordProgression (tonic, false, 8.0, 44100.0), 44100.0);

    INFO ("tonic " << tonic << " got " << result.name() << " (" << describe (result.status) << ")");
    REQUIRE (result.status == AnalysisStatus::ok);
    CHECK (result.tonic == tonic);
    CHECK (result.mode == KeyMode::major);
    CHECK (result.confidence > 0.0);
}

TEST_CASE ("Key of a minor chord progression in every key", "[analysis][key]")
{
    const int tonic = GENERATE (range (0, 12));
    const auto result = estimateKey (sig::chordProgression (tonic, true, 8.0, 48000.0), 48000.0);

    INFO ("tonic " << tonic << " got " << result.name() << " (" << describe (result.status) << ")");
    REQUIRE (result.status == AnalysisStatus::ok);
    CHECK (result.tonic == tonic);
    CHECK (result.mode == KeyMode::minor);
}

TEST_CASE ("Key does not change with loudness or sample rate", "[analysis][key]")
{
    for (const double sampleRate : { 8000.0, 22050.0, 44100.0, 96000.0, 384000.0 })
    {
        auto audio = sig::chordProgression (7, false, 8.0, sampleRate);   // G major
        for (auto& s : audio)
            s *= 0.05f;

        const auto result = estimateKey (audio, sampleRate);
        INFO ("sample rate " << sampleRate << " got " << result.name());
        REQUIRE (result.status == AnalysisStatus::ok);
        CHECK (result.name() == "G major");
    }
}

TEST_CASE ("Key analysis ignores drums", "[analysis][key]")
{
    auto audio = sig::chordProgression (9, true, 12.0, 44100.0);   // A minor
    const auto drums = sig::drumGroove (120.0, 12.0, 44100.0);
    for (std::size_t i = 0; i < audio.size(); ++i)
        audio[i] += 0.5f * drums[i];

    const auto result = estimateKey (audio, 44100.0);
    INFO ("got " << result.name());
    REQUIRE (result.status == AnalysisStatus::ok);
    CHECK (result.name() == "A minor");
}

TEST_CASE ("Key analysis refuses audio it cannot judge", "[analysis][key]")
{
    CHECK (estimateKey (sig::silence (5.0, 44100.0), 44100.0).status == AnalysisStatus::silent);
    CHECK (estimateKey (sig::chordProgression (0, false, 1.0, 44100.0), 44100.0).status == AnalysisStatus::tooShort);
    CHECK (estimateKey ({}, 44100.0).status == AnalysisStatus::tooShort);

    const auto noise = estimateKey (sig::whiteNoise (8.0, 44100.0), 44100.0);
    CHECK (noise.status == AnalysisStatus::noClearResult);
    CHECK (noise.name().empty());
}

TEST_CASE ("Key analysis rejects invalid input and stops when cancelled", "[analysis][key]")
{
    auto audio = sig::chordProgression (0, false, 4.0, 44100.0);

    CHECK (estimateKey (audio, 1000.0).status == AnalysisStatus::invalidInput);
    CHECK (estimateKey (audio, 7999.0).status == AnalysisStatus::invalidInput);
    CHECK (estimateKey (audio, 384001.0).status == AnalysisStatus::invalidInput);

    std::atomic<bool> cancel { true };
    AnalysisOptions options;
    options.cancel = &cancel;
    CHECK (estimateKey (audio, 44100.0, options).status == AnalysisStatus::cancelled);

    audio[10] = std::numeric_limits<float>::quiet_NaN();
    CHECK (estimateKey (audio, 44100.0).status == AnalysisStatus::invalidInput);
}

TEST_CASE ("Key names use conventional spellings", "[analysis][key]")
{
    CHECK (tonicName (0, KeyMode::major) == "C");
    CHECK (tonicName (1, KeyMode::major) == "Db");
    CHECK (tonicName (1, KeyMode::minor) == "C#");
    CHECK (tonicName (6, KeyMode::major) == "F#");
    CHECK (tonicName (8, KeyMode::major) == "Ab");
    CHECK (tonicName (8, KeyMode::minor) == "G#");
    CHECK (tonicName (10, KeyMode::minor) == "Bb");
    CHECK (tonicName (-1, KeyMode::major) == "B");

    KeyEstimate estimate;
    estimate.status = AnalysisStatus::ok;
    estimate.tonic = 3;
    estimate.mode = KeyMode::minor;
    CHECK (estimate.name() == "Eb minor");

    estimate.status = AnalysisStatus::noClearResult;
    CHECK (estimate.name().empty());
}
