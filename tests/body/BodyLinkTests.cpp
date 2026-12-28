// SPDX-License-Identifier: AGPL-3.0-only
#include <catch2/catch_test_macros.hpp>
#include "aurora/body/BodyLink.h"
#include "aurora/body/LatencyMeasurement.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <thread>
#include <vector>
using namespace aurora::body;
TEST_CASE("latency probe measures a simulated loop and reports no result without one")
{
    LatencyMeasurement probe;
    probe.arm();
    for (int sample = 0; sample < 480; ++sample)
        probe.process (sample == 96 ? 0.5f : 0.0f);
    REQUIRE (probe.completed());
    CHECK (probe.roundTripSamples() == 96);
    CHECK (static_cast<double> (probe.roundTripSamples()) * 1000.0 / 48000.0 == 2.0);

    probe.arm();
    for (int sample = 0; sample < 480; ++sample)
        probe.process (0.0f);
    CHECK_FALSE (probe.completed());
}
TEST_CASE("body frame round trips and rejects malformed data")
{
    Frame source {{Type::heartbeat,0,1234},{std::byte{1},std::byte{2}}}, decoded;
    const auto bytes=encode(source); REQUIRE(decode(bytes,decoded));
    CHECK(decoded.header.timestamp==1234); CHECK(decoded.payload==source.payload);
    auto bad=bytes; bad[0]=std::byte{0}; CHECK_FALSE(decode(bad,decoded));
    bad=bytes; bad[8]=std::byte{0xff}; CHECK_FALSE(decode(bad,decoded));
    CHECK_FALSE(decode(std::span<const std::byte>(bytes.data(),5),decoded));
}
TEST_CASE("body fifo reports empty and full")
{
    SpscFifo<int,3> q; int n=0; CHECK_FALSE(q.pop(n)); CHECK(q.push(1)); CHECK(q.push(2));
    CHECK_FALSE(q.push(3)); CHECK(q.droppedCount()==1); REQUIRE(q.pop(n)); CHECK(n==1);
}
TEST_CASE("every BodyLink payload round trips and rejects malformed bytes")
{
    auto roundTrip = [] (const auto& source) { using T = std::decay_t<decltype(source)>; T decoded{}; const auto bytes=encodePayload(source); REQUIRE_FALSE(bytes.empty()); REQUIRE(decodePayload(bytes,decoded)); };
    roundTrip(Hello{protocolVersion,protocolVersion,"local-token"}); roundTrip(Microphone{48000,{0.0f,0.5f,-0.25f}});
    roundTrip(Transport{12.5,123.0,true}); roundTrip(ScheduledNote{2,64,90,13.0,0.5});
    roundTrip(Voice{44100,{0.1f,-0.1f}}); roundTrip(State{AiState::thinking});
    roundTrip(UserSpeaking{true}); roundTrip(Heartbeat{42}); roundTrip(VersionReply{});
    CancelFuture cancel; CHECK(decodePayload(encodePayload(cancel),cancel));
    State state; CHECK_FALSE(decodePayload(std::array{std::byte{9}},state));
    Transport transport; CHECK_FALSE(decodePayload(std::array{std::byte{0}},transport));
}
TEST_CASE("audio bridge copies microphone blocks and publishes RMS")
{
    const auto bridgeStorage = std::make_unique<AudioBridge>();
    auto& bridge = *bridgeStorage;
    const std::array<float,4> input {1.0f,-1.0f,1.0f,-1.0f};
    REQUIRE(bridge.pushMicrophone(input.data(),input.size()));
    CHECK(std::abs(bridge.inputRms()-1.0f)<1.0e-6f);
    AudioBridge::AudioBlock block; REQUIRE(bridge.popMicrophone(block));
    CHECK(block.count==4); CHECK(block.samples[2]==1.0f);
}

namespace
{
// AudioBridge holds half a megabyte of buffers and a Windows stack only one,
// so the tests keep bridges on the heap, as the app does.
constexpr double rate = 48000.0;

bool isSilent (const std::vector<float>& v) { return std::all_of (v.begin(), v.end(), [] (float x) { return std::abs (x) < 1.0e-7f; }); }
std::size_t firstSound (const std::vector<float>& v)
{
    return static_cast<std::size_t> (std::find_if (v.begin(), v.end(), [] (float x) { return std::abs (x) > 1.0e-5f; }) - v.begin());
}
/** The largest step between neighbouring samples: a click shows as a big one. */
float largestStep (const std::vector<float>& v)
{
    float result = 0.0f;
    for (std::size_t i = 1; i < v.size(); ++i)
        result = std::max (result, std::abs (v[i] - v[i - 1]));
    return result;
}

/** Renders like the app does: small blocks on the audio thread, the playhead
    published only every 33 ms by the message thread. */
std::vector<float> renderLikeTheApp (AudioBridge& bridge, BeatClock& clock, double seconds, double startBeat, double bpm = 120.0,
                                     double publishError = 0.0)
{
    constexpr std::size_t block = 256, publishEvery = 1584;
    std::vector<float> all;
    std::array<float, block> out {};
    std::size_t nextPublish = 0;
    int publishes = 0;
    while (static_cast<double> (all.size()) < seconds * rate)
    {
        if (all.size() >= nextPublish)
        {
            const auto error = (publishes++ % 2 == 0 ? 1.0 : -1.0) * publishError;
            clock.publish (startBeat + static_cast<double> (all.size()) / rate * bpm / 60.0 + error, bpm, true);
            nextPublish += publishEvery;
        }
        out.fill (99.0f);   // JUCE's scratch buffer holds old data: it must be replaced
        const auto position = clock.advance (block, rate);
        bridge.renderPreview (out.data(), block, rate, position.beat, position.bpm, position.playing);
        all.insert (all.end(), out.begin(), out.end());
    }
    return all;
}
}

