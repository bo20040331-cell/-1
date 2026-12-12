// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/analysis/AudioAnalysis.h"

#include "TestSignals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <limits>

using namespace aurora::analysis;
namespace sig = aurora::analysis::testsignals;

TEST_CASE ("Tempo of a click track", "[analysis][tempo]")
{
    const double bpm = GENERATE (80.0, 100.0, 120.0, 128.0, 140.0, 160.0);
    const auto audio = sig::clickTrack (bpm, 20.0, 44100.0);

    const auto result = estimateTempo (audio, 44100.0);

    INFO ("expected " << bpm << " got " << result.bpm << " (" << describe (result.status) << ")");
    REQUIRE (result.status == AnalysisStatus::ok);
    CHECK (result.bpm == Catch::Approx (bpm).margin (0.5));
    CHECK (result.confidence > 0.5);
}

TEST_CASE ("Tempo of a drum groove with bass, at several sample rates", "[analysis][tempo]")
{
    const auto [bpm, sampleRate] = GENERATE (table<double, double> ({
        { 96.0, 48000.0 },
        { 135.0, 44100.0 },
        { 110.0, 22050.0 },
        { 150.0, 96000.0 },
        { 100.0, 8000.0 },
        { 125.0, 384000.0 },
    }));
    const auto audio = sig::drumGroove (bpm, 30.0, sampleRate);

    const auto result = estimateTempo (audio, sampleRate);

    INFO ("expected " << bpm << " at " << sampleRate << " got " << result.bpm);
    REQUIRE (result.status == AnalysisStatus::ok);
    CHECK (result.bpm == Catch::Approx (bpm).margin (0.5));
}

TEST_CASE ("Tempo outside the range is reported as its double or half", "[analysis][tempo]")
{
    SECTION ("60 BPM in the default 70-180 range reads as 120")
    {
        const auto result = estimateTempo (sig::clickTrack (60.0, 30.0, 44100.0), 44100.0);
        REQUIRE (result.status == AnalysisStatus::ok);
        CHECK (result.bpm == Catch::Approx (120.0).margin (0.5));
    }

    SECTION ("the same audio with a 40-100 range reads as 60")
    {
        TempoOptions options;
        options.minBpm = 40.0;
        options.maxBpm = 100.0;
        const auto result = estimateTempo (sig::clickTrack (60.0, 30.0, 44100.0), 44100.0, options);
        REQUIRE (result.status == AnalysisStatus::ok);
        CHECK (result.bpm == Catch::Approx (60.0).margin (0.5));
    }
}

TEST_CASE ("Tempo analysis only reads the first maxSeconds", "[analysis][tempo]")
{
    auto audio = sig::clickTrack (120.0, 10.0, 44100.0);
    const auto noise = sig::whiteNoise (60.0, 44100.0, 0.8f);
    audio.insert (audio.end(), noise.begin(), noise.end());

    TempoOptions options;
    options.maxSeconds = 10.0;
    const auto result = estimateTempo (audio, 44100.0, options);

    REQUIRE (result.status == AnalysisStatus::ok);
    CHECK (result.bpm == Catch::Approx (120.0).margin (0.5));
}

TEST_CASE ("Tempo analysis refuses audio it cannot judge", "[analysis][tempo]")
{
    CHECK (estimateTempo (sig::silence (10.0, 44100.0), 44100.0).status == AnalysisStatus::silent);
    CHECK (estimateTempo (sig::clickTrack (120.0, 3.0, 44100.0), 44100.0).status == AnalysisStatus::tooShort);
    CHECK (estimateTempo ({}, 44100.0).status == AnalysisStatus::tooShort);

    const auto noise = estimateTempo (sig::whiteNoise (20.0, 44100.0), 44100.0);
    INFO ("noise confidence " << noise.confidence << " bpm " << noise.bpm);
    CHECK (noise.status == AnalysisStatus::noClearResult);
    CHECK (noise.bpm == 0.0);
}

TEST_CASE ("Tempo analysis rejects invalid input", "[analysis][tempo]")
{
    auto audio = sig::clickTrack (120.0, 10.0, 44100.0);

    CHECK (estimateTempo (audio, 0.0).status == AnalysisStatus::invalidInput);
    CHECK (estimateTempo (audio, 7999.0).status == AnalysisStatus::invalidInput);
    CHECK (estimateTempo (audio, 384001.0).status == AnalysisStatus::invalidInput);
    CHECK (estimateTempo (audio, std::numeric_limits<double>::quiet_NaN()).status == AnalysisStatus::invalidInput);

    TempoOptions narrow;
    narrow.minBpm = 100.0;
    narrow.maxBpm = 150.0;   // less than 1.9x: could miss every reading of the beat
    CHECK (estimateTempo (audio, 44100.0, narrow).status == AnalysisStatus::invalidInput);

    TempoOptions noLength;
    noLength.maxSeconds = 0.0;
    CHECK (estimateTempo (audio, 44100.0, noLength).status == AnalysisStatus::invalidInput);

    audio[1000] = std::numeric_limits<float>::infinity();
    CHECK (estimateTempo (audio, 44100.0).status == AnalysisStatus::invalidInput);
}

TEST_CASE ("Tempo analysis stops when cancelled", "[analysis][tempo]")
{
    std::atomic<bool> cancel { true };
    TempoOptions options;
    options.cancel = &cancel;

    const auto result = estimateTempo (sig::clickTrack (120.0, 20.0, 44100.0), 44100.0, options);
    CHECK (result.status == AnalysisStatus::cancelled);
    CHECK (result.bpm == 0.0);
}
