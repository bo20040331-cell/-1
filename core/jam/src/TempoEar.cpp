// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/TempoEar.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace aurora::jam
{
void TempoEar::strike (double when) noexcept
{
    if (! std::isfinite (when) || (count > 0 && when - times[count - 1] < 0.05))
        return;                                         // one stroke over several strings
    if (count > 0 && when - times[count - 1] > pause)
        reset();
    if (count == 0)
        first = when;
    if (count == capacity)
    {
        std::copy (times.begin() + 1, times.end(), times.begin());
        --count;
    }
    times[count++] = when;
}

/** How well the strokes meet a beat, its halves and its quarters: 1 is every one of them. */
TempoEar::Fit TempoEar::fit (double bpm, bool swings, double memory) const noexcept
{
    using C = std::complex<double>;
    C one, two, fine;
    auto all = 0.0;
    const auto newest = times[count - 1];
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto t = times[i] - newest, weight = std::exp (t / memory), turn = 2.0 * std::numbers::pi * t * bpm / 60.0;
        const C z { std::cos (turn), std::sin (turn) };
        const auto zz = C (z.real() * z.real() - z.imag() * z.imag(), 2.0 * z.real() * z.imag());
        const auto next = swings ? C (zz.real() * z.real() - zz.imag() * z.imag(), zz.real() * z.imag() + zz.imag() * z.real())
                                 : C (zz.real() * zz.real() - zz.imag() * zz.imag(), 2.0 * zz.real() * zz.imag());
        one += weight * z;
        two += weight * zz;
        fine += weight * next;
        all += weight;
    }
    Fit f;
    f.beat = std::abs (one) / all;
    f.half = std::abs (two) / all;
    f.score = swings ? 0.45 * f.beat + 0.55 * std::abs (fine) / all : 0.3 * f.beat + 0.5 * f.half + 0.2 * std::abs (fine) / all;
    const auto radian = 60.0 / bpm / (2.0 * std::numbers::pi);
    f.beatAt = newest + std::arg (one) * radian;
    if (swings)
    {
        // Long and short: between the two lies their middle, a sixth before the beat. The thirds say where exactly.
        const auto third = newest + std::arg (fine) * radian / 3.0, apart = 20.0 / bpm;
        f.beatAt = third + std::round ((f.beatAt + apart / 3.0 - third) / apart) * apart;
    }
    f.halfAt = newest + std::arg (two) * radian * 0.5;
    return f;
}

TempoEar::Beat TempoEar::best (double from, double to, double near, double width, bool swings) const noexcept
{
    const auto value = [&] (double bpm)
    {
        const auto away = std::log2 (bpm / near) / width;
        return fit (bpm, swings).score * std::exp (-0.5 * away * away);
    };
    Beat b;
    auto top = -1.0;
    const auto look = [&] (double bpm)
    {
        if (const auto v = value (bpm); v > top)
        {
            top = v;
            b.bpm = bpm;
        }
    };
    for (auto bpm = from; bpm <= to; bpm *= 1.015)
        look (bpm);
    for (auto step = 1.0075; step > 1.0008; step = std::sqrt (step))
    {
        const auto middle = b.bpm;
        look (middle * step);
        look (middle / step);
    }
    return b;
}

std::optional<TempoEar::Beat> TempoEar::find (double near, bool swings, bool anyway) noexcept
{
    if (count < 5)
        return {};
    auto b = best (slowest, fastest, std::clamp (near, slowest, fastest), anyway ? 0.3 : 0.5, swings);
    const auto f = fit (b.bpm, swings);
    onBeat = 0.0;
    compared = 0;
    sure = f.score >= (count >= 8 ? 0.54 : 0.62);
    if (! sure && ! anyway)
        return {};
    // His first stroke is on a beat, unless most of the others say otherwise.
    const auto beat = 60.0 / b.bpm;
    b.at = swings || f.beat > 0.7 ? f.beatAt : f.halfAt + std::round ((first - f.halfAt) / (0.5 * beat)) * 0.5 * beat;
    return b;
}

TempoEar::Beat TempoEar::lead (Beat now, bool swings) noexcept
{
    if (count < 4 || ! (now.bpm > 0.0))
        return now;
    const auto stays = fit (now.bpm, swings);
    bool jumps = false;
    auto to = now;
    if (count >= 5)
    {
        const auto b = best (std::max (slowest, now.bpm * 0.72), std::min (fastest, now.bpm * 1.4), now.bpm, 1.0, swings);
        const auto f = b.bpm > 0.0 ? fit (b.bpm, swings) : Fit();
        const auto gain = f.score - stays.score;
        if (b.bpm > 0.0 && std::abs (b.bpm / now.bpm - 1.0) < 0.1)
        {
            other = 0.0;
            if (gain > 0.03 && f.score > 0.55)
                to.bpm += 0.5 * (b.bpm - now.bpm);
        }
        else if (gain > 0.22 && f.score > 0.6)
        {
            jumps = other > 0.0 && std::abs (b.bpm / other - 1.0) < 0.04;       // heard twice: he means it
            other = jumps ? 0.0 : b.bpm;
            if (jumps)
                to.bpm = b.bpm;
        }
        else
            other = 0.0;
    }

    const auto f = fit (to.bpm, swings, 1.2);               // where the beat is, only the last ones can tell
    const auto beat = 60.0 / to.bpm;
    const bool whole = swings || ((jumps || ! sure) && f.beat > 0.55);   // otherwise off the beat may be just what he wants
    if ((whole ? f.beat : f.half) < 0.45)
        return to;
    sure = sure || whole;
    const auto his = whole ? f.beatAt : f.halfAt, length = whole ? beat : 0.5 * beat;
    const auto last = now.at + std::round ((his - now.at) / beat) * beat;       // the beat of theirs that is near
    const auto off = std::remainder (his - last, length);
    // Many strokes, and most of them between their beats: they came in half a beat wrong. But who
    // plays nothing except off the beat wants it so.
    if (jumps || whole)
        onBeat = 0.0, compared = 0;
    onBeat += (std::cos (2.0 * std::numbers::pi * (times[count - 1] - now.at) / beat) - onBeat) * 0.11;
    if (++compared > 8 && onBeat < -0.2 && onBeat > -0.85 * (1.0 - std::pow (0.89, compared)))
    {
        onBeat = 0.0;
        compared = 0;
        to.at += off + (off > 0.0 ? -0.5 : 0.5) * beat;
        return to;
    }
    if (std::abs (off) > (jumps ? 0.0 : 0.03))
        to.at += off;
    return to;
}
} // namespace aurora::jam
