// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/voice/Speech.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace aurora::voice
{

std::size_t SampleRing::push (const float* in, std::size_t count) noexcept
{
    const auto w = written.load (std::memory_order_relaxed);
    const auto room = size - static_cast<std::size_t> (w - read.load (std::memory_order_acquire));
    count = std::min (count, room);
    for (std::size_t i = 0; i < count; ++i)
        samples[(w + i) % size] = in[i];
    written.store (w + count, std::memory_order_release);
    return count;
}

std::size_t SampleRing::pop (float* out, std::size_t count) noexcept
{
    const auto w = written.load (std::memory_order_acquire);
    const auto r = std::max (read.load (std::memory_order_relaxed), std::min (w, skipTo.load (std::memory_order_acquire)));
    count = std::min (count, static_cast<std::size_t> (w - r));
    for (std::size_t i = 0; i < count; ++i)
        out[i] = samples[(r + i) % size];
    read.store (r + count, std::memory_order_release);
    return count;
}

std::size_t SampleRing::waiting() const noexcept
{
    const auto w = written.load (std::memory_order_relaxed);
    return static_cast<std::size_t> (w - std::max (read.load (std::memory_order_acquire), std::min (w, skipTo.load (std::memory_order_relaxed))));
}

//==============================================================================
namespace
{
    constexpr double frameSeconds = 0.02, beforeSeconds = 0.3;
    constexpr float quietest = 0.004f;   // about -48 dB: below it nothing counts as speech
}

void SentenceCutter::start (double sampleRate)
{
    *this = {};
    rate = sampleRate;
    frameSize = static_cast<std::size_t> (std::max (1.0, rate * frameSeconds));
}

SentenceCutter::Event SentenceCutter::push (const float* in, std::size_t count)
{
    auto event = Event::none;
    for (std::size_t i = 0; i < count && ! done; ++i)
    {
        current.push_back (std::isfinite (in[i]) ? in[i] : 0.0f);
        if (current.size() == frameSize)
            if (const auto e = frame(); e != Event::none)
                event = e;
    }
    return event;
}

SentenceCutter::Event SentenceCutter::frame()
{
    double sum = 0.0;
    float mean = 0.0f;
    for (const auto s : current)
    {
        mean += s;
        loudest = std::max (loudest, std::abs (s));
    }
    mean /= static_cast<float> (current.size());   // some microphones sit beside zero
    for (const auto s : current)
        sum += static_cast<double> (s - mean) * (s - mean);
    const auto rms = static_cast<float> (std::sqrt (sum / static_cast<double> (current.size())));
    level = std::max (level * 0.8f, std::min (1.0f, std::sqrt (rms) * 1.8f));
    waited += frameSeconds;

    kept.insert (kept.end(), current.begin(), current.end());
    current.clear();

    const auto threshold = std::max (quietest, room * 3.0f);
    if (! speaking)
    {
        // The room: falls at once to a quieter one, rises slowly to a louder one.
        room = ++frames == 1 ? std::min (rms, 0.01f) : rms < room ? 0.5f * (room + rms) : room + 0.02f * (std::min (rms, room * 2.0f + 0.0001f) - room);
        loudFrames = rms > threshold ? loudFrames + 1 : 0;
        if (loudFrames >= 4)
        {
            speaking = true;
            quietFrames = 0;
            return Event::started;
        }
        if (const auto before = static_cast<std::size_t> (rate * beforeSeconds); kept.size() > before)
            kept.erase (kept.begin(), kept.end() - static_cast<std::ptrdiff_t> (before));
        return Event::none;
    }

    quietFrames = rms < threshold * 0.6f ? quietFrames + 1 : 0;
    if (quietFrames * frameSeconds >= pauseSeconds || static_cast<double> (kept.size()) >= rate * longestSeconds)
    {
        done = true;
        return Event::finished;
    }
    return Event::none;
}

bool SentenceCutter::finish()
{
    done = true;
    return speaking;
}

std::vector<float> SentenceCutter::take()
{
    speaking = false;
    return std::exchange (kept, {});
}

//==============================================================================
std::vector<float> resample (const std::vector<float>& in, double from, double to)
{
    if (in.empty() || from <= 0.0 || to <= 0.0 || std::abs (from - to) < 0.5)
        return in;
    const auto step = from / to;
    const auto cut = std::min (1.0, to / from) * 0.94;   // of the input's Nyquist
    const auto reach = static_cast<int> (std::ceil (24.0 / cut));
    std::vector<float> out (static_cast<std::size_t> (static_cast<double> (in.size()) / step));
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        const auto at = static_cast<double> (i) * step;
        const auto middle = static_cast<long long> (std::floor (at));
        double sum = 0.0;
        for (auto k = std::max (0LL, middle - reach + 1); k <= std::min (static_cast<long long> (in.size()) - 1, middle + reach); ++k)
        {
            const auto x = at - static_cast<double> (k);
            const auto window = 0.5 + 0.5 * std::cos (std::numbers::pi * x / reach);
            const auto a = std::numbers::pi * cut * x;
            sum += in[static_cast<std::size_t> (k)] * window * (std::abs (a) < 1.0e-9 ? cut : cut * std::sin (a) / a);
        }
        out[i] = static_cast<float> (sum);
    }
    return out;
}

