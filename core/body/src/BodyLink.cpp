// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/body/BodyLink.h"
#include <algorithm>
#include <cmath>
#include <bit>
#include <type_traits>

namespace aurora::body
{
namespace {
constexpr std::uint32_t magic = 0x41555242; // AURB
constexpr std::size_t headerBytes = 20;
template<class T> void put(std::byte* p, T v) noexcept { for (std::size_t i=0;i<sizeof(T);++i) p[i]=std::byte((std::uint64_t(v)>>(i*8))&255); }
template<class T> T get(const std::byte* p) noexcept { std::uint64_t v=0; for(std::size_t i=0;i<sizeof(T);++i) v|=std::uint64_t(std::to_integer<unsigned char>(p[i]))<<(i*8); return static_cast<T>(v); }
template<class T> void append(std::vector<std::byte>& b,T v) { const auto n=b.size(); b.resize(n+sizeof(T)); if constexpr(std::is_floating_point_v<T>) put(b.data()+n,std::bit_cast<std::conditional_t<sizeof(T)==4,std::uint32_t,std::uint64_t>>(v)); else put(b.data()+n,v); }
template<class T> T read(const std::byte* p) noexcept { if constexpr(std::is_floating_point_v<T>) return std::bit_cast<T>(get<std::conditional_t<sizeof(T)==4,std::uint32_t,std::uint64_t>>(p)); else return get<T>(p); }
template<class T> bool take(std::span<const std::byte> b,std::size_t& at,T& v) noexcept { if(at+sizeof(T)>b.size())return false;v=read<T>(b.data()+at);at+=sizeof(T);return true; }
bool validSamples(std::span<const std::byte> b) noexcept { if(b.size()<4)return false; const auto rate=get<std::uint32_t>(b.data()); if(rate<8000||rate>384000||(b.size()-4)%4)return false; for(std::size_t i=4;i<b.size();i+=4) if(!std::isfinite(read<float>(b.data()+i)))return false; return true; }
}
std::vector<std::byte> encode(const Frame& f)
{
    if (f.payload.size() > maxPayloadBytes) return {};
    std::vector<std::byte> out(headerBytes + f.payload.size());
    put(out.data(), magic); put(out.data()+4, protocolVersion); put(out.data()+6, static_cast<std::uint16_t>(f.header.type));
    put(out.data()+8, static_cast<std::uint32_t>(f.payload.size())); put(out.data()+12, f.header.timestamp);
    std::copy(f.payload.begin(), f.payload.end(), out.begin()+headerBytes); return out;
}
bool decode(std::span<const std::byte> bytes, Frame& out) noexcept
{
    if (bytes.size()<headerBytes || get<std::uint32_t>(bytes.data())!=magic || get<std::uint16_t>(bytes.data()+4)!=protocolVersion) return false;
    const auto type=get<std::uint16_t>(bytes.data()+6);
    const auto len=get<std::uint32_t>(bytes.data()+8);
    if (type<1 || type>10 || len>maxPayloadBytes || bytes.size()!=headerBytes+len) return false;
    try { out.header={static_cast<Type>(type),len,get<std::uint64_t>(bytes.data()+12)}; out.payload.assign(bytes.begin()+headerBytes,bytes.end()); return true; }
    catch (...) { return false; }
}
std::vector<std::byte> encodePayload(const Hello& x) { if(x.token.empty()||x.token.size()>4096||x.minimumVersion>x.maximumVersion)return {}; std::vector<std::byte>b;append(b,x.minimumVersion);append(b,x.maximumVersion);append(b,(std::uint16_t)x.token.size());for(unsigned char c:x.token)b.push_back(std::byte(c));return b; }
bool decodePayload(std::span<const std::byte>b,Hello&x) noexcept { try { std::size_t p=0;std::uint16_t n=0;Hello t;if(!take(b,p,t.minimumVersion)||!take(b,p,t.maximumVersion)||!take(b,p,n)||n==0||n>4096||p+n!=b.size()||t.minimumVersion>t.maximumVersion)return false;t.token.assign(reinterpret_cast<const char*>(b.data()+p),n);x=std::move(t);return true;}catch(...){return false;} }
std::vector<std::byte> encodePayload(const Voice&x){if(x.sampleRate<8000||x.sampleRate>384000||x.samples.size()>(maxPayloadBytes-4)/4)return {};std::vector<std::byte>b;append(b,x.sampleRate);for(float f:x.samples){if(!std::isfinite(f))return {};append(b,f);}return b;}
bool decodePayload(std::span<const std::byte>b,Voice&x) noexcept {if(!validSamples(b))return false;try{Voice t;t.sampleRate=get<std::uint32_t>(b.data());t.samples.reserve((b.size()-4)/4);for(std::size_t i=4;i<b.size();i+=4)t.samples.push_back(read<float>(b.data()+i));x=std::move(t);return true;}catch(...){return false;}}
// A microphone block is its position followed by the same bytes as a voice block.
std::vector<std::byte> encodePayload(const Microphone&x){const auto sound=encodePayload(Voice{x.sampleRate,x.samples});if(sound.empty()||sound.size()+8>maxPayloadBytes)return {};std::vector<std::byte>b;b.reserve(sound.size()+8);append(b,x.position);b.insert(b.end(),sound.begin(),sound.end());return b;}
bool decodePayload(std::span<const std::byte>b,Microphone&x) noexcept {if(b.size()<12)return false;Voice t;if(!decodePayload(b.subspan(8),t))return false;x={t.sampleRate,std::move(t.samples),get<std::uint64_t>(b.data())};return true;}
std::vector<std::byte> encodePayload(const Transport&x){if(!std::isfinite(x.beat)||!std::isfinite(x.bpm)||x.beat<0||x.bpm<=0)return {};std::vector<std::byte>b;append(b,x.beat);append(b,x.bpm);b.push_back(std::byte(x.playing?1:0));return b;}
bool decodePayload(std::span<const std::byte>b,Transport&x) noexcept {if(b.size()!=17)return false;Transport t;t.beat=read<double>(b.data());t.bpm=read<double>(b.data()+8);auto p=std::to_integer<unsigned>(b[16]);if(p>1||!std::isfinite(t.beat)||t.beat<0||!std::isfinite(t.bpm)||t.bpm<=0)return false;t.playing=p!=0;x=t;return true;}
std::vector<std::byte> encodePayload(const ScheduledNote&x){if(x.track>127||x.pitch>127||x.velocity>127||!std::isfinite(x.beat)||x.beat<0||!std::isfinite(x.length)||x.length<=0)return {};std::vector<std::byte>b{std::byte(x.track),std::byte(x.pitch),std::byte(x.velocity)};append(b,x.beat);append(b,x.length);return b;}
bool decodePayload(std::span<const std::byte>b,ScheduledNote&x) noexcept {if(b.size()!=19)return false;ScheduledNote t;t.track=std::to_integer<std::uint8_t>(b[0]);t.pitch=std::to_integer<std::uint8_t>(b[1]);t.velocity=std::to_integer<std::uint8_t>(b[2]);t.beat=read<double>(b.data()+3);t.length=read<double>(b.data()+11);if(t.track>127||t.pitch>127||t.velocity>127||!std::isfinite(t.beat)||t.beat<0||!std::isfinite(t.length)||t.length<=0)return false;x=t;return true;}
std::vector<std::byte> encodePayload(const CancelFuture&){return {};}
bool decodePayload(std::span<const std::byte>b,CancelFuture&) noexcept{return b.empty();}
std::vector<std::byte> encodePayload(const State&x){if((unsigned)x.value>4)return {};return {std::byte((unsigned)x.value)};}
bool decodePayload(std::span<const std::byte>b,State&x) noexcept {if(b.size()!=1||std::to_integer<unsigned>(b[0])>4)return false;x.value=(AiState)std::to_integer<unsigned>(b[0]);return true;}
std::vector<std::byte> encodePayload(const UserSpeaking&x){return {std::byte(x.speaking?1:0)};}
bool decodePayload(std::span<const std::byte>b,UserSpeaking&x) noexcept {if(b.size()!=1||std::to_integer<unsigned>(b[0])>1)return false;x.speaking=std::to_integer<unsigned>(b[0])!=0;return true;}
std::vector<std::byte> encodePayload(const Heartbeat&x){std::vector<std::byte>b;append(b,x.sequence);return b;}
bool decodePayload(std::span<const std::byte>b,Heartbeat&x) noexcept {if(b.size()!=8)return false;x.sequence=get<std::uint64_t>(b.data());return true;}
std::vector<std::byte> encodePayload(const VersionReply&x){if(x.selectedVersion!=protocolVersion)return {};std::vector<std::byte>b;append(b,x.selectedVersion);return b;}
bool decodePayload(std::span<const std::byte>b,VersionReply&x) noexcept {if(b.size()!=2)return false;x.selectedVersion=get<std::uint16_t>(b.data());return x.selectedVersion==protocolVersion;}
std::vector<std::byte> encodePayload(const Beat&x){std::vector<std::byte>b;append(b,x.sequence);append(b,x.inputSample);append(b,x.bpm);append(b,x.confidence);append(b,x.beatInBar);append(b,x.beatsPerBar);return b;}
bool decodePayload(std::span<const std::byte>b,Beat&x) noexcept {if(b.size()!=30)return false;x={get<std::uint64_t>(b.data()),get<std::uint64_t>(b.data()+8),read<double>(b.data()+16),read<float>(b.data()+24),std::to_integer<std::uint8_t>(b[28]),std::to_integer<std::uint8_t>(b[29])};return true;}

//==============================================================================
bool NoteScheduler::schedule (const ScheduledNote& n) noexcept
{
    if (! std::isfinite (n.beat) || ! std::isfinite (n.length) || n.beat < 0 || n.length <= 0 || n.pitch > 127 || n.velocity > 127)
        return false;
    return events.push ({ false, n });
}

void NoteScheduler::cancelFuture() noexcept
{
    if (! events.push ({ true, {} }))
        cancelRequested.store (true, std::memory_order_release);   // the queue is full: drop all of it
}

void NoteScheduler::disconnected() noexcept
{
    cancelFuture();
    fadeRequested.store (true, std::memory_order_release);
}

void NoteScheduler::transportChanged() noexcept
{
    events.clear();
    pendingCount = 0;
    playedCount = 0;
}

void NoteScheduler::collect() noexcept
{
    if (cancelRequested.exchange (false, std::memory_order_acq_rel))
        transportChanged();

    const auto isIn = [] (const auto& notes, std::size_t count, const ScheduledNote& n)
    {
        return std::any_of (notes.begin(), notes.begin() + static_cast<std::ptrdiff_t> (count), [&n] (const ScheduledNote& o)
                            { return o.track == n.track && o.pitch == n.pitch && std::abs (o.beat - n.beat) < 1.0e-6; });
    };

    Event event;
    while (events.pop (event))
    {
        if (event.cancel)
            pendingCount = 0;
        else if (isIn (pending, pendingCount, event.note) || isIn (played, std::min (playedCount, played.size()), event.note))
            noteDropped();   // sent twice
        else if (pendingCount == pending.size())
            noteDropped();
        else
            pending[pendingCount++] = event.note;
    }
}

bool NoteScheduler::popDue (double beat, ScheduledNote& out) noexcept
{
    auto due = pendingCount;
    for (std::size_t i = 0; i < pendingCount; ++i)
        if (pending[i].beat <= beat && (due == pendingCount || pending[i].beat < pending[due].beat))
            due = i;

    if (due == pendingCount)
        return false;

    out = pending[due];
    played[playedCount++ % played.size()] = out;
    pending[due] = pending[--pendingCount];
    return true;
}

void NoteScheduler::dropLate (double oldestBeat) noexcept
{
    for (std::size_t i = 0; i < pendingCount;)
    {
        if (pending[i].beat < oldestBeat)
        {
            pending[i] = pending[--pendingCount];
            noteDropped();
        }
        else
        {
            ++i;
        }
    }
}

//==============================================================================
void BeatClock::publish (double beat, double bpm, bool playing) noexcept
{
    if (! std::isfinite (beat) || ! std::isfinite (bpm) || bpm <= 0.0)
        return;

    const auto s = sequence.load (std::memory_order_relaxed);
    sequence.store (s + 1, std::memory_order_seq_cst);   // odd: being written
    publishedBeat.store (beat, std::memory_order_seq_cst);
    publishedBpm.store (bpm, std::memory_order_seq_cst);
    publishedPlaying.store (playing, std::memory_order_seq_cst);
    sequence.store (s + 2, std::memory_order_seq_cst);
}

BeatClock::Position BeatClock::advance (std::size_t numSamples, double sampleRate) noexcept
{
    const auto before = sequence.load (std::memory_order_seq_cst);
    if (before != seen && (before & 1u) == 0)
    {
        const Position fresh { publishedBeat.load (std::memory_order_seq_cst), publishedBpm.load (std::memory_order_seq_cst),
                               publishedPlaying.load (std::memory_order_seq_cst) };
        if (sequence.load (std::memory_order_seq_cst) == before)
        {
            seen = before;
            const auto difference = fresh.beat - now.beat;
            const auto jumpBeats = 0.15 * fresh.bpm / 60.0;   // 150 ms: more than a late timer explains

            if (! fresh.playing || ! now.playing || std::abs (difference) > jumpBeats || std::abs (fresh.bpm - now.bpm) > 1.0e-9)
            {
                now = fresh;
                correction = 0.0;
            }
            else
            {
                correction = difference;
            }
        }
    }

    const auto position = now;
    if (now.playing && std::isfinite (sampleRate) && sampleRate > 0.0)
    {
        const auto step = static_cast<double> (numSamples) * now.bpm / (60.0 * sampleRate);
        const auto nudge = std::clamp (correction, -0.05 * step, 0.05 * step);   // at most 5 % faster or slower
        now.beat += step + nudge;
        correction -= nudge;
    }
    return position;
}

//==============================================================================
bool AudioBridge::pushMicrophone (const float* samples, std::size_t count, std::uint64_t streamPosition) noexcept
{
    if (samples == nullptr || count == 0 || count > maxBlockSamples)
        return false;

    double sum = 0.0;
    for (std::size_t i = 0; i < count; ++i)
        if (std::isfinite (samples[i]))
            sum += static_cast<double> (samples[i]) * static_cast<double> (samples[i]);
    inRms.store (static_cast<float> (std::sqrt (sum / static_cast<double> (count))), std::memory_order_relaxed);

    return microphone.tryWrite ([&] (AudioBlock& block) noexcept
    {
        block.position = streamPosition;
        block.count = static_cast<std::uint32_t> (count);
        for (std::size_t i = 0; i < count; ++i)
            block.samples[i] = std::isfinite (samples[i]) ? samples[i] : 0.0f;
    });
}

void AudioBridge::releaseAll (double rate, double seconds) noexcept
{
    const auto length = std::max<std::uint64_t> (1, static_cast<std::uint64_t> (rate * seconds));
    for (auto& tone : tones)
        if (tone.pitch >= 0 && tone.off > renderSample)
        {
            tone.off = renderSample;
            tone.end = renderSample + length;
        }
}

void AudioBridge::renderPreview (float* output, std::size_t count, double rate, double beat,
                                 double bpm, bool playing) noexcept
{
    if (output == nullptr || count == 0)
        return;

    if (! std::isfinite (rate) || rate < 8000.0 || ! std::isfinite (bpm) || bpm <= 0.0 || ! std::isfinite (beat))
    {
        std::fill_n (output, count, 0.0f);
        return;
    }

    constexpr double twoPi = 6.283185307179586;
    constexpr double attackSeconds = 0.005, releaseSeconds = 0.05, cutSeconds = 0.008;
    const auto samplesPerBeat = rate * 60.0 / bpm;
    const auto blockBeats = static_cast<double> (count) / samplesPerBeat;

    scheduler.collect();

    const bool jumped = wasPlaying && playing
                     && (std::abs (bpm - lastBpm) > 1.0e-9 || std::abs (beat - expectedBeat) > blockBeats + 1.0e-6);
    if (jumped || (wasPlaying && ! playing))
    {
        scheduler.transportChanged();
        releaseAll (rate, cutSeconds);
    }
    if (scheduler.takeFadeRequest())
        releaseAll (rate, releaseSeconds);

    if (playing)
        scheduler.dropLate (beat - 0.02 * bpm / 60.0);   // a note this late would sound wrong: better none

    wasPlaying = playing;
    lastBpm = bpm;
    expectedBeat = beat + blockBeats;

    double sum = 0.0;
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto sample = renderSample + i;
        ScheduledNote note;
        while (playing && scheduler.popDue (beat + static_cast<double> (i) / samplesPerBeat, note))
        {
            const auto free = std::find_if (tones.begin(), tones.end(), [] (const Tone& t) { return t.pitch < 0; });
            if (free == tones.end())
            {
                scheduler.noteDropped();
                continue;
            }
            const auto length = static_cast<std::uint64_t> (std::min (note.length * samplesPerBeat, rate * 60.0));
            *free = { note.pitch, static_cast<float> (note.velocity) / 127.0f, 0.0, sample, sample + length,
                      sample + length + static_cast<std::uint64_t> (rate * releaseSeconds) };
        }

        double value = 0.0;
        for (auto& tone : tones)
        {
            if (tone.pitch < 0)
                continue;
            if (sample >= tone.end)
            {
                tone.pitch = -1;
                continue;
            }
            const auto attack = std::min (1.0, static_cast<double> (sample - tone.start) / (rate * attackSeconds));
            const auto release = sample < tone.off ? 1.0
                               : static_cast<double> (tone.end - sample) / static_cast<double> (tone.end - tone.off);
            value += std::sin (tone.phase) * 0.12 * static_cast<double> (tone.velocity) * attack * release;
            tone.phase += twoPi * 440.0 * std::exp2 ((tone.pitch - 69) / 12.0) / rate;
            if (tone.phase > twoPi)
                tone.phase -= twoPi;
        }
        output[i] = static_cast<float> (value);
        sum += value * value;
    }

    renderSample += count;
    outRms.store (static_cast<float> (std::sqrt (sum / static_cast<double> (count))), std::memory_order_relaxed);
}
} // namespace aurora::body