TEST_CASE ("a scheduled note sounds on its beat although the playhead is published rarely")
{
    const auto bridgeStorage = std::make_unique<AudioBridge>();
    auto& bridge = *bridgeStorage;
    BeatClock clock;
    bridge.schedule ({ 0, 69, 100, 2.0, 0.5 });   // beat 2 at 120 bpm = 1 s
    const auto audio = renderLikeTheApp (bridge, clock, 1.6, 0.0);
    const auto start = firstSound (audio);
    CHECK (start >= 48000);
    CHECK (start < 48000 + 48);                    // within 1 ms
    CHECK (std::abs (audio.back()) < 1.0e-7f);     // and it ended
    CHECK (*std::max_element (audio.begin(), audio.end()) < 0.2f);
}

TEST_CASE ("an unsteady published playhead neither cancels nor repeats notes")
{
    const auto bridgeStorage = std::make_unique<AudioBridge>();
    auto& bridge = *bridgeStorage;
    BeatClock clock;
    bridge.schedule ({ 0, 69, 100, 2.0, 0.25 });
    const auto audio = renderLikeTheApp (bridge, clock, 1.6, 0.0, 120.0, 0.03);   // 15 ms early, 15 ms late, ...
    const auto start = firstSound (audio);
    REQUIRE (start < audio.size());
    CHECK (std::abs (static_cast<double> (start) - 48000.0) < 0.02 * rate);
}

TEST_CASE ("the beat clock counts between positions, follows drift and takes jumps at once")
{
    BeatClock clock;
    CHECK_FALSE (clock.advance (480, rate).playing);
    clock.publish (4.0, 120.0, true);
    CHECK (clock.advance (480, rate).beat == 4.0);
    CHECK (std::abs (clock.advance (480, rate).beat - 4.02) < 1.0e-9);

    clock.publish (4.05, 120.0, true);   // 5 ms ahead: approached, not jumped to
    const auto next = clock.advance (480, rate).beat;
    CHECK (std::abs (next - 4.04) < 1.0e-9);

    clock.publish (20.0, 120.0, true);
    CHECK (clock.advance (480, rate).beat == 20.0);
    clock.publish (20.0, 120.0, false);
    CHECK_FALSE (clock.advance (480, rate).playing);
    CHECK (clock.advance (480, rate).beat == 20.0);

    clock.publish (std::nan (""), 120.0, true);   // refused
    CHECK_FALSE (clock.advance (480, rate).playing);
}

TEST_CASE ("a jump, a new tempo and a stop drop what was scheduled and end sounding notes without a click")
{
    for (const int kind : { 0, 1, 2 })
    {
        const auto bridgeStorage = std::make_unique<AudioBridge>();
        auto& bridge = *bridgeStorage;
        std::vector<float> audio (4800), after (4800);
        bridge.schedule ({ 0, 60, 127, 0.0, 8.0 });
        bridge.schedule ({ 0, 72, 127, 4.0, 1.0 });
        bridge.renderPreview (audio.data(), audio.size(), rate, 0.0, 120.0, true);
        REQUIRE_FALSE (isSilent (audio));

        const auto beat = kind == 0 ? 3.9 : 0.2, bpm = kind == 1 ? 90.0 : 120.0;
        bridge.renderPreview (after.data(), after.size(), rate, beat, bpm, kind != 2);
        const auto step = std::max (largestStep (after), std::abs (after.front() - audio.back()));
        CHECK (step < 0.02f);
        const std::vector<float> tail (after.begin() + 480, after.end());   // 10 ms later
        CHECK (isSilent (tail));
    }
}

