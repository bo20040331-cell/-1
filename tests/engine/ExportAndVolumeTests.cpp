// SPDX-License-Identifier: AGPL-3.0-only
// M1c engine tests: master volume (SetMasterVolumeCommand) and Export WAV.
// The exported file is read back, so these also check that the master volume
// really reaches the final mix.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/MixerCommands.h"
#include "aurora/project/ProjectFile.h"
#include "EngineTestHost.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>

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
