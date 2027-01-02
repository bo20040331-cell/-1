// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/analysis/Listen.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace aurora::analysis
{

namespace
{
    double toDb (double meanSquare) { return meanSquare > 1.0e-12 ? 10.0 * std::log10 (meanSquare) : -120.0; }

    /** One-pole low pass, twice. */
    struct LowPass
    {
        LowPass (double hz, double rate) : a (1.0 - std::exp (-2.0 * std::numbers::pi * hz / rate)) {}
        double operator() (double x) noexcept { y += a * (x - y); z += a * (y - z); return z; }
        double a, y = 0.0, z = 0.0;
    };
}

OutputHistory::OutputHistory (bool mono, double silence) : left (capacity), right (mono ? 0 : capacity), keptSilence (silence) {}

void OutputHistory::prepare (double sampleRate) noexcept
{
    if (std::abs (sampleRate - rate.load (std::memory_order_relaxed)) > 0.5)
        clear();
    rate.store (sampleRate, std::memory_order_relaxed);
}

void OutputHistory::clear() noexcept
{
    begin.store (written.load (std::memory_order_relaxed), std::memory_order_release);
}

void OutputHistory::push (const float* l, const float* r, std::size_t numSamples) noexcept
{
    if (l == nullptr || r == nullptr)
        return;

    bool quiet = true;
    for (std::size_t i = 0; i < numSamples && quiet; ++i)
        quiet = std::abs (l[i]) < 1.0e-5f && std::abs (r[i]) < 1.0e-5f;
    quietSamples = quiet ? quietSamples + numSamples : 0;
    if (! quiet)
        heard.fetch_add (numSamples, std::memory_order_release);
    if (static_cast<double> (quietSamples) > keptSilence * rate.load (std::memory_order_relaxed))
        return;

    auto at = written.load (std::memory_order_relaxed);
    for (std::size_t i = 0; i < numSamples; ++i, ++at)
    {
        left[at % capacity].store (l[i], std::memory_order_relaxed);
        if (! right.empty())
            right[at % capacity].store (r[i], std::memory_order_relaxed);
    }
    written.store (at, std::memory_order_release);
}

StereoAudio OutputHistory::read (double seconds) const
{
    StereoAudio out;
    out.sampleRate = rate.load (std::memory_order_relaxed);
    if (! (out.sampleRate > 0.0) || ! (seconds > 0.0))
        return out;

    const auto end = written.load (std::memory_order_acquire);
    const auto from = std::min (begin.load (std::memory_order_acquire), end);
    // Not all of it: the writer never comes near while this copies.
    const auto wanted = static_cast<std::uint64_t> (std::min (std::min (seconds, 30.0) * out.sampleRate, capacity * 0.8));
    const auto count = static_cast<std::size_t> (std::min (wanted, end - from));
    out.left.resize (count);
    out.right.resize (count);
    for (std::size_t i = 0; i < count; ++i)
    {
        out.left[i]  = left[(end - count + i) % capacity].load (std::memory_order_relaxed);
        out.right[i] = right.empty() ? out.left[i] : right[(end - count + i) % capacity].load (std::memory_order_relaxed);
    }
    return out;
}

std::vector<float> lastPhrase (const StereoAudio& sound, double pause, double longestSeconds)
{
    const auto count = std::min (sound.left.size(), sound.right.size());
    if (count == 0 || ! (sound.sampleRate >= 1000.0) || ! (longestSeconds > 0.0))
        return {};
    const auto isSound = [&] (std::size_t i) { return std::abs (sound.left[i]) > 1.0e-3f || std::abs (sound.right[i]) > 1.0e-3f; };   // -60 dB
    auto end = count;
    while (end > 0 && ! isSound (end - 1))
        --end;
    if (end == 0)
        return {};
    const auto longestPause = static_cast<std::size_t> (std::max (0.0, pause) * sound.sampleRate);
    const auto longest = static_cast<std::size_t> (longestSeconds * sound.sampleRate);
    auto from = end;
    for (auto i = end; i > 0 && end - i < longest && from - i <= longestPause; --i)
        if (isSound (i - 1))
            from = i - 1;
    std::vector<float> mono (end - from);
    for (std::size_t i = 0; i < mono.size(); ++i)
        mono[i] = 0.5f * (sound.left[from + i] + sound.right[from + i]);
    return mono;
}

SoundReport describeSound (std::span<const float> l, std::span<const float> r, double sampleRate, double stepSeconds)
{
    SoundReport report;
    report.stepSeconds = std::max (0.05, stepSeconds);
    const auto count = std::min (l.size(), r.size());
    if (count == 0 || ! (sampleRate >= 1000.0))
        return report;

    report.seconds = static_cast<double> (count) / sampleRate;
    const auto step = std::max<std::size_t> (1, static_cast<std::size_t> (report.stepSeconds * sampleRate));
    LowPass low (200.0, sampleRate), mid (2500.0, sampleRate);
    double sumLeft = 0.0, sumRight = 0.0, sumLow = 0.0, sumMid = 0.0, sumHigh = 0.0, sumStep = 0.0, peak = 0.0;
    std::size_t inStep = 0;

    for (std::size_t i = 0; i < count; ++i)
    {
        const double a = std::isfinite (l[i]) ? l[i] : 0.0, b = std::isfinite (r[i]) ? r[i] : 0.0;
        const auto energy = 0.5 * (a * a + b * b);
        const auto mono = 0.5 * (a + b), lows = low (mono), mids = mid (mono);
        sumLeft += a * a;
        sumRight += b * b;
        sumLow += lows * lows;
        sumMid += (mids - lows) * (mids - lows);
        sumHigh += (mono - mids) * (mono - mids);
        const auto top = std::max (std::abs (a), std::abs (b));
        peak = std::max (peak, top);
        report.clippedSamples += top >= 0.9999 ? 1 : 0;

        sumStep += energy;
        if (++inStep == step)
        {
            report.stepDb.push_back (toDb (sumStep / static_cast<double> (inStep)));
            sumStep = 0.0;
            inStep = 0;
        }
    }
    if (inStep > step / 2)
        report.stepDb.push_back (toDb (sumStep / static_cast<double> (inStep)));

    report.loudnessDb = toDb ((sumLeft + sumRight) * 0.5 / static_cast<double> (count));
    report.peakDb = toDb (peak * peak);
    report.silent = report.peakDb < -70.0;
    if (const auto all = sumLow + sumMid + sumHigh; all > 0.0 && ! report.silent)
    {
        report.lowShare = sumLow / all;
        report.midShare = sumMid / all;
        report.highShare = sumHigh / all;
    }
    if (sumLeft + sumRight > 0.0 && ! report.silent)
        report.balance = (sumRight - sumLeft) / (sumLeft + sumRight);
    return report;
}

} // namespace aurora::analysis
