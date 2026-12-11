// SPDX-License-Identifier: AGPL-3.0-only
#include "Spectrum.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>

namespace aurora::analysis::detail
{

std::size_t nextPowerOfTwo (std::size_t n) noexcept
{
    std::size_t p = 1;
    while (p < n)
        p <<= 1;
    return p;
}

FrameSpectrum::FrameSpectrum (std::size_t fftSize)
    : size (fftSize),
      window (fftSize),
      buffer (fftSize),
      twiddles (fftSize / 2),
      bitReversed (fftSize),
      mags (fftSize / 2 + 1)
{
    assert (fftSize >= 16 && (fftSize & (fftSize - 1)) == 0);

    const double twoPi = 2.0 * std::numbers::pi;
    double windowSum = 0.0;

    for (std::size_t i = 0; i < size; ++i)
    {
        window[i] = static_cast<float> (0.5 - 0.5 * std::cos (twoPi * static_cast<double> (i) / static_cast<double> (size)));
        windowSum += window[i];
    }

    // A sine of amplitude A gives a bin magnitude of about A * windowSum / 2.
    scale = static_cast<float> (2.0 / windowSum);

    for (std::size_t i = 0; i < size / 2; ++i)
        twiddles[i] = std::polar (1.0f, static_cast<float> (-twoPi * static_cast<double> (i) / static_cast<double> (size)));

    std::size_t bits = 0;
    while ((std::size_t { 1 } << bits) < size)
        ++bits;

    for (std::size_t i = 0; i < size; ++i)
    {
        std::size_t r = 0;
        for (std::size_t b = 0; b < bits; ++b)
            if (i & (std::size_t { 1 } << b))
                r |= std::size_t { 1 } << (bits - 1 - b);
        bitReversed[i] = r;
    }
}

std::span<const float> FrameSpectrum::magnitudes (std::span<const float> frame)
{
    const auto n = std::min (frame.size(), size);

    for (std::size_t i = 0; i < size; ++i)
        buffer[bitReversed[i]] = { i < n ? frame[i] * window[i] : 0.0f, 0.0f };

    for (std::size_t len = 2; len <= size; len <<= 1)
    {
        const auto half = len / 2;
        const auto step = size / len;

        for (std::size_t start = 0; start < size; start += len)
        {
            for (std::size_t k = 0; k < half; ++k)
            {
                const auto t = twiddles[k * step] * buffer[start + k + half];
                const auto u = buffer[start + k];
                buffer[start + k] = u + t;
                buffer[start + k + half] = u - t;
            }
        }
    }

    for (std::size_t k = 0; k < mags.size(); ++k)
        mags[k] = std::abs (buffer[k]) * scale;

    return mags;
}

SampleScan scanSamples (std::span<const float> samples, const std::atomic<bool>* cancel) noexcept
{
    SampleScan scan;
    double sum = 0.0;

    for (std::size_t i = 0; i < samples.size(); ++i)
    {
        if ((i & 0xFFFFF) == 0 && cancel != nullptr && cancel->load (std::memory_order_relaxed))
        {
            scan.cancelled = true;
            return scan;
        }

        const float s = samples[i];
        if (! std::isfinite (s))
        {
            scan.allFinite = false;
            return scan;
        }
        sum += static_cast<double> (s) * s;
    }

    scan.rms = samples.empty() ? 0.0 : std::sqrt (sum / static_cast<double> (samples.size()));
    return scan;
}

} // namespace aurora::analysis::detail
