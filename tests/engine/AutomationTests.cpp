// SPDX-License-Identifier: AGPL-3.0-only
// M4c engine tests: automation curves on track volume / pan and effect
// parameters: heard in the rendered sound, undoable, saved with the project.

#include "aurora/commands/CommandBus.h"
#include "aurora/engine/AudioClipCommands.h"
#include "aurora/engine/AutomationCommands.h"
#include "aurora/engine/EditSession.h"
#include "aurora/engine/EffectCommands.h"
#include "aurora/engine/TrackCommands.h"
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

    using Points = std::vector<engine::AutomationPoint>;

    core::Result automate (commands::CommandBus& bus, engine::EditSession& s, engine::TrackId track,
                           engine::EffectId effect, const std::string& id, Points points)
    {
        return bus.execute (std::make_unique<engine::SetAutomationCommand> (s, track, effect, id, std::move (points)));
    }

    /** Peak of the left and right channel between two times, from an exported WAV. */
    std::pair<float, float> channelPeaks (engine::EditSession& s, const juce::File& target, double from, double to)
    {
        REQUIRE (s.exportWav (target, { 44100.0, 24 }).wasOk());
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (target.createInputStream().release(), true));
        REQUIRE (reader != nullptr);
        const auto start = (juce::int64) (from * reader->sampleRate);
        const auto length = std::min ((juce::int64) ((to - from) * reader->sampleRate), reader->lengthInSamples - start);
        REQUIRE (length > 0);
        juce::Range<float> levels[2];
        reader->readMaxLevels (start, length, levels, 2);
        return { std::max (std::abs (levels[0].getStart()), levels[0].getEnd()),
                 std::max (std::abs (levels[1].getStart()), levels[1].getEnd()) };
    }
}

TEST_CASE ("Volume automation changes the rendered level over time; undo removes it", "[engine][automation]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 2.0, 0.5f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;

    const auto params = session.getAutomatableParameters (track);
    REQUIRE (params.size() == 2);
    CHECK (params[0].id == "volume");
    CHECK (params[1].id == "pan");

    const auto full = session.measureOutputPeak (1.2, 1.8);
    REQUIRE (full > 0.4f);

    // Full level for the first second, then silent (-60 dB) from 1.1 s on.
    const Points curve { { 0.0, 0.0f }, { 1.0, 0.0f }, { 1.1, -60.0f } };
    REQUIRE (automate (bus, session, track, 0, "volume", curve).wasOk());
    CHECK (session.getAutomation (track, 0, "volume") == curve);
    CHECK (session.measureOutputPeak (0.2, 0.8) == Approx (full).margin (0.02f));
    CHECK (session.measureOutputPeak (1.2, 1.8) < 0.002f);

    REQUIRE (bus.undo().wasOk());
    CHECK (session.getAutomation (track, 0, "volume").empty());
    CHECK (session.measureOutputPeak (1.2, 1.8) == Approx (full).margin (0.02f));
    REQUIRE (bus.redo().wasOk());
    CHECK (session.getAutomation (track, 0, "volume") == curve);

    // Refused: out of order, negative time, out of range, unknown parameter.
    CHECK (automate (bus, session, track, 0, "volume", { { 1.0, 0.0f }, { 0.5, 0.0f } }).failed());
    CHECK (automate (bus, session, track, 0, "volume", { { -1.0, 0.0f } }).failed());
    CHECK (automate (bus, session, track, 0, "volume", { { 0.0, 10.0f } }).failed());
    CHECK (automate (bus, session, track, 0, "nothing", { { 0.0, 0.0f } }).failed());
    CHECK (automate (bus, session, 999, 0, "volume", { { 0.0, 0.0f } }).failed());
    CHECK (session.getAutomation (track, 0, "volume") == curve);

    // At most 4096 points: exactly that many is fine, one more is refused and changes nothing.
    Points many;
    for (int i = 0; i < engine::EditSession::maxAutomationPoints; ++i)
        many.push_back ({ i * 0.0004, i % 2 == 0 ? 0.0f : -1.0f });
    REQUIRE (automate (bus, session, track, 0, "volume", many).wasOk());
    CHECK ((int) session.getAutomation (track, 0, "volume").size() == engine::EditSession::maxAutomationPoints);
    auto tooMany = many;
    tooMany.push_back ({ 2.0, 0.0f });
    CHECK (automate (bus, session, track, 0, "volume", tooMany).failed());
    CHECK ((int) session.getAutomation (track, 0, "volume").size() == engine::EditSession::maxAutomationPoints);
    REQUIRE (bus.undo().wasOk());
    CHECK (session.getAutomation (track, 0, "volume") == curve);

    // Clearing the curve: the fader level again.
    REQUIRE (automate (bus, session, track, 0, "volume", {}).wasOk());
    CHECK (session.measureOutputPeak (1.2, 1.8) == Approx (full).margin (0.02f));
}

