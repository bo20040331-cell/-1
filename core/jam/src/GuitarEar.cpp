// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/GuitarEar.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace aurora::jam
{
namespace
{
    constexpr float quietest = 0.0015f;         // -56 dBFS: below this it is the cable
    constexpr float clearEnough = 0.90f;
    constexpr float pi = std::numbers::pi_v<float>;
}

void GuitarEar::prepare (double sampleRate) noexcept
{
    rate = std::isfinite (sampleRate) && sampleRate >= 8000.0 ? sampleRate : 48000.0;
    every = std::max (1, (int) std::lround (rate / 16000.0));
    slowRate = (float) (rate / every);
    reset();
}

void GuitarEar::reset() noexcept
{
    // Two low passes, so that leaving samples out folds nothing back; one high pass against rumble and hum.
    const auto r = (float) rate;
    const auto make = [r] (float hz, float q, bool high)
    {
        const auto w = 2.0f * pi * std::min (hz / r, 0.45f), c = std::cos (w), alpha = std::sin (w) / (2.0f * q), a0 = 1.0f + alpha;
        Filter f;
        f.b1 = (high ? -(1.0f + c) : 1.0f - c) / a0;
        f.b0 = f.b2 = (high ? 1.0f + c : 1.0f - c) * 0.5f / a0;
        f.a1 = -2.0f * c / a0;
        f.a2 = (1.0f - alpha) / a0;
        return f;
    };
    filters = { make (2200.0f, 0.541f, false), make (2200.0f, 1.307f, false), make (70.0f, 0.707f, true) };
    crispFilters = { make (4000.0f, 0.541f, true), make (4000.0f, 1.307f, true) };
    ownFilters = filters;
    ownRing.fill (0.0f);
    ownAt = 0;
    ownSkipped = 0;
    own = false;
    crispSum = 0.0f;
    crisps.fill (0.0f);
    ring.fill (0.0f);
    levels.fill (0.0f);
    at = sinceLook = 0;
    skipped = agreed = age = 0;
    loudest = peak = 0.0f;
    note = candidate = -1;
    sincePick = 1000;
    pickTold = true;
    strokeWaits = false;
    strokeHops = 0;
    sinceStroke = 1000;
}

bool GuitarEar::isLoud() const noexcept
{
    return levels[0] > std::max (2.0f * quietest, 0.03f * loudest);
}

bool GuitarEar::take (float x) noexcept
{
    if (! std::isfinite (x))
        x = 0.0f;
    x = std::clamp (x, -4.0f, 4.0f);
    const auto crisp = crispFilters[1].next (crispFilters[0].next (x));
    crispSum += crisp * crisp;
    for (auto& f : filters)
        x = f.next (x);
    if (++skipped < every)
        return false;
    skipped = 0;
    ring[at] = x;
    at = at + 1 == size ? 0 : at + 1;
    if (++sinceLook < hop)
        return false;
    sinceLook = 0;
    return true;
}

void GuitarEar::hearOwn (const float* mono, std::size_t count) noexcept
{
    for (std::size_t i = 0; i < count; ++i)
    {
        auto x = std::isfinite (mono[i]) ? std::clamp (mono[i], -4.0f, 4.0f) : 0.0f;
        for (auto& f : ownFilters)
            x = f.next (x);
        if (++ownSkipped < every)
            continue;
        ownSkipped = 0;
        ownRing[ownAt] = x;
        ownAt = (ownAt + 1) % ownSize;
    }
}

/** Is what comes in the same as what went out a little earlier? Every second sample will do. */
bool GuitarEar::isOwn() const noexcept
{
    constexpr std::size_t length = 352, lags = 1600;
    std::array<float, length> in {};
    std::array<float, length + lags> out {};
    auto loudIn = 0.0f, loudOut = 0.0f;
    for (std::size_t i = 0; i < length; ++i)        // newest last
    {
        in[length - 1 - i] = ring[(at + 2 * size - 1 - 2 * i) % size];
        loudIn += in[length - 1 - i] * in[length - 1 - i];
    }
    for (std::size_t i = 0; i < out.size(); ++i)
        out[out.size() - 1 - i] = ownRing[(ownAt + ownSize - 1 - 2 * i) % ownSize];
    for (std::size_t i = 0; i < length; ++i)
        loudOut += out[i] * out[i];
    for (std::size_t lag = 0; lag < lags; ++lag)
    {
        auto sum = 0.0f;
        for (std::size_t i = 0; i < length; ++i)
            sum += in[i] * out[lag + i];
        if (loudOut > 1.0e-5f && sum * sum > 0.5f * loudIn * loudOut)
            return true;                            // a speaker may turn it upside down
        loudOut = std::max (0.0f, loudOut + out[lag + length] * out[lag + length] - out[lag] * out[lag]);
    }
    return false;
}

/** The normalised square difference of McLeod and Wyvill: the first lag at which
    the sound repeats nearly as well as at its best one. */
GuitarEar::Pitch GuitarEar::findPitch() noexcept
{
    std::copy (ring.begin() + (std::ptrdiff_t) at, ring.end(), line.begin());
    std::copy (ring.begin(), ring.begin() + (std::ptrdiff_t) at, line.begin() + (std::ptrdiff_t) (size - at));

    std::array<float, longestLag> same {};
    const auto shortest = (std::size_t) std::max (4.0f, slowRate / 1480.0f);
    const auto* const x = line.data();
    auto still = 0.0f, moved = 0.0f;
    for (std::size_t i = 0; i < window; ++i)
        still += x[i] * x[i];
    moved = still;
    auto best = 0.0f;
    bool left = false;                          // past the hill around no lag at all
    for (std::size_t lag = 1; lag < longestLag; ++lag)
    {
        moved += x[lag + window - 1] * x[lag + window - 1] - x[lag - 1] * x[lag - 1];
        auto sum = 0.0f;
        for (std::size_t i = 0; i < window; ++i)
            sum += x[i] * x[i + lag];
        const auto v = 2.0f * sum / (still + std::max (0.0f, moved) + 1.0e-9f);
        left = left || v < 0.0f;
        same[lag] = left ? v : 0.0f;
        if (lag >= shortest)
            best = std::max (best, same[lag]);
    }
    if (best < clearEnough)
        return {};
    for (auto lag = shortest; lag + 1 < longestLag; ++lag)
    {
        const auto a = same[lag - 1], b = same[lag], c = same[lag + 1];
        if (b < 0.93f * best || b < a || b < c)
            continue;
        const auto bend = a - 2.0f * b + c;
        const auto exact = (float) lag + (bend < -1.0e-9f ? std::clamp (0.5f * (a - c) / bend, -0.5f, 0.5f) : 0.0f);
        return { 69.0f + 12.0f * std::log2 (slowRate / exact / 440.0f), b };
    }
    return {};
}

GuitarEar::Heard GuitarEar::look() noexcept
{
    // How loud the newest two hops are.
    auto sum = 0.0f;
    for (std::size_t i = 1; i <= 2 * hop; ++i)
    {
        const auto v = ring[(at + size - i) % size];
        sum += v * v;
    }
    const auto level = std::sqrt (sum / (float) (2 * hop));
    const auto before = std::min ({ levels[1], levels[2], levels[3] });
    std::copy_backward (levels.begin(), levels.end() - 1, levels.end());
    levels[0] = level;

    // A pick is crisp, and the string under it is not any more: that tells the same note again.
    const auto crisp = std::sqrt (crispSum / (float) (hop * (std::size_t) every)), lately = std::max ({ crisps[0], crisps[1], crisps[2], crisps[3] });
    crispSum = 0.0f;
    std::copy_backward (crisps.begin(), crisps.end() - 1, crisps.end());
    crisps[0] = crisp;

    const auto hopSeconds = (float) hop / slowRate;
    loudest = std::max (level, loudest * std::exp (-hopSeconds / 20.0f));
    const auto floor = std::max (quietest, 0.02f * loudest);
    ++sincePick;
    ++age;
    const auto forAWhile = (int) (0.07f / hopSeconds);
    if (level > floor && (level > 1.5f * before || (crisp > 1.45f * lately && crisp > 0.01f * level)) && sincePick > forAWhile)
    {
        sincePick = 0;                          // a pick
        pickTold = false;
        agreed = 0;
        peak = level;
    }
    peak = std::max (peak, level);
    strokeHops = 0;
    // For the beat it has to be a clear one: the strings of a chord swell and fade against each other, too.
    ++sinceStroke;
    if (level > floor && (level > 2.5f * before || (crisp > 2.0f * lately && crisp > 0.012f * level)) && sinceStroke > forAWhile)
    {
        sinceStroke = 0;
        strokeWaits = true;
    }
    if (strokeWaits && sinceStroke >= 4)
    {
        strokeWaits = false;
        strokeHops = isOwn() ? 0 : sinceStroke;
    }

    if (level < std::max (floor, 0.2f * peak))
    {
        note = candidate = -1;
        return {};
    }
    const auto pitch = findPitch();
    const auto found = pitch.clarity > 0.0f ? (int) std::lround (pitch.midi) : -1;
    if (found < lowest || found > highest)
    {
        agreed = 0;
        candidate = -1;
    }
    else if (candidate >= 0 && std::abs (pitch.midi - (float) candidate) < 0.65f)
        ++agreed;                               // also a little beside it: a string that trembles or is bent
    else
    {
        candidate = found;
        agreed = 1;
    }

    bool picked = false;
    if (agreed >= 3 && candidate >= 0)
    {
        if (! pickTold)
        {
            // The sound before the pick is still in the window at first.
            if (candidate != note || sincePick >= (int) (0.035f / hopSeconds))
            {
                picked = pickTold = true;
                note = candidate;
                age = 0;
            }
        }
        else if (note >= 0 && candidate != note)
        {
            picked = true;                      // hammered, pulled or slid
            note = candidate;
            age = 0;
        }
    }
    if (picked)
    {
        own = isOwn();
        if (! own && ! strokeWaits && strokeHops == 0 && sinceStroke > forAWhile)
        {
            strokeHops = std::max (3, sincePick < 8 ? sincePick : 3);      // softly, but it is another note
            sinceStroke = strokeHops;
        }
    }
    if (own || note < 0 || agreed == 0 || (double) ((float) age * hopSeconds) > longestNote)
        return {};
    return { note, std::clamp (0.15f + 0.75f * level / (loudest + 1.0e-9f), 0.0f, 1.0f), picked };
}

//==============================================================================
void KeyEar::hear (int note, bool begins, double seconds) noexcept
{
    if (note < 0 || note > 127)
        return;
    lengths[(std::size_t) (note % 12)] += (float) std::clamp (seconds, 0.0, 0.1);
    if (! begins)
        return;
    ++notes;
    for (auto& l : lengths)
        l *= 0.97f;                             // the last thirty notes or so
    think();
}

void KeyEar::think() noexcept
{
    // Krumhansl and Kessler's ratings of how well each note fits a major and a minor key.
    static constexpr std::array<std::array<float, 12>, 2> fits { {
        { 6.35f, 2.23f, 3.48f, 2.33f, 4.38f, 4.09f, 2.52f, 5.19f, 2.39f, 3.66f, 2.29f, 2.88f },
        { 6.33f, 2.68f, 3.52f, 5.38f, 2.60f, 3.53f, 2.54f, 4.75f, 3.98f, 2.69f, 3.34f, 3.17f } } };
    const auto different = std::count_if (lengths.begin(), lengths.end(), [] (float l) { return l > 0.02f; });
    if (notes < 5 || different < 3)
        return;

    const auto fitOf = [this] (Key k)
    {
        const auto& p = fits[k.minor ? 1 : 0];
        float mx = 0.0f, my = 0.0f;
        for (std::size_t i = 0; i < 12; ++i) { mx += lengths[i] / 12.0f; my += p[i] / 12.0f; }
        float xy = 0.0f, xx = 0.0f, yy = 0.0f;
        for (std::size_t i = 0; i < 12; ++i)
        {
            const auto a = lengths[i] - mx, b = p[(i + 12 - (std::size_t) k.tonic) % 12] - my;
            xy += a * b;
            xx += a * a;
            yy += b * b;
        }
        return xx > 0.0f ? xy / std::sqrt (xx * yy) : 0.0f;
    };
    Key best;
    auto top = -2.0f;
    for (int t = 0; t < 12; ++t)
        for (const bool minor : { false, true })
            if (const auto f = fitOf ({ t, minor }); f > top)
            {
                top = f;
                best = { t, minor };
            }
    if (! key || (! (best == *key) && top > fitOf (*key) + 0.12f))
        key = best;
}
} // namespace aurora::jam
