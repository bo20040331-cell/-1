// SPDX-License-Identifier: AGPL-3.0-only
//
// Key estimation (M5):
//  1. Magnitude spectra of Hann frames of 2^n samples, the first power of two
//     at or above 186 ms (e.g. 16384 samples = 371 ms at 44.1 kHz), 50 % overlap.
//     Long frames resolve semitones down to about 65 Hz.
//  2. Chroma: every spectral peak between 65 Hz and 2.1 kHz adds its
//     magnitude to its nearest pitch class. Each non-silent frame is
//     normalised before summing, so loud passages do not dominate.
//  3. The summed chroma is correlated (Pearson) with the Krumhansl-Kessler
//     major and minor key profiles in all 12 transpositions; the best of the
//     24 keys wins. Confidence = how far it beats the runner-up.
//
// Profiles: C. L. Krumhansl and E. J. Kessler (1982), "Tracing the dynamic
// changes in perceived tonal organisation in a spatial representation of
// musical keys", Psychological Review 89(4). Published experimental data.
#include "aurora/analysis/AudioAnalysis.h"

#include "Spectrum.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace aurora::analysis
{
namespace
{

using Chroma = std::array<double, 12>;

constexpr Chroma majorProfile { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
constexpr Chroma minorProfile { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

constexpr double frameSecondsTarget = 0.186;
constexpr double lowestHz = 65.0;     // C2
constexpr double highestHz = 2100.0;  // about C7
constexpr double frameSilenceRatio = 1.0e-3;   // frames 60 dB below the loudest are skipped
constexpr double minChromaContrast = 0.15;     // flatter than this = no pitched content
constexpr double minConfidence = 0.02;

bool isCancelled (const AnalysisOptions& o) noexcept
{
    return o.cancel != nullptr && o.cancel->load (std::memory_order_relaxed);
}

double pearson (const Chroma& x, const Chroma& profile, int rotation) noexcept
{
    double mx = 0.0, my = 0.0;
    for (int i = 0; i < 12; ++i)
    {
        mx += x[static_cast<std::size_t> (i)];
        my += profile[static_cast<std::size_t> (i)];
    }
    mx /= 12.0;
    my /= 12.0;

    double sxy = 0.0, sxx = 0.0, syy = 0.0;
    for (int i = 0; i < 12; ++i)
    {
        // Profile index 0 is the tonic: pitch class (rotation + i) % 12.
        const double dx = x[static_cast<std::size_t> ((rotation + i) % 12)] - mx;
        const double dy = profile[static_cast<std::size_t> (i)] - my;
        sxy += dx * dy;
        sxx += dx * dx;
        syy += dy * dy;
    }

    return sxx > 0.0 && syy > 0.0 ? sxy / std::sqrt (sxx * syy) : 0.0;
}

} // namespace

KeyEstimate estimateKey (std::span<const float> samples, double sampleRate, const AnalysisOptions& options)
{
    KeyEstimate result;

    if (! (sampleRate >= 8000.0 && sampleRate <= 384000.0) || ! (options.maxSeconds > 0.0))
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

    if (static_cast<double> (samples.size()) < minKeySeconds * sampleRate)
    {
        result.status = AnalysisStatus::tooShort;
        return result;
    }

    if (scan.rms < 1.0e-5)
    {
        result.status = AnalysisStatus::silent;
        return result;
    }

    detail::FrameSpectrum spectrum (detail::nextPowerOfTwo (static_cast<std::size_t> (sampleRate * frameSecondsTarget)));
    const auto fftSize = spectrum.getFftSize();
    const auto hop = fftSize / 2;
    const double binHz = sampleRate / static_cast<double> (fftSize);
    const auto firstBin = std::max<std::size_t> (2, static_cast<std::size_t> (std::floor (lowestHz / binHz)));
    const auto lastBin = std::min (spectrum.getNumBins() - 2, static_cast<std::size_t> (std::ceil (highestHz / binHz)));

    // Short audio may be shorter than one frame: the last frame is zero padded.
    const auto numFrames = samples.size() > fftSize ? (samples.size() - fftSize) / hop + 1 : 1;

    std::vector<Chroma> frames;
    std::vector<double> frameEnergy;
    frames.reserve (numFrames);
    frameEnergy.reserve (numFrames);

    for (std::size_t f = 0; f < numFrames; ++f)
    {
        if ((f & 31) == 0 && isCancelled (options))
        {
            result.status = AnalysisStatus::cancelled;
            return result;
        }

        const auto start = f * hop;
        const auto mags = spectrum.magnitudes (samples.subspan (start, std::min (fftSize, samples.size() - start)));

        Chroma chroma {};
        double energy = 0.0;

        for (auto k = firstBin; k <= lastBin; ++k)
        {
            const double m = mags[k];
            if (! (m > mags[k - 1] && m >= mags[k + 1]))
                continue;

            // Parabolic interpolation of the peak's true frequency.
            const double a = mags[k - 1], c = mags[k + 1];
            const double denom = a - 2.0 * m + c;
            const double offset = denom < 0.0 ? std::clamp (0.5 * (a - c) / denom, -0.5, 0.5) : 0.0;
            const double hz = (static_cast<double> (k) + offset) * binHz;

            const double midi = 69.0 + 12.0 * std::log2 (hz / 440.0);
            const auto pitchClass = static_cast<std::size_t> (((std::lround (midi) % 12) + 12) % 12);
            chroma[pitchClass] += m;
            energy += m;
        }

        frames.push_back (chroma);
        frameEnergy.push_back (energy);
    }

    const double loudest = *std::max_element (frameEnergy.begin(), frameEnergy.end());
    Chroma total {};

    for (std::size_t f = 0; f < frames.size(); ++f)
    {
        if (frameEnergy[f] <= loudest * frameSilenceRatio || frameEnergy[f] <= 0.0)
            continue;

        for (std::size_t i = 0; i < 12; ++i)
            total[i] += frames[f][i] / frameEnergy[f];
    }

    const double maxBin = *std::max_element (total.begin(), total.end());
    const double minBin = *std::min_element (total.begin(), total.end());
    double sumBins = 0.0;
    for (auto v : total)
        sumBins += v;

    if (sumBins <= 0.0 || (maxBin - minBin) / (sumBins / 12.0) < minChromaContrast)
    {
        result.status = AnalysisStatus::noClearResult;
        return result;
    }

    double best = -2.0, second = -2.0;
    int bestTonic = 0;
    KeyMode bestMode = KeyMode::major;

    for (int mode = 0; mode < 2; ++mode)
    {
        for (int tonic = 0; tonic < 12; ++tonic)
        {
            const double r = pearson (total, mode == 0 ? majorProfile : minorProfile, tonic);

            if (r > best)
            {
                second = best;
                best = r;
                bestTonic = tonic;
                bestMode = mode == 0 ? KeyMode::major : KeyMode::minor;
            }
            else if (r > second)
            {
                second = r;
            }
        }
    }

    // Correlations are in [-1, 1]; a gap of 0.25 or more is treated as certain.
    const double confidence = std::clamp ((best - second) / 0.25, 0.0, 1.0);

    if (best < 0.3 || confidence < minConfidence)
    {
        result.status = AnalysisStatus::noClearResult;
        result.confidence = confidence;
        return result;
    }

    result.status = AnalysisStatus::ok;
    result.tonic = bestTonic;
    result.mode = bestMode;
    result.confidence = confidence;
    return result;
}

} // namespace aurora::analysis
