// SPDX-License-Identifier: AGPL-3.0-only
// M1c engine tests: master volume (SetMasterVolumeCommand) and Export WAV.
// The exported file is read back, so these also check that the master volume
// really reaches the final mix.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/MixerCommands.h"
#include "aurora/engine/testing/HostedAudio.h"
#include "aurora/project/ProjectFile.h"
#include "EngineTestHost.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace aurora;
using Catch::Approx;

namespace
{
    engine::EngineHost& getHost()   { return tests::getEngineHost(); }

    struct TempFolder
    {
        TempFolder()  { folder.createDirectory(); }
        ~TempFolder() { folder.deleteRecursively(); }
        juce::File folder = juce::File::createTempFile ("aurora-export-test");
    };

    std::filesystem::path toPath (const juce::File& f)
    {
        return project::ProjectFile::pathFromUtf8 (f.getFullPathName().toStdString());
    }

    juce::File writeSineWav (const juce::File& file, double seconds, float amplitude = 0.5f)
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
        stream.release();
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        return file;
    }

    struct WavInfo
    {
        double sampleRate = 0;
        int bitsPerSample = 0;
        int channels = 0;
        double seconds = 0;
        float peak = 0;
    };

    WavInfo readWav (const juce::File& file)
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (file.createInputStream().release(), true));
        REQUIRE (reader != nullptr);

        WavInfo info;
        info.sampleRate = reader->sampleRate;
        info.bitsPerSample = (int) reader->bitsPerSample;
        info.channels = (int) reader->numChannels;
        info.seconds = (double) reader->lengthInSamples / reader->sampleRate;

        juce::Range<float> levels[2];
        reader->readMaxLevels (0, reader->lengthInSamples, levels, 2);
        for (auto& r : levels)
            info.peak = std::max ({ info.peak, std::abs (r.getStart()), std::abs (r.getEnd()) });
        return info;
    }

    float dbToGain (float db) { return std::pow (10.0f, db / 20.0f); }
}

TEST_CASE ("A new project's master volume is 0 dB", "[engine][mixer]")
{
    engine::EditSession session (getHost());
    CHECK (session.getMasterVolumeDb() == Approx (0.0f).margin (0.01));

    session.reset();
    CHECK (session.getMasterVolumeDb() == Approx (0.0f).margin (0.01));
}

TEST_CASE ("Set master volume: undo, redo and range check", "[engine][mixer][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;

    REQUIRE (bus.execute (std::make_unique<engine::SetMasterVolumeCommand> (session, -6.0f)).wasOk());
    CHECK (session.getMasterVolumeDb() == Approx (-6.0f).margin (0.01));
    CHECK (bus.getUndoDescription() == "Set Master Volume to -6.0 dB");

    REQUIRE (bus.undo().wasOk());
    CHECK (session.getMasterVolumeDb() == Approx (0.0f).margin (0.01));

    REQUIRE (bus.redo().wasOk());
    CHECK (session.getMasterVolumeDb() == Approx (-6.0f).margin (0.01));

    for (float bad : { -61.0f, 6.5f, std::nanf (""), INFINITY })
    {
        CHECK (bus.execute (std::make_unique<engine::SetMasterVolumeCommand> (session, bad)).failed());
        CHECK (session.getMasterVolumeDb() == Approx (-6.0f).margin (0.01));
    }

    CHECK (bus.execute (std::make_unique<engine::SetMasterVolumeCommand> (session, -60.0f)).wasOk());
    CHECK (bus.execute (std::make_unique<engine::SetMasterVolumeCommand> (session, 6.0f)).wasOk());
    CHECK (session.getMasterVolumeDb() == Approx (6.0f).margin (0.01));
}

TEST_CASE ("A fader drag in a transaction is one undo step", "[engine][mixer][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;

    REQUIRE (bus.beginTransaction ("Set Master Volume").wasOk());
    for (float db : { -1.0f, -2.5f, -4.0f, -3.0f })
        REQUIRE (bus.execute (std::make_unique<engine::SetMasterVolumeCommand> (session, db)).wasOk());
    REQUIRE (bus.commitTransaction().wasOk());

    CHECK (bus.getNumUndoSteps() == 1);
    CHECK (session.getMasterVolumeDb() == Approx (-3.0f).margin (0.01));

    REQUIRE (bus.undo().wasOk());
    CHECK (session.getMasterVolumeDb() == Approx (0.0f).margin (0.01));
}

