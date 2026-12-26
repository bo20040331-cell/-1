// SPDX-License-Identifier: AGPL-3.0-only
// M4b engine tests: built-in track effects (add / remove / settings / bypass),
// undoable, heard in the rendered sound and saved with the project.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/EffectCommands.h"
#include "aurora/engine/TrackCommands.h"
#include "aurora/engine/testing/HostedAudio.h"
#include "aurora/project/ProjectDocument.h"
#include "EngineTestHost.h"
#include "EngineTestUtils.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace aurora;
using Catch::Approx;
using tests::TempFolder;
using tests::writeSineWav;

namespace
{
    engine::EngineHost& getHost()   { return tests::getEngineHost(); }

    engine::EffectId addEffect (commands::CommandBus& bus, engine::EditSession& s, engine::TrackId track,
                                engine::EffectKind kind, int index = -1)
    {
        auto command = std::make_unique<engine::AddEffectCommand> (s, track, kind, index);
        auto* raw = command.get();
        REQUIRE (bus.execute (std::move (command)).wasOk());
        return raw->getEffectId();
    }

    std::vector<engine::EffectKind> kinds (const engine::EditSession& s, engine::TrackId track)
    {
        std::vector<engine::EffectKind> result;
        for (const auto& e : s.getTrackEffects (track))
            result.push_back (e.kind);
        return result;
    }

    std::vector<engine::EffectId> ids (const engine::EditSession& s, engine::TrackId track)
    {
        std::vector<engine::EffectId> result;
        for (const auto& e : s.getTrackEffects (track))
            result.push_back (e.effectId);
        return result;
    }

    float parameter (const engine::EditSession& s, engine::TrackId track, engine::EffectId effect, const std::string& id)
    {
        for (const auto& e : s.getTrackEffects (track))
            if (e.effectId == effect)
                for (const auto& p : e.parameters)
                    if (p.id == id)
                        return p.value;
        FAIL ("no such parameter");
        return 0.0f;
    }

    void set (commands::CommandBus& bus, engine::EditSession& s, engine::TrackId track, engine::EffectId effect,
              const std::string& id, float value)
    {
        REQUIRE (bus.execute (std::make_unique<engine::SetEffectParameterCommand> (s, track, effect, id, value)).wasOk());
    }
}

