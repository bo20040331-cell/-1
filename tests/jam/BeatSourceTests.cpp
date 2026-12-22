// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/BeatSource.h"
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
using namespace aurora::jam;
namespace
{
std::vector<float> strums (double rate, double period, int beats)   // starts at 0.5 s
{
    std::vector<float> x (size_t ((0.5 + beats * period + 1) * rate));
    for (int b = 0; b < beats; ++b)
        for (size_t i = 0, at = size_t ((0.5 + b * period) * rate); i < size_t (0.3 * rate) && at + i < x.size(); ++i)
            for (double f : { 110.0, 164.8, 220.0, 329.6 })
                x[at + i] += float (0.15 * std::sin (2 * 3.14159265358979323846 * f * double (i) / rate) * std::exp (-double (i) / rate / 0.12));
    return x;
}
std::vector<Beat> run (BeatSource& s, const std::vector<float>& x, int block)
{
    std::vector<Beat> all;
    for (size_t i = 0; i < x.size(); i += size_t (block))
        for (auto& b : s.process (x.data() + i, int (std::min (size_t (block), x.size() - i)))) all.push_back (b);
    return all;
}
}
TEST_CASE ("Fake beat source counts on from four strums")
{
    FakeBeatSource s (48000); const auto b = run (s, strums (48000, 0.5, 24), 480);
    REQUIRE (s.tapsHeard() == 4); REQUIRE (b.size() > 15);
    CHECK (std::abs (b[0].time - 2.5) < 0.03); CHECK (b[0].downbeat); CHECK (! b[1].downbeat); CHECK (b[4].downbeat);
}
TEST_CASE ("Taps and reset")
{
    FakeBeatSource s (48000);
    for (double t : { 0.0, 0.5, 1.0, 1.5 }) CHECK (s.tap (t));
    CHECK (! s.tap (2.0)); s.reset(); CHECK (s.tapsHeard() == 0);
}