TEST_CASE ("Master volume is saved with the project", "[engine][mixer][project]")
{
    TempFolder temp;
    const auto folder = temp.folder.getChildFile ("Song.aurora");

    {
        engine::EditSession session (getHost());
        commands::CommandBus bus;
        REQUIRE (bus.execute (std::make_unique<engine::SetMasterVolumeCommand> (session, -9.0f)).wasOk());
        REQUIRE (session.saveContent (toPath (folder)).wasOk());
    }

    engine::EditSession reopened (getHost());
    REQUIRE (reopened.loadContent (toPath (folder), 2).wasOk());
    CHECK (reopened.getMasterVolumeDb() == Approx (-9.0f).margin (0.01));
}

TEST_CASE ("Export WAV writes the whole project with the master volume", "[engine][export]")
{
    TempFolder temp;
    const auto source = writeSineWav (temp.folder.getChildFile ("sine.wav"), 1.0, 0.5f);
    const auto target = temp.folder.getChildFile ("out/Mix.wav");

    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, source, 0.5)).wasOk());

    REQUIRE (session.exportWav (target).wasOk());   // defaults: 48 kHz, 24 bit
    CHECK_FALSE (target.getSiblingFile ("Mix.aurora-export.tmp.wav").exists());

    auto info = readWav (target);
    CHECK (info.sampleRate == 48000.0);
    CHECK (info.bitsPerSample == 24);
    CHECK (info.channels == 2);
    CHECK (info.seconds == Approx (1.5).margin (0.02));   // from 0 to the end of the clip
    const auto peakAt0dB = info.peak;
    CHECK (peakAt0dB == Approx (0.5f).margin (0.03));

    // -6 dB on the master halves the exported level; the file is replaced.
    REQUIRE (bus.execute (std::make_unique<engine::SetMasterVolumeCommand> (session, -6.0f)).wasOk());
    REQUIRE (session.exportWav (target, { 44100.0, 16 }).wasOk());

    info = readWav (target);
    CHECK (info.sampleRate == 44100.0);
    CHECK (info.bitsPerSample == 16);
    CHECK (info.peak == Approx (peakAt0dB * dbToGain (-6.0f)).margin (0.02));

    // Export stops playback itself (the render takes over the Edit).
    session.play();
    REQUIRE (session.isPlaying());
    REQUIRE (session.exportWav (target).wasOk());
    CHECK_FALSE (session.isPlaying());

    // Exporting changes nothing in the project.
    CHECK (bus.getNumUndoSteps() == 2);
    CHECK (session.getAudioClips().size() == 1);
}

TEST_CASE ("Export WAV excludes the application metronome", "[engine][export][metronome]")
{
    TempFolder temp;
    const auto silent = writeSineWav (temp.folder.getChildFile ("silence.wav"), 1.0, 0.0f);
    const auto target = temp.folder.getChildFile ("click-free.wav");
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, silent)).wasOk());
    REQUIRE (session.setMetronomeSettings ({ true, -6.0f, false, false }).wasOk());
    REQUIRE (session.exportWav (target).wasOk());
    CHECK (readWav (target).peak < 0.005f);
    CHECK (session.getMetronomeSettings().enabled); // export restores the monitoring preference
}

TEST_CASE ("Metronome gain respects Tracktion's reachable range", "[engine][metronome][commands]")
{
    engine::EditSession session (getHost());
    const auto initial = session.getMetronomeSettings();

    CHECK (engine::validateMetronomeSettings ({ true, engine::minimumMetronomeGainDb, false, false }).wasOk());
    CHECK (engine::validateMetronomeSettings ({ true, engine::maximumMetronomeGainDb, false, false }).wasOk());
    CHECK (engine::validateMetronomeSettings ({ true, engine::minimumMetronomeGainDb - 0.01f, false, false }).failed());
    CHECK (engine::validateMetronomeSettings ({ true, 0.01f, false, false }).failed());
    CHECK (engine::validateMetronomeSettings ({ true, std::nanf (""), false, false }).failed());

    CHECK (session.setMetronomeSettings ({ true, engine::minimumMetronomeGainDb, false, false }).wasOk());
    CHECK (session.setMetronomeSettings ({ true, -60.0f, false, false }).failed());
    CHECK (session.getMetronomeSettings().gainDb == engine::minimumMetronomeGainDb);
    REQUIRE (session.setMetronomeSettings (initial).wasOk());
}