TEST_CASE ("Effects are added, ordered, removed and put back by undo and redo", "[engine][effects][commands]")
{
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::AddTrackCommand> (session)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;
    CHECK (session.getTrackEffects (track).empty());

    const auto eq = addEffect (bus, session, track, engine::EffectKind::equaliser);
    const auto reverb = addEffect (bus, session, track, engine::EffectKind::reverb);
    const auto comp = addEffect (bus, session, track, engine::EffectKind::compressor, 1);   // between the two
    CHECK (kinds (session, track) == std::vector { engine::EffectKind::equaliser, engine::EffectKind::compressor,
                                                   engine::EffectKind::reverb });
    CHECK (ids (session, track) == std::vector { eq, comp, reverb });

    // Every effect describes its settings, with default values in range.
    for (const auto& e : session.getTrackEffects (track))
    {
        CHECK (e.enabled);
        CHECK (! e.name.empty());
        CHECK (! e.parameters.empty());
        for (const auto& p : e.parameters)
        {
            CHECK (p.value >= p.minValue);
            CHECK (p.value <= p.maxValue);
            CHECK (! p.valueText.empty());
        }
    }

    // Change a setting, remove the middle one; undo puts it back in place with
    // the same id and the changed setting (not the default).
    set (bus, session, track, comp, "attack", 20.0f);
    REQUIRE (bus.execute (std::make_unique<engine::RemoveEffectCommand> (session, track, comp)).wasOk());
    CHECK (ids (session, track) == std::vector { eq, reverb });
    REQUIRE (bus.undo().wasOk());
    CHECK (ids (session, track) == std::vector { eq, comp, reverb });
    CHECK (parameter (session, track, comp, "attack") == Approx (20.0f).margin (0.01f));
    REQUIRE (bus.redo().wasOk());
    CHECK (ids (session, track) == std::vector { eq, reverb });
    REQUIRE (bus.undo().wasOk());
    CHECK (parameter (session, track, comp, "attack") == Approx (20.0f).margin (0.01f));
    REQUIRE (bus.undo().wasOk());   // the attack change
    CHECK (parameter (session, track, comp, "attack") == Approx (100.0f).margin (0.01f));

    // Undo the adds, then redo them: same ids, same order.
    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    CHECK (session.getTrackEffects (track).empty());
    REQUIRE (bus.redo().wasOk());
    REQUIRE (bus.redo().wasOk());
    REQUIRE (bus.redo().wasOk());
    CHECK (ids (session, track) == std::vector { eq, comp, reverb });

    // Refused: unknown track or effect, unknown setting, out of range, a full chain.
    CHECK (bus.execute (std::make_unique<engine::AddEffectCommand> (session, 999, engine::EffectKind::delay)).failed());
    CHECK (bus.execute (std::make_unique<engine::RemoveEffectCommand> (session, track, 999)).failed());
    CHECK (bus.execute (std::make_unique<engine::SetEffectParameterCommand> (session, track, reverb, "no such", 0.5f)).failed());
    CHECK (bus.execute (std::make_unique<engine::SetEffectParameterCommand> (session, track, reverb, "room size", 2.0f)).failed());
    for (int i = 3; i < engine::EditSession::maxEffectsPerTrack; ++i)
        addEffect (bus, session, track, engine::EffectKind::delay);
    CHECK (bus.execute (std::make_unique<engine::AddEffectCommand> (session, track, engine::EffectKind::delay)).failed());
    CHECK ((int) session.getTrackEffects (track).size() == engine::EditSession::maxEffectsPerTrack);
}

TEST_CASE ("Effect settings and bypass change the rendered sound", "[engine][effects][render]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.5f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;
    const auto dryPeak = session.measureOutputPeak (0.0, 1.0);
    REQUIRE (dryPeak > 0.4f);

    // Reverb with no dry and no wet signal: silence. Bypassed: the dry sound again.
    const auto reverb = addEffect (bus, session, track, engine::EffectKind::reverb);
    set (bus, session, track, reverb, "dry level", 0.0f);
    set (bus, session, track, reverb, "wet level", 0.0f);
    CHECK (session.measureOutputPeak (0.1, 0.9) < 0.01f);
    REQUIRE (bus.execute (std::make_unique<engine::SetEffectEnabledCommand> (session, track, reverb, false)).wasOk());
    CHECK_FALSE (session.getTrackEffects (track)[0].enabled);
    CHECK (session.measureOutputPeak (0.1, 0.9) == Approx (dryPeak).margin (0.02f));
    REQUIRE (bus.undo().wasOk());   // bypass
    CHECK (session.measureOutputPeak (0.1, 0.9) < 0.01f);
    REQUIRE (bus.undo().wasOk());   // wet level
    REQUIRE (bus.undo().wasOk());   // dry level
    CHECK (parameter (session, track, reverb, "dry level") > 0.0f);
    REQUIRE (bus.undo().wasOk());   // add reverb
    CHECK (session.getTrackEffects (track).empty());

    // Delay, fully wet and without feedback: the output is the input moved
    // later by the delay length. (Renders start at 0, so the delay line fills
    // as it would when playing from the start.)
    const auto delay = addEffect (bus, session, track, engine::EffectKind::delay);
    set (bus, session, track, delay, "feedback", -30.0f);
    set (bus, session, track, delay, "mix proportion", 1.0f);
    CHECK (parameter (session, track, delay, "length") == Approx (150.0f));
    CHECK (session.measureOutputPeak (0.0, 0.14) < 0.001f);    // nothing until the echo
    CHECK (session.measureOutputPeak (0.0, 0.45) > 0.3f);

    set (bus, session, track, delay, "length", 500.0f);
    CHECK (session.measureOutputPeak (0.0, 0.45) < 0.001f);
    CHECK (session.measureOutputPeak (0.0, 0.8) > 0.3f);
    REQUIRE (bus.undo().wasOk());
    CHECK (parameter (session, track, delay, "length") == Approx (150.0f));
    CHECK (session.measureOutputPeak (0.0, 0.45) > 0.3f);
    CHECK (bus.execute (std::make_unique<engine::SetEffectParameterCommand> (session, track, delay, "length", 5000.0f)).failed());
}

