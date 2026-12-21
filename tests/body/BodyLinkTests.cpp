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
TEST_CASE("body scheduler drops stale notes on disconnect or transport change")
{
    NoteScheduler s; ScheduledNote n {0,60,90,2,1}, out;
    REQUIRE(s.schedule(n)); CHECK_FALSE(s.popDue(1,out)); REQUIRE(s.popDue(2,out)); CHECK(out.pitch==60);
    REQUIRE(s.schedule(n)); s.transportChanged(); CHECK_FALSE(s.popDue(10,out));
    REQUIRE(s.schedule(n)); s.disconnected(); CHECK(s.voiceShouldFade()); CHECK_FALSE(s.popDue(10,out));
}
