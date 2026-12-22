// SPDX-License-Identifier: AGPL-3.0-only
#include <catch2/catch_test_macros.hpp>
#include "aurora/body/BodyLink.h"
#include "aurora/body/LatencyMeasurement.h"
#include <thread>
using namespace aurora::body;
TEST_CASE("latency probe measures a simulated loop and reports no result without one")
{
    LatencyMeasurement probe;
    probe.arm();
    for (int sample = 0; sample < 480; ++sample)
        probe.process (sample == 96 ? 0.5f : 0.0f);
    REQUIRE (probe.completed());
    CHECK (probe.roundTripSamples() == 96);
    CHECK (static_cast<double> (probe.roundTripSamples()) * 1000.0 / 48000.0 == Catch::Approx (2.0));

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
    roundTrip(Hello{1,1,"local-token"}); roundTrip(Microphone{48000,{0.0f,0.5f,-0.25f}});
    roundTrip(Transport{12.5,123.0,true}); roundTrip(ScheduledNote{2,64,90,13.0,0.5});
    roundTrip(Voice{44100,{0.1f,-0.1f}}); roundTrip(State{AiState::thinking});
    roundTrip(UserSpeaking{true}); roundTrip(Heartbeat{42}); roundTrip(VersionReply{1});
    CancelFuture cancel; CHECK(decodePayload(encodePayload(cancel),cancel));
    State state; CHECK_FALSE(decodePayload(std::array{std::byte{9}},state));
    Transport transport; CHECK_FALSE(decodePayload(std::array{std::byte{0}},transport));
}
TEST_CASE("body scheduler drops stale notes on disconnect or transport change")
{
    NoteScheduler s; ScheduledNote n {0,60,90,2,1}, out;
    REQUIRE(s.schedule(n)); CHECK_FALSE(s.popDue(1,out)); REQUIRE(s.popDue(2,out)); CHECK(out.pitch==60);
    REQUIRE(s.schedule(n)); s.transportChanged(); CHECK_FALSE(s.popDue(10,out));
    REQUIRE(s.schedule(n)); s.disconnected(); CHECK(s.voiceShouldFade()); CHECK_FALSE(s.popDue(10,out));
}
TEST_CASE("audio bridge copies microphone blocks and publishes RMS")
{
    AudioBridge bridge; const std::array<float,4> input {1.0f,-1.0f,1.0f,-1.0f};
    REQUIRE(bridge.pushMicrophone(input.data(),input.size()));
    CHECK(std::abs(bridge.inputRms()-1.0f)<1.0e-6f);
    AudioBridge::AudioBlock block; REQUIRE(bridge.popMicrophone(block));
    CHECK(block.count==4); CHECK(block.samples[2]==1.0f);
}
TEST_CASE("preview renders notes at beat sample and cancels on tempo change and disconnect")
{
    AudioBridge bridge; constexpr double rate=48000.0; std::array<float,256> out {};
    bridge.schedule(ScheduledNote{0,69,100,0.01,0.2});
    bridge.renderPreview(out.data(),256,rate,0.0,120.0,true);
    auto first=std::find_if(out.begin(),out.end(),[](float x){return std::abs(x)>0.001f;});
    REQUIRE(first!=out.end()); CHECK(std::distance(out.begin(),first)>=239 && std::distance(out.begin(),first)<=241);
    bridge.schedule(ScheduledNote{0,60,100,10.0,1.0}); bridge.transportChanged();
    out.fill(0); bridge.renderPreview(out.data(),256,rate,10.0,120.0,true);
    CHECK(std::all_of(out.begin(),out.end(),[](float x){return x==0.0f;}));
    bridge.schedule(ScheduledNote{0,60,100,0.0,2.0}); bridge.renderPreview(out.data(),256,rate,0,120,true);
    bridge.disconnected(); out.fill(0); bridge.renderPreview(out.data(),256,rate,0,120,true);
    CHECK(std::any_of(out.begin(),out.end(),[](float x){return std::abs(x)>0.0f;}));
    for(int i=0;i<10;++i) bridge.renderPreview(out.data(),256,rate,0,120,true);
    CHECK(std::all_of(out.begin(),out.end(),[](float x){return x==0.0f;}));
}
TEST_CASE("preview plays notes queued while stopped and accepts out of order events")
{
    AudioBridge bridge; constexpr double rate = 48000.0; std::array<float, 512> out {};
    bridge.schedule(ScheduledNote{0, 60, 100, .02, .2});
    bridge.schedule(ScheduledNote{0, 72, 100, .01, .2});
    bridge.renderPreview(out.data(), 512, rate, 0.0, 120.0, false);
    out.fill(0.0f);
    bridge.renderPreview(out.data(), 512, rate, 0.0, 120.0, true);
    CHECK(std::any_of(out.begin() + 239, out.end(), [](float x) { return std::abs(x) > .001f; }));
    CHECK(bridge.outputRms() > 0.0f);
}
TEST_CASE("preview plays a chord with independent voices")
{
    AudioBridge bridge; constexpr double rate = 48000.0; std::array<float, 512> out {};
    bridge.schedule(ScheduledNote{0, 60, 100, 0, .2});
    bridge.schedule(ScheduledNote{0, 64, 100, 0, .2});
    bridge.schedule(ScheduledNote{0, 67, 100, 0, .2});
    bridge.renderPreview(out.data(), out.size(), rate, 0, 120, true);
    CHECK(std::count_if(out.begin(), out.end(), [](float x) { return std::abs(x) > .001f; }) > 100);
}
TEST_CASE("disconnect from another thread requests audio-thread cleanup and full queues count drops")
{
    NoteScheduler scheduler;
    std::thread socketThread([&] { scheduler.disconnected(); });
    socketThread.join();
    CHECK(scheduler.voiceShouldFade());
    ScheduledNote output;
    CHECK_FALSE(scheduler.popDue(100.0, output));

    AudioBridge bridge;
    for (int i = 0; i < 300; ++i)
        bridge.schedule(ScheduledNote{0, 60, 90, 1000.0 + i, 1.0});
    std::array<float, 64> audio {};
    bridge.renderPreview(audio.data(), audio.size(), 48000.0, 0.0, 120.0, true);
    CHECK(bridge.scheduledDroppedCount() > 0);
}