TEST_CASE ("Compressor settings change the rendered sound", "[engine][effects][render]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.5f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;
    const auto dryPeak = session.measureOutputPeak (0.3, 0.9);
    REQUIRE (dryPeak > 0.4f);

    const auto comp = addEffect (bus, session, track, engine::EffectKind::compressor);
    set (bus, session, track, comp, "threshold", 1.0f);   // 0 dB: the tone stays below it
    CHECK (session.measureOutputPeak (0.3, 0.9) == Approx (dryPeak).margin (0.03f));

    // Output gain -6 dB: half the level.
    set (bus, session, track, comp, "output gain", -6.0f);
    CHECK (session.measureOutputPeak (0.3, 0.9) == Approx (dryPeak * 0.5f).margin (0.03f));
    REQUIRE (bus.undo().wasOk());

    // Threshold -20 dB, ratio 20:1, fast attack: the -6 dB tone is pressed far down.
    set (bus, session, track, comp, "attack", 0.3f);
    set (bus, session, track, comp, "threshold", 0.1f);
    set (bus, session, track, comp, "ratio", 0.05f);
    const auto compressed = session.measureOutputPeak (0.3, 0.9);
    CHECK (compressed < dryPeak * 0.5f);
    CHECK (compressed > 0.01f);

    // Undo the three changes: the sound is back.
    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    REQUIRE (bus.undo().wasOk());
    CHECK (session.measureOutputPeak (0.3, 0.9) == Approx (dryPeak).margin (0.03f));
}

TEST_CASE ("Changing the delay length while playing keeps playing from the same place", "[engine][effects][realtime]")
{
    // Tone 0..0.3 s, silence 0.3..0.8 s, tone 0.8..3.0 s: what is heard tells where playback is.
    TempFolder temp;
    const auto wav = temp.folder.getChildFile ("gap.wav");
    {
        constexpr double rate = 44100.0;
        juce::AudioBuffer<float> b (2, (int) (rate * 3.0));
        b.clear();
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const auto t = i / rate;
            if (t < 0.3 || t >= 0.8)
                for (int c = 0; c < 2; ++c)
                    b.setSample (c, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * t));
        }
        juce::WavAudioFormat format;
        auto stream = wav.createOutputStream();
        REQUIRE (stream != nullptr);
        std::unique_ptr<juce::AudioFormatWriter> writer (format.createWriterFor (stream.get(), rate, 2, 16, {}, 0));
        REQUIRE (writer != nullptr);
        stream.release();
        writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }

    engine::testing::HostedAudio audio (getHost(), 44100.0, 512, 2);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;
    const auto delay = addEffect (bus, session, track, engine::EffectKind::delay);
    set (bus, session, track, delay, "mix proportion", 0.0f);   // dry only: no echoes

    auto run = [&audio] (int blocks)   // 512 samples = 11.6 ms each
    {
        juce::AudioBuffer<float> buffer (2, audio.getBlockSize());
        float peak = 0.0f;
        for (int b = 0; b < blocks; ++b)
        {
            buffer.clear();
            audio.process (buffer);
            peak = std::max (peak, buffer.getMagnitude (0, buffer.getNumSamples()));
        }
        return peak;
    };

    // On a slow machine the first blocks are silent although playback already moves on
    // (the file is not read yet), so follow the sound instead of counting from play().
    auto runUntil = [&run] (bool wantSound, int maxBlocks)
    {
        const auto deadline = juce::Time::getMillisecondCounter() + 10000;
        for (int b = 0; b < maxBlocks && juce::Time::getMillisecondCounter() < deadline; ++b)
        {
            if ((run (1) > 0.1f) == wantSound)
                return true;
            if (b % 8 == 7)
                juce::Thread::sleep (5);   // give a graph being built on another thread time
        }
        return false;
    };

    // Once with sound, so that the file is ready; then from the beginning. Without this the
    // first sound heard can already be the second tone, when the first went by unread.
    session.play();
    REQUIRE (runUntil (true, 2000));
    session.stop();
    session.setPositionSeconds (0.0);
    REQUIRE (runUntil (false, 200));
    session.play();
    REQUIRE (runUntil (true, 2000));   // the first tone has started
    REQUIRE (runUntil (false, 40));    // .. and ended (0.30 s): now at the start of the gap
    CHECK (run (5) < 0.01f);           // 0.30 .. 0.36 s
    set (bus, session, track, delay, "length", 1500.0f);
    CHECK (session.isPlaying());
    CHECK (run (12) < 0.01f);          // still in the gap: playback did not jump back to the start
    CHECK (runUntil (true, 80));       // the second tone (from 0.80 s), so it kept going forward
    REQUIRE (bus.undo().wasOk());
    CHECK (session.isPlaying());
    CHECK (runUntil (true, 80));       // still in the second tone (until 3.0 s)
    session.stop();
}