TEST_CASE ("Metronome renders one click per beat and stays silent when disabled", "[engine][render][metronome]")
{
    constexpr double sampleRate = 44100.0;
    constexpr int blockSize = 512;
    engine::testing::HostedAudio audio (getHost(), sampleRate, blockSize, 2);
    TempFolder temp;
    const auto silent = writeSineWav (temp.folder.getChildFile ("silence.wav"), 3.5, 0.0f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, silent, 0.0)).wasOk());
    REQUIRE (session.setMetronomeSettings ({ true, -6.0f, false, false }).wasOk());

    const auto capture = [&] (double seconds)
    {
        std::vector<float> peaks;
        juce::AudioBuffer<float> buffer (2, blockSize);
        const auto blocks = (int) std::ceil (seconds * sampleRate / blockSize);
        peaks.reserve ((size_t) blocks);
        for (int i = 0; i < blocks; ++i)
        {
            buffer.clear();
            audio.process (buffer);
            peaks.push_back (std::max (buffer.getMagnitude (0, blockSize), buffer.getMagnitude (1, blockSize)));
        }
        return peaks;
    };
    const auto peakIn = [&] (const std::vector<float>& peaks, double begin, double end)
    {
        const auto first = std::max (0, (int) std::floor (begin * sampleRate / blockSize));
        const auto last = std::min ((int) peaks.size(), (int) std::ceil (end * sampleRate / blockSize));
        float peak = 0.0f;
        for (int i = first; i < last; ++i)
            peak = std::max (peak, peaks[(size_t) i]);
        return peak;
    };

    session.play();
    REQUIRE (session.isPlaying());
    const auto rendered = capture (3.1);
    for (int beat = 0; beat < 6; ++beat)
    {
        const auto start = beat * 0.5;
        CHECK (peakIn (rendered, start, start + 0.08) > 0.005f);
        CHECK (peakIn (rendered, start + 0.18, start + 0.42) < 0.001f);
    }

    session.stop();
    auto settings = session.getMetronomeSettings();
    settings.enabled = false;
    REQUIRE (session.setMetronomeSettings (settings).wasOk());
    session.setPositionSeconds (0.0);
    session.play();
    const auto disabled = capture (0.8);
    CHECK (peakIn (disabled, 0.0, 0.8) < 0.001f);
    session.stop();
}

TEST_CASE ("Cycle playback wraps the transport to its saved range", "[engine][render][cycle]")
{
    constexpr double sampleRate = 44100.0;
    constexpr int blockSize = 512;
    engine::testing::HostedAudio audio (getHost(), sampleRate, blockSize, 2);
    TempFolder temp;
    const auto silent = writeSineWav (temp.folder.getChildFile ("silence.wav"), 4.0, 0.0f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, silent, 0.0)).wasOk());

    project::ProjectSettings settings;
    settings.tempoBpm = 120.0;
    settings.loopRange = project::LoopRange { 2.0, 4.0 }; // seconds 1 through 2 at 120 BPM
    settings.loopEnabled = true;
    session.applySettings (settings);
    session.setPositionSeconds (1.0);
    session.play();
    REQUIRE (session.isPlaying());

    juce::AudioBuffer<float> buffer (2, blockSize);
    auto previous = session.getPositionSeconds();
    bool wrapped = false;
    const auto blocks = (int) std::ceil (2.5 * sampleRate / blockSize);
    for (int i = 0; i < blocks; ++i)
    {
        buffer.clear();
        audio.process (buffer);
        const auto position = session.getPositionSeconds();
        if (previous > 1.85 && position < 1.2)
            wrapped = true;
        previous = position;
    }
    CHECK (wrapped);
    session.stop();
}

TEST_CASE ("Export refuses an empty project and bad options without touching the target", "[engine][export]")
{
    TempFolder temp;
    const auto target = temp.folder.getChildFile ("Mix.wav");
    REQUIRE (target.replaceWithText ("keep me"));

    engine::EditSession session (getHost());
    CHECK (session.exportWav (target).failed());   // empty project
    CHECK (target.loadFileAsString() == "keep me");

    const auto source = writeSineWav (temp.folder.getChildFile ("sine.wav"), 0.5);
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, source)).wasOk());

    CHECK (session.exportWav (target, { 48000.0, 12 }).failed());
    CHECK (session.exportWav (target, { 0.0, 24 }).failed());
    CHECK (session.exportWav (temp.folder).failed());   // a folder, not a file
    CHECK (target.loadFileAsString() == "keep me");
}