TEST_CASE ("Pan and effect parameters follow their automation", "[engine][automation]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 2.0, 0.5f);
    engine::EditSession session (getHost());
    commands::CommandBus bus;
    REQUIRE (bus.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;

    // Pan: hard left for the first second, hard right from 1.1 s: heard in each channel.
    const auto out = temp.folder.getChildFile ("pan.wav");
    REQUIRE (automate (bus, session, track, 0, "pan", { { 0.0, -1.0f }, { 1.0, -1.0f }, { 1.1, 1.0f } }).wasOk());
    const auto [leftEarly, rightEarly] = channelPeaks (session, out, 0.2, 0.8);
    const auto [leftLate, rightLate] = channelPeaks (session, out, 1.2, 1.8);
    CHECK (leftEarly > 0.3f);
    CHECK (rightEarly < 0.01f);
    CHECK (leftLate < 0.01f);
    CHECK (rightLate > 0.3f);
    REQUIRE (bus.undo().wasOk());
    const auto [leftFlat, rightFlat] = channelPeaks (session, out, 1.2, 1.8);
    CHECK (leftFlat > 0.2f);
    CHECK (rightFlat > 0.2f);

    // Reverb as a gate: dry level automated from 1 (sound) to 0 (silence).
    auto add = std::make_unique<engine::AddEffectCommand> (session, track, engine::EffectKind::reverb);
    auto* addRaw = add.get();
    REQUIRE (bus.execute (std::move (add)).wasOk());
    const auto reverb = addRaw->getEffectId();
    REQUIRE (bus.execute (std::make_unique<engine::SetEffectParameterCommand> (session, track, reverb, "wet level", 0.0f)).wasOk());

    bool listed = false;
    for (const auto& p : session.getAutomatableParameters (track))
        listed = listed || (p.effectId == reverb && p.id == "dry level");
    CHECK (listed);

    REQUIRE (automate (bus, session, track, reverb, "dry level", { { 0.0, 1.0f }, { 1.0, 1.0f }, { 1.05, 0.0f } }).wasOk());
    CHECK (session.measureOutputPeak (0.2, 0.8) > 0.1f);
    CHECK (session.measureOutputPeak (1.2, 1.8) < 0.002f);

    // Removing the effect and undoing brings its automation back.
    REQUIRE (bus.execute (std::make_unique<engine::RemoveEffectCommand> (session, track, reverb)).wasOk());
    CHECK (session.getAutomation (track, reverb, "dry level").empty());
    REQUIRE (bus.undo().wasOk());
    CHECK (session.getAutomation (track, reverb, "dry level").size() == 3);
    CHECK (session.measureOutputPeak (1.2, 1.8) < 0.002f);

    // The delay length is not a parameter that can be automated.
    auto addDelay = std::make_unique<engine::AddEffectCommand> (session, track, engine::EffectKind::delay);
    auto* delayRaw = addDelay.get();
    REQUIRE (bus.execute (std::move (addDelay)).wasOk());
    CHECK (automate (bus, session, track, delayRaw->getEffectId(), "length", { { 0.0, 300.0f } }).failed());
    for (const auto& p : session.getAutomatableParameters (track))
        CHECK_FALSE ((p.effectId == delayRaw->getEffectId() && p.id == "length"));
}

TEST_CASE ("Automation is saved with the project and comes back with a deleted track", "[engine][automation][project]")
{
    TempFolder temp;
    const auto wav = writeSineWav (temp.folder.getChildFile ("tone.wav"), 1.0, 0.5f);
    const auto folder = temp.folder.getChildFile ("Auto.aurora");
    engine::EditSession session (getHost());
    project::ProjectDocument document;
    document.setContent (&session);
    REQUIRE (document.execute (std::make_unique<engine::ImportAudioClipCommand> (session, wav)).wasOk());
    const auto track = session.getAudioTracks()[0].trackId;

    const Points volume { { 0.0, -6.0f }, { 0.5, -20.0f } };
    const Points pan { { 0.25, -1.0f }, { 0.75, 1.0f } };
    REQUIRE (document.execute (std::make_unique<engine::SetAutomationCommand> (session, track, 0, "volume", volume)).wasOk());
    REQUIRE (document.execute (std::make_unique<engine::SetAutomationCommand> (session, track, 0, "pan", pan)).wasOk());

    // What the curves sound like: early (loud, left) and late (quiet, right).
    const auto out = temp.folder.getChildFile ("auto.wav");
    const auto early = channelPeaks (session, out, 0.02, 0.2);
    const auto late = channelPeaks (session, out, 0.8, 0.95);
    CHECK (early.first > early.second);
    CHECK (late.second > late.first);
    CHECK (std::max (late.first, late.second) < std::max (early.first, early.second) * 0.5f);
    auto soundsTheSame = [&]
    {
        const auto e = channelPeaks (session, out, 0.02, 0.2);
        const auto l = channelPeaks (session, out, 0.8, 0.95);
        CHECK (e.first == Approx (early.first).margin (0.01f));
        CHECK (e.second == Approx (early.second).margin (0.01f));
        CHECK (l.first == Approx (late.first).margin (0.01f));
        CHECK (l.second == Approx (late.second).margin (0.01f));
    };
    REQUIRE (document.saveAs (tests::toPath (folder)).wasOk());

    document.createNew();
    REQUIRE (document.open (tests::toPath (folder)).wasOk());
    const auto reopened = session.getAudioTracks().at (0).trackId;
    const auto v = session.getAutomation (reopened, 0, "volume");
    REQUIRE (v.size() == 2);
    CHECK (v[0].value == Approx (-6.0f).margin (0.01f));
    CHECK (v[1].value == Approx (-20.0f).margin (0.01f));
    CHECK (session.getAutomation (reopened, 0, "pan") == pan);
    soundsTheSame();   // the reopened curves are in effect right away

    REQUIRE (document.execute (std::make_unique<engine::DeleteTrackCommand> (session, reopened)).wasOk());
    REQUIRE (document.getCommandBus().undo().wasOk());
    CHECK (session.getAutomation (reopened, 0, "pan") == pan);
    soundsTheSame();   // and so are the ones that came back with the track
    document.setContent (nullptr);
}
