// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only

#include "aurora/theory/AudioHarmony.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <numeric>

namespace aurora::theory
{
namespace
{
constexpr double pi = 3.14159265358979323846;

int mod12 (int a) noexcept { return ((a % 12) + 12) % 12; }

//------------------------------------------------------------------------------
// Spectrum

void fft (std::vector<std::complex<double>>& a)
{
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i)
    {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap (a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1)
    {
        const double angle = -2.0 * pi / static_cast<double> (len);
        const std::complex<double> step (std::cos (angle), std::sin (angle));
        for (std::size_t i = 0; i < n; i += len)
        {
            std::complex<double> w (1.0, 0.0);
            for (std::size_t k = 0; k < len / 2; ++k)
            {
                const auto u = a[i + k];
                const auto v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= step;
            }
        }
    }
}

std::size_t powerOfTwoAtLeast (std::size_t n)
{
    std::size_t p = 1;
    while (p < n)
        p <<= 1;
    return p;
}

/** Magnitude spectra of Hann-windowed frames. */
struct Frames
{
    std::size_t size = 0, hop = 0;
    std::vector<std::vector<double>> magnitude;  ///< size/2 + 1 bins each
    std::vector<double> rmsDb;
};

Frames analyseFrames (const float* x, std::size_t n, std::size_t size, std::size_t hop)
{
    Frames f;
    f.size = size;
    f.hop = hop;

    std::vector<double> window (size);
    for (std::size_t i = 0; i < size; ++i)
        window[i] = 0.5 - 0.5 * std::cos (2.0 * pi * static_cast<double> (i) / static_cast<double> (size));

    std::vector<std::complex<double>> buf (size);
    for (std::size_t start = 0; start + size <= n || (start == 0 && n > 0); start += hop)
    {
        double energy = 0.0;
        for (std::size_t i = 0; i < size; ++i)
        {
            const double s = start + i < n ? static_cast<double> (x[start + i]) : 0.0;
            const double v = std::isfinite (s) ? s : 0.0;
            energy += v * v;
            buf[i] = { v * window[i], 0.0 };
        }
        fft (buf);

        std::vector<double> mag (size / 2 + 1);
        for (std::size_t k = 0; k < mag.size(); ++k)
            mag[k] = std::abs (buf[k]);
        f.magnitude.push_back (std::move (mag));
        f.rmsDb.push_back (10.0 * std::log10 (energy / static_cast<double> (size) + 1e-12));

        if (start + size > n)
            break;
    }
    return f;
}

//------------------------------------------------------------------------------
// Chroma

using Chroma = std::array<double, 12>;

Chroma chromaOf (const std::vector<double>& mag, double sampleRate, std::size_t size)
{
    // 1. Semitone spectrum: the strongest bin near each key, MIDI 28..108.
    constexpr int lo = 28, hi = 108;
    std::array<double, hi - lo + 1> semi {};
    const double binHz = sampleRate / static_cast<double> (size);
    // Only spectral peaks count, each at its interpolated frequency: at low
    // pitches a bin is wider than a semitone, so a bin's own centre would put
    // an Ab2 on the A next to it.
    for (std::size_t k = 1; k + 1 < mag.size(); ++k)
    {
        if (mag[k] <= mag[k - 1] || mag[k] < mag[k + 1] || mag[k] <= 0.0)
            continue;
        const double a = std::log (mag[k - 1] + 1e-12), b = std::log (mag[k]), c = std::log (mag[k + 1] + 1e-12);
        const double denom = a - 2.0 * b + c;
        const double offset = denom < 0.0 ? std::clamp (0.5 * (a - c) / denom, -0.5, 0.5) : 0.0;
        const double hz = binHz * (static_cast<double> (k) + offset);
        if (hz < 40.0)
            continue;
        const double midi = 69.0 + 12.0 * std::log2 (hz / 440.0);
        const int m = static_cast<int> (std::lround (midi));
        if (m < lo || m > hi || std::abs (midi - m) > 0.4)
            continue;
        auto& slot = semi[static_cast<std::size_t> (m - lo)];
        slot = std::max (slot, mag[k]);
    }

    // 2. Pitch salience by harmonic summation: a real note's overtones all add
    //    to its own key, while an overtone gets credit only from the overtones
    //    above it. Without this, the 3rd and 5th harmonics of a C chord read as
    //    G, B and E, and C major turns into E minor.
    static constexpr std::array<int, 6> harmonicSemitones { 0, 12, 19, 24, 28, 31 };
    std::array<double, hi - lo + 1> salience {};
    double peak = 0.0;
    for (int m = lo; m <= 96; ++m)
    {
        double sum = 0.0, weight = 1.0;
        for (int h : harmonicSemitones)
        {
            if (m + h <= hi)
                sum += weight * semi[static_cast<std::size_t> (m + h - lo)];
            weight *= 0.8;
        }
        // A key that is itself silent is no note, whatever its harmonics say.
        salience[static_cast<std::size_t> (m - lo)] = semi[static_cast<std::size_t> (m - lo)] > 0.0 ? sum : 0.0;
        peak = std::max (peak, salience[static_cast<std::size_t> (m - lo)]);
    }

    // 3. Keep the clear notes, fold them into twelve pitch classes.
    Chroma c {};
    if (peak <= 0.0)
        return c;
    for (int m = lo; m <= 96; ++m)
    {
        const double v = salience[static_cast<std::size_t> (m - lo)] / peak;
        if (v < 0.15)
            continue;
        c[static_cast<std::size_t> (mod12 (m))] += v;
    }
    return c;
}

void normalise (Chroma& c)
{
    const double sum = std::accumulate (c.begin(), c.end(), 0.0);
    if (sum > 0.0)
        for (auto& v : c)
            v /= sum;
}

//------------------------------------------------------------------------------
// Chord templates

struct Template
{
    int root;
    ChordQuality quality;
    Chroma weights;
};

std::vector<Template> templates (bool sevenths)
{
    std::vector<Template> out;
    const auto add = [&] (int root, ChordQuality q, std::initializer_list<int> intervals)
    {
        Chroma w {};
        bool first = true;
        for (int i : intervals)
        {
            w[static_cast<std::size_t> (mod12 (root + i))] = first ? 1.2 : 1.0;   // root counts a bit more
            first = false;
        }
        out.push_back ({ root, q, w });
    };
    for (int r = 0; r < 12; ++r)
    {
        add (r, ChordQuality::major, { 0, 4, 7 });
        add (r, ChordQuality::minor, { 0, 3, 7 });
        if (sevenths)
        {
            add (r, ChordQuality::dominant7, { 0, 4, 7, 10 });
            add (r, ChordQuality::major7, { 0, 4, 7, 11 });
            add (r, ChordQuality::minor7, { 0, 3, 7, 10 });
        }
    }
    return out;
}

double cosine (const Chroma& a, const Chroma& b) noexcept
{
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (std::size_t i = 0; i < 12; ++i)
    {
        ab += a[i] * b[i];
        aa += a[i] * a[i];
        bb += b[i] * b[i];
    }
    return (aa > 0.0 && bb > 0.0) ? ab / std::sqrt (aa * bb) : 0.0;
}

bool isSeventh (ChordQuality q) noexcept
{
    return q == ChordQuality::dominant7 || q == ChordQuality::major7 || q == ChordQuality::minor7;
}

//------------------------------------------------------------------------------
// Tempo

struct Pulse { double bpm = 0.0; double firstBeat = 0.0; };

Pulse estimatePulse (const float* x, std::size_t n, double sampleRate)
{
    const std::size_t size = powerOfTwoAtLeast (static_cast<std::size_t> (sampleRate * 0.046));
    const std::size_t hop = size / 2;
    const auto f = analyseFrames (x, n, size, hop);
    if (f.magnitude.size() < 8)
        return {};

    // Onset strength: how much louder each frame got, summed over the spectrum.
    std::vector<double> onset (f.magnitude.size(), 0.0);
    for (std::size_t t = 1; t < f.magnitude.size(); ++t)
        for (std::size_t k = 0; k < f.magnitude[t].size(); ++k)
            onset[t] += std::max (0.0, std::log1p (f.magnitude[t][k]) - std::log1p (f.magnitude[t - 1][k]));

    const double mean = std::accumulate (onset.begin(), onset.end(), 0.0) / static_cast<double> (onset.size());
    for (auto& v : onset)
        v = std::max (0.0, v - mean);

    const double frameRate = sampleRate / static_cast<double> (hop);
    const auto lagFor = [&] (double bpm) { return frameRate * 60.0 / bpm; };
    const std::size_t minLag = static_cast<std::size_t> (std::floor (lagFor (220.0)));
    const std::size_t maxLag = std::min (onset.size() / 2, static_cast<std::size_t> (std::ceil (lagFor (50.0))));
    if (minLag < 1 || maxLag <= minLag + 1)
        return {};

    double zero = 0.0;
    for (auto v : onset)
        zero += v * v;
    if (zero <= 0.0)
        return {};

    std::vector<double> ac (maxLag + 2, 0.0);
    for (std::size_t lag = minLag; lag <= maxLag + 1 && lag < onset.size(); ++lag)
        for (std::size_t t = lag; t < onset.size(); ++t)
            ac[lag] += onset[t] * onset[t - lag];

    // Prefer tempos people tap along to (around 110 BPM, one octave wide).
    std::size_t best = 0;
    double bestScore = 0.0;
    for (std::size_t lag = minLag; lag <= maxLag; ++lag)
    {
        const double bpm = 60.0 * frameRate / static_cast<double> (lag);
        const double prior = std::exp (-0.5 * std::pow (std::log2 (bpm / 110.0), 2.0));
        const double score = ac[lag] * prior;
        if (score > bestScore)
        {
            bestScore = score;
            best = lag;
        }
    }
    if (best == 0 || ac[best] < 0.1 * zero)
        return {};

    // Parabolic refinement between neighbouring lags.
    double lag = static_cast<double> (best);
    if (best > minLag && best + 1 <= maxLag)
    {
        const double a = ac[best - 1], b = ac[best], c = ac[best + 1];
        const double denom = a - 2.0 * b + c;
        if (denom < 0.0)
            lag += 0.5 * (a - c) / denom;
    }

    // Phase: the offset whose beat grid collects the most onset strength.
    const double period = lag;
    std::size_t bestPhase = 0;
    double bestSum = -1.0;
    for (std::size_t phase = 0; phase < static_cast<std::size_t> (period); ++phase)
    {
        double sum = 0.0;
        for (double t = static_cast<double> (phase); t < static_cast<double> (onset.size()); t += period)
            sum += onset[static_cast<std::size_t> (t)];
        if (sum > bestSum)
        {
            bestSum = sum;
            bestPhase = phase;
        }
    }

    // A frame's onset belongs to the frame's centre.
    const double firstBeat = (static_cast<double> (bestPhase) * static_cast<double> (hop) + static_cast<double> (size) / 2.0) / sampleRate;
    return { 60.0 * frameRate / period, firstBeat };
}

/** Whether a chord belongs to a key the way songs use it: the scale's own
    triads and sevenths, plus the major V / V7 that minor keys borrow. */
bool fitsKey (int root, ChordQuality q, Key key) noexcept
{
    const int d = mod12 (root - key.tonic);
    const bool m = q == ChordQuality::minor || q == ChordQuality::minor7;
    if (! key.isMinor())
    {
        switch (d)
        {
            case 0: case 5: return ! m && q != ChordQuality::dominant7;   // I, IV (maj7 ok)
            case 7: return ! m && q != ChordQuality::major7;              // V, V7
            case 2: case 4: case 9: return m;                             // ii, iii, vi
            default: return false;
        }
    }
    switch (d)
    {
        case 0: case 5: return m;                                          // i, iv
        case 7: return true;                                               // v, V, V7
        case 3: case 8: return ! m && q != ChordQuality::dominant7;       // III, VI
        case 10: return ! m;                                               // VII, VII7
        default: return false;
    }
}

template <typename Span, typename Tpl>
Key keyFromChords (const std::vector<Span>& spans, const std::vector<Tpl>& tpl, std::size_t nc,
                   double frameSeconds, Key fromProfile)
{
    double heard = 0.0;
    for (const auto& s : spans)
        if (s.state != nc)
            heard += static_cast<double> (s.to - s.from) * frameSeconds;
    if (heard <= 0.0)
        return fromProfile;

    const Tpl* first = nullptr;
    const Tpl* last = nullptr;
    for (const auto& s : spans)
        if (s.state != nc) { if (first == nullptr) first = &tpl[s.state]; last = &tpl[s.state]; }

    const auto isTonicChord = [] (const Tpl* t, Key k)
    {
        const bool m = t->quality == ChordQuality::minor || t->quality == ChordQuality::minor7;
        return t->root == k.tonic && m == k.isMinor();
    };

    Key best = fromProfile;
    double bestScore = -1.0;
    for (int tonic = 0; tonic < 12; ++tonic)
        for (const bool minor : { false, true })
        {
            const Key k { tonic, minor ? Mode::naturalMinor : Mode::major };
            double fit = 0.0;
            for (const auto& s : spans)
                if (s.state != nc && fitsKey (tpl[s.state].root, tpl[s.state].quality, k))
                    fit += static_cast<double> (s.to - s.from) * frameSeconds;
            double score = fit / heard;
            if (isTonicChord (first, k)) score += 0.30;   // songs usually start on home
            if (isTonicChord (last, k))  score += 0.20;   // and come back to it
            if (k == fromProfile)        score += 0.15;   // what the notes alone say
            if (score > bestScore) { bestScore = score; best = k; }
        }
    return best;
}

} // namespace

//==============================================================================

std::string chordName (int root, ChordQuality q, Key key)
{
    std::string s = spellPitchClass (mod12 (root), key);
    switch (q)
    {
        case ChordQuality::major:     break;
        case ChordQuality::minor:     s += "m"; break;
        case ChordQuality::dominant7: s += "7"; break;
        case ChordQuality::major7:    s += "maj7"; break;
        case ChordQuality::minor7:    s += "m7"; break;
    }
    return s;
}

std::string chordRoman (int root, ChordQuality q, Key key)
{
    static const char* upper[] = { "I", "II", "III", "IV", "V", "VI", "VII" };
    static const char* lower[] = { "i", "ii", "iii", "iv", "v", "vi", "vii" };

    const std::string degree = degreeFromMajor (mod12 (root) + 60, key);   // "b7", "4", "#4"
    std::string accidental;
    std::size_t i = 0;
    while (i < degree.size() && (degree[i] == 'b' || degree[i] == '#'))
        accidental += degree[i++];
    const int number = std::clamp (std::stoi (degree.substr (i)), 1, 7);

    const bool minorish = q == ChordQuality::minor || q == ChordQuality::minor7;
    std::string s = accidental + (minorish ? lower : upper)[number - 1];
    if (q == ChordQuality::dominant7 || q == ChordQuality::minor7) s += "7";
    if (q == ChordQuality::major7) s += "maj7";
    return s;
}

HarmonyAnalysis analyseHarmony (const float* samples, std::size_t numSamples, double sampleRate,
                                const HarmonyOptions& options)
{
    HarmonyAnalysis result;
    if (samples == nullptr || numSamples == 0 || ! (sampleRate >= 8000.0) || ! std::isfinite (sampleRate))
        return result;

    // ~93 ms frames at 44.1 kHz: enough resolution to tell semitones apart in the bass.
    const std::size_t size = powerOfTwoAtLeast (static_cast<std::size_t> (sampleRate * 0.09));
    const std::size_t hop = size / 2;
    const auto frames = analyseFrames (samples, numSamples, size, hop);
    const std::size_t count = frames.magnitude.size();
    if (count == 0)
        return result;

    const double frameSeconds = static_cast<double> (hop) / sampleRate;
    const auto tpl = templates (options.allowSevenths);
    const std::size_t numStates = tpl.size() + 1;   // last state = N.C.
    const std::size_t nc = tpl.size();

    // Emission scores per frame.
    std::vector<std::vector<double>> score (count, std::vector<double> (numStates, 0.0));
    Chroma total {};
    bool anySound = false;
    for (std::size_t t = 0; t < count; ++t)
    {
        const bool silent = frames.rmsDb[t] < options.silenceDb;
        if (silent)
        {
            score[t][nc] = 1.0;
            continue;
        }
        auto c = chromaOf (frames.magnitude[t], sampleRate, size);
        normalise (c);
        if (std::accumulate (c.begin(), c.end(), 0.0) <= 0.0)
        {
            score[t][nc] = 1.0;
            continue;
        }
        anySound = true;
        for (std::size_t i = 0; i < 12; ++i)
            total[i] += c[i];

        double bestChord = 0.0;
        for (std::size_t s = 0; s < tpl.size(); ++s)
        {
            // A seventh must clearly beat its triad to be named.
            score[t][s] = cosine (c, tpl[s].weights) - (isSeventh (tpl[s].quality) ? 0.04 : 0.0);
            bestChord = std::max (bestChord, score[t][s]);
        }
        // No template fits well: call it no chord rather than guess.
        score[t][nc] = 0.55;
        (void) bestChord;
    }

    if (! anySound)
    {
        result.chords.push_back ({ 0.0, static_cast<double> (numSamples) / sampleRate, true, 0, ChordQuality::major, "N.C.", "" });
        return result;
    }

    // Viterbi: staying costs nothing, changing chord costs a fixed amount.
    const double changeCost = 0.35;
    std::vector<double> prev (score[0]), cur (numStates);
    std::vector<std::vector<std::uint16_t>> back (count, std::vector<std::uint16_t> (numStates, 0));
    for (std::size_t t = 1; t < count; ++t)
    {
        std::size_t bestPrev = 0;
        for (std::size_t s = 1; s < numStates; ++s)
            if (prev[s] > prev[bestPrev])
                bestPrev = s;
        for (std::size_t s = 0; s < numStates; ++s)
        {
            const double stay = prev[s];
            const double change = prev[bestPrev] - changeCost;
            if (stay >= change)
            {
                cur[s] = stay + score[t][s];
                back[t][s] = static_cast<std::uint16_t> (s);
            }
            else
            {
                cur[s] = change + score[t][s];
                back[t][s] = static_cast<std::uint16_t> (bestPrev);
            }
        }
        std::swap (prev, cur);
    }
    std::vector<std::size_t> path (count);
    path[count - 1] = static_cast<std::size_t> (std::max_element (prev.begin(), prev.end()) - prev.begin());
    for (std::size_t t = count - 1; t > 0; --t)
        path[t - 1] = back[t][path[t]];

    // Spans, then fold away the ones shorter than the minimum into a neighbour.
    struct Span { std::size_t state; std::size_t from, to; };
    std::vector<Span> spans;
    for (std::size_t t = 0; t < count; ++t)
    {
        if (spans.empty() || spans.back().state != path[t])
            spans.push_back ({ path[t], t, t + 1 });
        else
            spans.back().to = t + 1;
    }
    const auto seconds = [&] (const Span& s) { return static_cast<double> (s.to - s.from) * frameSeconds; };
    for (bool changed = true; changed && spans.size() > 1;)
    {
        changed = false;
        for (std::size_t i = 0; i < spans.size(); ++i)
        {
            if (seconds (spans[i]) >= options.minChordSeconds)
                continue;
            const bool hasLeft = i > 0, hasRight = i + 1 < spans.size();
            const std::size_t into = (hasLeft && (! hasRight || seconds (spans[i - 1]) >= seconds (spans[i + 1]))) ? i - 1 : i + 1;
            if (into < i) spans[into].to = spans[i].to;
            else          spans[into].from = spans[i].from;
            spans.erase (spans.begin() + static_cast<std::ptrdiff_t> (i));
            changed = true;
            break;
        }
        for (std::size_t i = 1; i < spans.size();)
        {
            if (spans[i].state == spans[i - 1].state)
            {
                spans[i - 1].to = spans[i].to;
                spans.erase (spans.begin() + static_cast<std::ptrdiff_t> (i));
                changed = true;
            }
            else
                ++i;
        }
    }

    // Key from the whole take, with the first and last chords as cues.
    int firstRoot = -1, lastRoot = -1;
    for (const auto& s : spans)
        if (s.state != nc) { firstRoot = tpl[s.state].root; break; }
    for (auto it = spans.rbegin(); it != spans.rend(); ++it)
        if (it->state != nc) { lastRoot = tpl[it->state].root; break; }

    normalise (total);
    result.chroma.assign (total.begin(), total.end());
    result.key = detectKeyFromProfile (total, firstRoot, lastRoot);
    if (result.key)
        result.key->key = keyFromChords (spans, tpl, nc, frameSeconds, result.key->key);
    const Key key = result.key ? result.key->key : Key {};

    const double totalSeconds = static_cast<double> (numSamples) / sampleRate;
    for (std::size_t i = 0; i < spans.size(); ++i)
    {
        HeardChord h;
        h.startSeconds = i == 0 ? 0.0 : static_cast<double> (spans[i].from) * frameSeconds;
        h.endSeconds = i + 1 == spans.size() ? totalSeconds : static_cast<double> (spans[i].to) * frameSeconds;
        if (spans[i].state == nc)
        {
            h.name = "N.C.";
        }
        else
        {
            const auto& t = tpl[spans[i].state];
            h.noChord = false;
            h.root = t.root;
            h.quality = t.quality;
            h.name = chordName (t.root, t.quality, key);
            h.roman = chordRoman (t.root, t.quality, key);
        }
        result.chords.push_back (std::move (h));
    }

    const auto pulse = estimatePulse (samples, numSamples, sampleRate);
    result.bpm = pulse.bpm;
    result.firstBeatSeconds = pulse.firstBeat;
    return result;
}

} // namespace aurora::theory
