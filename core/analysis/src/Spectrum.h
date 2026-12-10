// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <complex>
#include <cstddef>
#include <span>
#include <vector>

/** Internal helpers shared by the tempo and key detectors. */
namespace aurora::analysis::detail
{

/** Smallest power of two >= n (n >= 1). */
std::size_t nextPowerOfTwo (std::size_t n) noexcept;

/** Magnitude spectra of Hann-windowed frames, computed with an in-place
    radix-2 FFT. One object per analysis; not thread-safe. */
class FrameSpectrum
{
public:
    /** fftSize must be a power of two >= 16. */
    explicit FrameSpectrum (std::size_t fftSize);

    std::size_t getFftSize() const noexcept   { return size; }
    std::size_t getNumBins() const noexcept   { return size / 2 + 1; }

    /** Magnitudes of bins 0..fftSize/2 of the frame starting at `frame`
        (fftSize samples; missing samples past the end are zero). Scaled so a
        full-scale sine gives a peak of about 1. */
    std::span<const float> magnitudes (std::span<const float> frame);

private:
    std::size_t size;
    std::vector<float> window;
    std::vector<std::complex<float>> buffer;
    std::vector<std::complex<float>> twiddles;
    std::vector<std::size_t> bitReversed;
    std::vector<float> mags;
    float scale = 1.0f;
};

/** True when every sample is finite. */
bool allFinite (std::span<const float> samples) noexcept;

/** Root mean square level of the samples (0 for none). */
double rms (std::span<const float> samples) noexcept;

} // namespace aurora::analysis::detail
