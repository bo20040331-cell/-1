// SPDX-License-Identifier: AGPL-3.0-only
#include <catch2/catch_test_macros.hpp>
#include "aurora/body/BodyLink.h"
using namespace aurora::body;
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