TEST_CASE ("Effects are saved with the project and come back with a deleted track", "[engine][effects][project]")
{
    TempFolder temp;
    const auto folder = temp.folder.getChildFile ("Fx.aurora");
    engine::EditSession session (getHost());
    project::ProjectDocument document;
    document.setContent (&session);
    REQUIRE (document.execute (std::make_unique<engine::AddTrackCommand> (session, -1, engine::TrackKind::instrument)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;

    auto add = [&] (engine::EffectKind kind)
    {
        auto command = std::make_unique<engine::AddEffectCommand> (session, track, kind);
        auto* raw = command.get();
        REQUIRE (document.execute (std::move (command)).wasOk());
        return raw->getEffectId();
    };
    const auto comp = add (engine::EffectKind::compressor);
    const auto delay = add (engine::EffectKind::delay);
    REQUIRE (document.execute (std::make_unique<engine::SetEffectParameterCommand> (session, track, comp, "attack", 20.0f)).wasOk());
    REQUIRE (document.execute (std::make_unique<engine::SetEffectParameterCommand> (session, track, delay, "length", 400.0f)).wasOk());
    REQUIRE (document.execute (std::make_unique<engine::SetEffectEnabledCommand> (session, track, delay, false)).wasOk());
    CHECK (session.isInstrumentTrack (track));   // the synth stays first, effects after it
    REQUIRE (document.saveAs (tests::toPath (folder)).wasOk());

    document.createNew();
    REQUIRE (document.open (tests::toPath (folder)).wasOk());
    const auto reopened = session.getAudioTracks().at (0).trackId;
    REQUIRE (ids (session, reopened) == std::vector { comp, delay });
    CHECK (parameter (session, reopened, comp, "attack") == Approx (20.0f).margin (0.01f));
    CHECK (parameter (session, reopened, delay, "length") == Approx (400.0f));
    CHECK_FALSE (session.getTrackEffects (reopened)[1].enabled);
    CHECK (session.isInstrumentTrack (reopened));

    // Delete the track, undo: the effects come back with their ids and settings.
    REQUIRE (document.execute (std::make_unique<engine::DeleteTrackCommand> (session, reopened)).wasOk());
    REQUIRE (document.getCommandBus().undo().wasOk());
    REQUIRE (ids (session, reopened) == std::vector { comp, delay });
    CHECK (parameter (session, reopened, comp, "attack") == Approx (20.0f).margin (0.01f));
    document.setContent (nullptr);
}
