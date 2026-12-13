// SPDX-License-Identifier: AGPL-3.0-only
//
// Tempo estimation (M5):
//  1. Onset strength: spectral flux of log-compressed magnitude spectra
//     (~5.8 ms hop), i.e. how much new energy appears in each frame.
//  2. The flux minus its local average, half-wave rectified and normalised.
//  3. Autocorrelation of that envelope: a steady beat repeats every T frames.
//  4. Each candidate tempo in [minBpm, maxBpm] (0.05 BPM steps) is scored by
//     the autocorrelation at 1..4 beat periods, times a broad preference for
//     ~120 BPM that settles half / double ambiguity the usual way.
//  5. The winner is refined by parabolic interpolation of the autocorrelation
//     peak at the longest beat multiple that fits.
#include "aurora/analysis/AudioAnalysis.h"

#include "Spectrum.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace aurora::analysis
{
namespace
{

constexpr double hopSecondsTarget = 0.0058;
constexpr int beatMultiples = 4;
constexpr double preferredBpm = 120.0;
constexpr double preferenceWidthOctaves = 1.0;
constexpr double bpmStep = 0.05;
constexpr double minConfidence = 0.2;

bool isCancelled (const AnalysisOptions& o) noexcept
{
    return o.cancel != nullptr && o.cancel->load (std::memory_order_relaxed);
}

/** Linear interpolation of v at a fractional index (0 outside). */
double sampleAt (const std::vector<double>& v, double index) noexcept
{
    if (index < 0.0)
        return 0.0;

    const auto i = static_cast<std::size_t> (index);
    if (i + 1 >= v.size())
        return 0.0;

    const double frac = index - static_cast<double> (i);
    return v[i] + (v[i + 1] - v[i]) * frac;
}

double tempoPreference (double bpm) noexcept
{
    const double octaves = std::log2 (bpm / preferredBpm) / preferenceWidthOctaves;
    return std::exp (-0.5 * octaves * octaves);
}

} // namespace

TempoEstimate estimateTempo (std::span<const float> samples, double sampleRate, const TempoOptions& options)
{
    TempoEstimate result;

    if (! (sampleRate >= 8000.0 && sampleRate <= 384000.0)
        || ! (options.minBpm >= 30.0 && options.maxBpm <= 400.0 && options.maxBpm >= 1.9 * options.minBpm)
        || ! (options.maxSeconds > 0.0))
    {
        result.status = AnalysisStatus::invalidInput;
        return result;
    }

    const auto maxSamples = static_cast<std::size_t> (std::min (options.maxSeconds * sampleRate, 1.0e12));
    samples = samples.first (std::min (samples.size(), maxSamples));

    const auto scan = detail::scanSamples (samples, options.cancel);
    if (scan.cancelled)
    {
        result.status = AnalysisStatus::cancelled;
        return result;
    }

    if (! scan.allFinite)
    {
        result.status = AnalysisStatus::invalidInput;
        return result;
    }

    if (static_cast<double> (samples.size()) < minTempoSeconds * sampleRate)
    {
        result.status = AnalysisStatus::tooShort;
        return result;
    }

    if (scan.rms < 1.0e-5)   // about -100 dBFS
    {
        result.status = AnalysisStatus::silent;
        return result;
    }

    // 1. Onset strength envelope.
    const auto hop = std::max<std::size_t> (1, static_cast<std::size_t> (std::lround (sampleRate * hopSecondsTarget)));
    const double hopSeconds = static_cast<double> (hop) / sampleRate;
    detail::FrameSpectrum spectrum (detail::nextPowerOfTwo (hop * 4));
    const auto fftSize = spectrum.getFftSize();
    const auto numFrames = samples.size() >= fftSize ? (samples.size() - fftSize) / hop + 1 : 0;

    std::vector<float> previous (spectrum.getNumBins(), 0.0f);
    std::vector<double> flux (numFrames, 0.0);

    for (std::size_t f = 0; f < numFrames; ++f)
    {
        if ((f & 255) == 0 && isCancelled (options))
        {
            result.status = AnalysisStatus::cancelled;
            return result;
        }

        const auto mags = spectrum.magnitudes (samples.subspan (f * hop, fftSize));
        double sum = 0.0;

        for (std::size_t k = 1; k < mags.size(); ++k)
        {
            const float compressed = std::log1p (1000.0f * mags[k]);
            if (f > 0)
                sum += std::max (0.0f, compressed - previous[k]);
            previous[k] = compressed;
        }

        flux[f] = sum;
    }

    // 2. Remove the local average (~0.4 s) so only onsets remain.
    const auto halfWindow = static_cast<std::size_t> (std::lround (0.2 / hopSeconds));
    std::vector<double> prefix (numFrames + 1, 0.0);
    for (std::size_t f = 0; f < numFrames; ++f)
        prefix[f + 1] = prefix[f] + flux[f];

    std::vector<double> envelope (numFrames, 0.0);
    for (std::size_t f = 0; f < numFrames; ++f)
    {
        const auto lo = f > halfWindow ? f - halfWindow : 0;
        const auto hi = std::min (numFrames, f + halfWindow + 1);
        const double mean = (prefix[hi] - prefix[lo]) / static_cast<double> (hi - lo);
        envelope[f] = std::max (0.0, flux[f] - mean);
    }

    const double envMean = std::accumulate (envelope.begin(), envelope.end(), 0.0) / static_cast<double> (numFrames);
    double envVar = 0.0;
    for (auto& e : envelope)
    {
        e -= envMean;
        envVar += e * e;
    }

    if (envVar <= 1.0e-12)
    {
        result.status = AnalysisStatus::noClearResult;
        return result;
    }

    // 3. Autocorrelation up to beatMultiples slowest beats (+2 frames for interpolation).
    const double slowestPeriodFrames = 60.0 / (options.minBpm * hopSeconds);
    const auto maxLag = std::min (numFrames - 1,
                                  static_cast<std::size_t> (std::ceil (slowestPeriodFrames * beatMultiples)) + 2);
    std::vector<double> ac (maxLag + 1, 0.0);

    for (std::size_t lag = 1; lag <= maxLag; ++lag)
    {
        if ((lag & 63) == 0 && isCancelled (options))
        {
            result.status = AnalysisStatus::cancelled;
            return result;
        }

        double sum = 0.0;
        for (std::size_t f = lag; f < numFrames; ++f)
            sum += envelope[f] * envelope[f - lag];

        // Unbiased, then relative to lag 0 so the scale does not depend on loudness.
        ac[lag] = (sum / static_cast<double> (numFrames - lag)) / (envVar / static_cast<double> (numFrames));
    }

    // 4. Score every candidate tempo.
    double bestScore = -1.0e300, bestBpm = 0.0, scoreSum = 0.0;
    std::size_t count = 0;

    for (double bpm = options.minBpm; bpm <= options.maxBpm + 1.0e-9; bpm += bpmStep)
    {
        const double period = 60.0 / (bpm * hopSeconds);
        double score = 0.0;

        for (int k = 1; k <= beatMultiples; ++k)
            score += sampleAt (ac, period * k);

        score = (score / beatMultiples) * tempoPreference (bpm);
        scoreSum += score;
        ++count;

        if (score > bestScore)
        {
            bestScore = score;
            bestBpm = bpm;
        }
    }

    const double meanScore = scoreSum / static_cast<double> (count);

    // How far the winner stands above the average candidate (1 = a perfectly
    // regular beat, ~0 = nothing repeats).
    const double confidence = std::clamp ((bestScore - meanScore) / (1.0 - meanScore), 0.0, 1.0);

    if (bestScore <= 0.0 || confidence < minConfidence)
    {
        result.status = AnalysisStatus::noClearResult;
        result.confidence = confidence;
        return result;
    }

    // 5. Refine with the longest beat multiple whose peak fits in the autocorrelation.
    double refined = bestBpm;
    const double period = 60.0 / (bestBpm * hopSeconds);

    for (int k = beatMultiples; k >= 1; --k)
    {
        const auto centre = static_cast<std::size_t> (std::lround (period * k));
        if (centre < 3 || centre + 2 > maxLag)
            continue;

        // Local maximum within +-2 frames of the expected peak.
        std::size_t peak = centre;
        for (auto i = centre - 2; i <= std::min (maxLag - 1, centre + 2); ++i)
            if (ac[i] > ac[peak])
                peak = i;

        const double a = ac[peak - 1], b = ac[peak], c = ac[peak + 1];
        const double denom = a - 2.0 * b + c;
        const double offset = denom < 0.0 ? std::clamp (0.5 * (a - c) / denom, -0.5, 0.5) : 0.0;
        const double refinedPeriod = (static_cast<double> (peak) + offset) / k;
        const double candidate = 60.0 / (refinedPeriod * hopSeconds);

        // Only accept a refinement that stays near the scored winner.
        if (std::abs (candidate - bestBpm) <= 2.0)
            refined = std::clamp (candidate, options.minBpm, options.maxBpm);
        break;
    }

    result.status = AnalysisStatus::ok;
    result.bpm = refined;
    result.confidence = confidence;
    return result;
}

} // namespace aurora::analysis
