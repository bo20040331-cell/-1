// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only
//
// The interface between the body and a brain, plus a fake brain for testing. Plain C++20, no dependencies.
// THREADING: call process() on ONE background worker, never in the audio callback (it allocates).
// All times are seconds since the first sample given to process().
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aurora::jam
{
struct Beat { double time = 0; bool downbeat = false; double decidedAt = 0; double period = 0.5; };

/// The body only knows this interface, so a fake brain and the real one are interchangeable.
class BeatSource
{
public:
    virtual ~BeatSource() = default;
    /// Mono input at the sample rate given at construction. Returns newly decided FUTURE beats.
    virtual std::vector<Beat> process (const float* mono, int numSamples) = 0;
    /// Count by key press or button instead of the guitar.
    virtual bool tap (double time) = 0;
    virtual int tapsHeard() const = 0;
    virtual void reset() = 0;
};

/// Four onsets, or four taps.
class CountIn
{
public:
    std::vector<double> taps;
    bool done() const { return taps.size() == 4; }
    bool tap (double t, double gap = 0.15)
    {
        if (done() || t - last <= gap) return false;
        last = t; taps.push_back (t); return true;
    }
    /// Works on fixed slices of about 10 ms, so the device's buffer size does not change the result.
    void feed (const float* x, int n, double rate)
    {
        const auto size = size_t (std::max (64.0, rate * 0.0107));
        for (int i = 0; i < n && ! done(); ++i)
        {
            slice.push_back (x[i]); ++heard;
            if (slice.size() == size) { listen (slice.data(), int (size), double (heard) / rate); slice.clear(); }
        }
    }
private:
    void listen (const float* x, int n, double endTime)
    {
        double sum = 0, peak = 0;
        for (int i = 0; i < n; ++i) { sum += double (x[i]) * x[i]; peak = std::max (peak, std::abs (double (x[i]))); }
        const double rms = std::sqrt (sum / std::max (1, n)) + 1e-9;
        noise = 0.98 * noise + 0.02 * rms;
        const bool hit = peak > std::max (0.03, 6 * noise) && rms > 2.2 * previous;
        previous = 0.6 * previous + 0.4 * rms;
        if (hit) tap (endTime, 0.28);
    }
    std::vector<float> slice; std::int64_t heard = 0;
    double noise = 0.004, previous = 0, last = -9;
};

/// Fake brain: counts on at the counted speed and ignores the guitar. For testing the body.
class FakeBeatSource : public BeatSource
{
public:
    explicit FakeBeatSource (double sampleRate) : rate (sampleRate) {}
    void reset() override { count = {}; samples = 0; next = -1; index = 0; }
    int tapsHeard() const override { return int (count.taps.size()); }
    bool tap (double t) override { return count.tap (t); }
    std::vector<Beat> process (const float* x, int n) override
    {
        if (n <= 0) return {};
        samples += n; const double now = double (samples) / rate; std::vector<Beat> out;
        if (! count.done()) count.feed (x, n, rate);
        if (! count.done()) return out;
        const double period = (count.taps.back() - count.taps.front()) / 3;
        if (next < 0) next = count.taps.back() + period;
        while (next < now + 0.8 * period) { out.push_back ({ next, index++ % 4 == 0, now, period }); next += period; }
        return out;
    }
private:
    double rate; CountIn count; std::int64_t samples = 0; double next = -1; int index = 0;
};
} // namespace aurora::jam