namespace
{
    void put (std::string& s, std::uint32_t v, int bytes) { for (int i = 0; i < bytes; ++i) s += static_cast<char> ((v >> (8 * i)) & 0xff); }
    std::uint32_t get (const std::string& s, std::size_t at, int bytes)
    {
        std::uint32_t v = 0;
        for (int i = 0; i < bytes; ++i) v |= static_cast<std::uint32_t> (static_cast<unsigned char> (s[at + static_cast<std::size_t> (i)])) << (8 * i);
        return v;
    }
}

std::string toWav (const std::vector<float>& samples, int sampleRate)
{
    const auto bytes = static_cast<std::uint32_t> (samples.size() * 2);
    std::string s = "RIFF";
    s.reserve (44 + bytes);
    put (s, 36 + bytes, 4);
    s += "WAVEfmt ";
    put (s, 16, 4); put (s, 1, 2); put (s, 1, 2);
    put (s, static_cast<std::uint32_t> (sampleRate), 4); put (s, static_cast<std::uint32_t> (sampleRate) * 2, 4);
    put (s, 2, 2); put (s, 16, 2);
    s += "data";
    put (s, bytes, 4);
    for (const auto v : samples)
        put (s, static_cast<std::uint32_t> (static_cast<std::uint16_t> (static_cast<std::int16_t> (std::lround (std::clamp (v, -1.0f, 1.0f) * 32767.0f)))), 2);
    return s;
}

core::Result fromWav (const std::string& b, std::vector<float>& samples, double& sampleRate)
{
    const auto bad = [] { return core::Result::fail ("Not a 16-bit WAV"); };
    if (b.size() < 12 || b.compare (0, 4, "RIFF") != 0 || b.compare (8, 4, "WAVE") != 0)
        return bad();
    std::uint32_t channels = 0, rate = 0;
    for (std::size_t at = 12; at + 8 <= b.size();)
    {
        const auto length = static_cast<std::size_t> (get (b, at + 4, 4));
        const auto body = at + 8;
        const auto there = std::min (length, b.size() - body);   // a program that streams may write a length of its own
        if (b.compare (at, 4, "fmt ") == 0 && there >= 16)
        {
            const auto format = get (b, body, 2);
            channels = get (b, body + 2, 2);
            rate = get (b, body + 4, 4);
            if ((format != 1 && format != 0xfffe) || get (b, body + 14, 2) != 16 || channels == 0 || channels > 8 || rate < 4000 || rate > 384000)
                return bad();
        }
        if (b.compare (at, 4, "data") == 0)
        {
            if (channels == 0) return bad();
            samples.assign (there / (2 * channels), 0.0f);
            for (std::size_t i = 0; i < samples.size(); ++i)
                for (std::uint32_t c = 0; c < channels; ++c)
                    samples[i] += static_cast<float> (static_cast<std::int16_t> (get (b, body + 2 * (i * channels + c), 2))) / (32768.0f * static_cast<float> (channels));
            sampleRate = rate;
            return core::Result::ok();
        }
        at = body + there + (there & 1);
    }
    return bad();
}

std::string asMusician (const std::string& heard)
{
    const auto isLetter = [] (char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    const auto startsAt = [&heard] (std::size_t at, const char* word) { return heard.compare (at, std::char_traits<char>::length (word), word) == 0; };
    const std::array marks { "。", "，", "！", "？", ".", ",", "!", "?", " " };
    const auto isEnd = [&] (std::size_t at) { return at >= heard.size() || std::any_of (marks.begin(), marks.end(), [&] (const char* m) { return startsAt (at, m); }); };

    for (const std::string wrong : { "大家庭", "大家亭", "大家挺" })
        if (heard.starts_with (wrong) && std::all_of (heard.begin() + static_cast<std::ptrdiff_t> (wrong.size()), heard.end(), [&, at = wrong.size()] (char) mutable
            {
                // Only marks may follow: "大家庭的歌" is about a family.
                const bool fine = (static_cast<unsigned char> (heard[at]) & 0xc0) == 0x80 || isEnd (at);
                ++at;
                return fine;
            }))
            return "大家停" + heard.substr (wrong.size());

    std::string out;
    bool afterChord = false;   // right behind a letter A to G that stands alone, with what belongs to it
    for (std::size_t i = 0; i < heard.size();)
    {
        if (heard[i] >= 'A' && heard[i] <= 'G' && (i == 0 || ! isLetter (heard[i - 1])))
        {
            auto end = i + 1;
            if (end < heard.size() && (heard[end] == '#' || heard[end] == 'b')) ++end;
            for (const char* kind : { "maj", "min", "dim", "aug", "sus", "add", "m" })
                if (startsAt (end, kind)) { end += std::char_traits<char>::length (kind); break; }
            afterChord = end >= heard.size() || ! isLetter (heard[end]);
            out += heard.substr (i, end - i);
            i = end;
            continue;
        }
        if (afterChord)
        {
            const char* digit = startsAt (i, "七") ? "7" : startsAt (i, "九") ? "9" : startsAt (i, "六") ? "6" : nullptr;
            afterChord = false;
            if (digit != nullptr)
            {
                out += digit;
                i += 3;
                if (startsAt (i, "一") && isEnd (i + 3)) i += 3;   // a breath at the end, heard as "one"
                continue;
            }
        }
        out += heard[i++];
    }
    return out;
}

} // namespace aurora::voice