TEST_CASE ("notes can be scheduled while stopped, out of order, and as a chord")
{
    const auto bridgeStorage = std::make_unique<AudioBridge>();
    auto& bridge = *bridgeStorage;
    std::vector<float> out (512);
    bridge.schedule ({ 0, 60, 100, 0.02, 0.2 });
    bridge.schedule ({ 0, 72, 100, 0.01, 0.2 });
    bridge.renderPreview (out.data(), out.size(), rate, 0.0, 120.0, false);
    CHECK (isSilent (out));
    bridge.renderPreview (out.data(), out.size(), rate, 0.0, 120.0, true);
    CHECK (firstSound (out) >= 240);
    CHECK (firstSound (out) < 250);
    CHECK (bridge.outputRms() > 0.0f);

    const auto oneStorage = std::make_unique<AudioBridge>();
    auto& one = *oneStorage;
    const auto threeStorage = std::make_unique<AudioBridge>();
    auto& three = *threeStorage;
    std::vector<float> a (4800), b (4800);
    one.schedule ({ 0, 60, 100, 0.0, 1.0 });
    for (const std::uint8_t pitch : { 60, 64, 67 })
        three.schedule ({ 0, pitch, 100, 0.0, 1.0 });
    one.renderPreview (a.data(), a.size(), rate, 0.0, 120.0, true);
    three.renderPreview (b.data(), b.size(), rate, 0.0, 120.0, true);
    CHECK (three.outputRms() > 1.5f * one.outputRms());
}

TEST_CASE ("cancelling keeps the notes sent right after it")
{
    NoteScheduler scheduler;
    ScheduledNote out;
    REQUIRE (scheduler.schedule ({ 0, 60, 90, 1.0, 1.0 }));
    scheduler.cancelFuture();
    REQUIRE (scheduler.schedule ({ 0, 72, 90, 1.0, 1.0 }));
    scheduler.collect();
    REQUIRE (scheduler.popDue (1.0, out));
    CHECK (out.pitch == 72);
    CHECK_FALSE (scheduler.popDue (100.0, out));

    // A full queue still cancels everything.
    for (int i = 0; i < 400; ++i)
        (void) scheduler.schedule ({ 0, 60, 90, 1.0, 1.0 });
    CHECK (scheduler.droppedCount() > 0);
    scheduler.cancelFuture();
    scheduler.collect();
    CHECK_FALSE (scheduler.popDue (100.0, out));
}

TEST_CASE ("losing the brain fades its notes out and forgets the rest")
{
    const auto bridgeStorage = std::make_unique<AudioBridge>();
    auto& bridge = *bridgeStorage;
    std::vector<float> out (4800);
    bridge.schedule ({ 0, 60, 127, 0.0, 100.0 });
    bridge.schedule ({ 0, 67, 127, 0.3, 100.0 });
    bridge.renderPreview (out.data(), out.size(), rate, 0.0, 120.0, true);
    std::thread connection ([&] { bridge.disconnected(); });
    connection.join();
    const auto last = out.back();
    bridge.renderPreview (out.data(), out.size(), rate, 0.2, 120.0, true);
    CHECK (std::max (largestStep (out), std::abs (out.front() - last)) < 0.02f);
    CHECK_FALSE (isSilent (out));   // fading, not cut
    for (int i = 0; i < 4; ++i)
        bridge.renderPreview (out.data(), out.size(), rate, 0.4 + 0.2 * i, 120.0, true);
    CHECK (isSilent (out));
}

TEST_CASE ("a preview without a usable position is silence, not old data")
{
    const auto bridgeStorage = std::make_unique<AudioBridge>();
    auto& bridge = *bridgeStorage;
    std::vector<float> out (64, 5.0f);
    bridge.renderPreview (out.data(), out.size(), 0.0, 0.0, 120.0, true);
    CHECK (isSilent (out));
}

TEST_CASE ("a late or repeated note is not played")
{
    const auto bridgeStorage = std::make_unique<AudioBridge>();
    auto& bridge = *bridgeStorage;
    BeatClock clock;
    (void) renderLikeTheApp (bridge, clock, 1.0, 0.0);
    bridge.schedule ({ 0, 69, 100, 1.9, 0.5 });   // 50 ms ago
    CHECK (isSilent (renderLikeTheApp (bridge, clock, 0.5, 2.0)));
    CHECK (bridge.scheduledDroppedCount() == 1);

    const auto onceStorage = std::make_unique<AudioBridge>();
    auto& once = *onceStorage;
    const auto twiceStorage = std::make_unique<AudioBridge>();
    auto& twice = *twiceStorage;
    BeatClock a, b;
    once.schedule ({ 0, 69, 100, 1.0, 0.5 });
    twice.schedule ({ 0, 69, 100, 1.0, 0.5 });
    twice.schedule ({ 0, 69, 100, 1.0, 0.5 });
    CHECK (renderLikeTheApp (once, a, 1.0, 0.0) == renderLikeTheApp (twice, b, 1.0, 0.0));
    CHECK (twice.scheduledDroppedCount() == 1);
}
