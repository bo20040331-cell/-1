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
constexpr std::uint16_t version = 1;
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
    put(out.data(), magic); put(out.data()+4, version); put(out.data()+6, static_cast<std::uint16_t>(f.header.type));
    put(out.data()+8, static_cast<std::uint32_t>(f.payload.size())); put(out.data()+12, f.header.timestamp);
    std::copy(f.payload.begin(), f.payload.end(), out.begin()+headerBytes); return out;
}
bool decode(std::span<const std::byte> bytes, Frame& out) noexcept
{
    if (bytes.size()<headerBytes || get<std::uint32_t>(bytes.data())!=magic || get<std::uint16_t>(bytes.data()+4)!=version) return false;
    const auto type=get<std::uint16_t>(bytes.data()+6);
    const auto len=get<std::uint32_t>(bytes.data()+8);
    if (type<1 || type>9 || len>maxPayloadBytes || bytes.size()!=headerBytes+len) return false;
    try { out.header={static_cast<Type>(type),len,get<std::uint64_t>(bytes.data()+12)}; out.payload.assign(bytes.begin()+headerBytes,bytes.end()); return true; }
    catch (...) { return false; }
}
std::vector<std::byte> encodePayload(const Hello& x) { if(x.token.empty()||x.token.size()>4096||x.minimumVersion>x.maximumVersion)return {}; std::vector<std::byte>b;append(b,x.minimumVersion);append(b,x.maximumVersion);append(b,(std::uint16_t)x.token.size());for(unsigned char c:x.token)b.push_back(std::byte(c));return b; }
bool decodePayload(std::span<const std::byte>b,Hello&x) noexcept { try { std::size_t p=0;std::uint16_t n=0;Hello t;if(!take(b,p,t.minimumVersion)||!take(b,p,t.maximumVersion)||!take(b,p,n)||n==0||n>4096||p+n!=b.size()||t.minimumVersion>t.maximumVersion)return false;t.token.assign(reinterpret_cast<const char*>(b.data()+p),n);x=std::move(t);return true;}catch(...){return false;} }
std::vector<std::byte> encodePayload(const Microphone&x){if(x.sampleRate<8000||x.sampleRate>384000||x.samples.size()>(maxPayloadBytes-4)/4)return {};std::vector<std::byte>b;append(b,x.sampleRate);for(float f:x.samples){if(!std::isfinite(f))return {};append(b,f);}return b;}
bool decodePayload(std::span<const std::byte>b,Microphone&x) noexcept {if(!validSamples(b))return false;try{Microphone t;t.sampleRate=get<std::uint32_t>(b.data());t.samples.reserve((b.size()-4)/4);for(std::size_t i=4;i<b.size();i+=4)t.samples.push_back(read<float>(b.data()+i));x=std::move(t);return true;}catch(...){return false;}}
std::vector<std::byte> encodePayload(const Voice&x){return encodePayload(Microphone{x.sampleRate,x.samples});}
bool decodePayload(std::span<const std::byte>b,Voice&x) noexcept {Microphone t;if(!decodePayload(b,t))return false;x={t.sampleRate,std::move(t.samples)};return true;}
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
std::vector<std::byte> encodePayload(const VersionReply&x){if(x.selectedVersion!=1)return {};std::vector<std::byte>b;append(b,x.selectedVersion);return b;}
bool decodePayload(std::span<const std::byte>b,VersionReply&x) noexcept {if(b.size()!=2)return false;x.selectedVersion=get<std::uint16_t>(b.data());return x.selectedVersion==1;}
bool NoteScheduler::schedule(const ScheduledNote& n) noexcept
{
    if (!std::isfinite(n.beat) || !std::isfinite(n.length) || n.beat<0 || n.length<=0 || n.pitch>127 || n.velocity>127) return false;
    return notes.push(n);
}
void NoteScheduler::cancelFuture() noexcept { clearRequested.store(true, std::memory_order_release); }
void NoteScheduler::transportChanged() noexcept { clearRequested.store(true, std::memory_order_release); }
void NoteScheduler::disconnected() noexcept { clearRequested.store(true, std::memory_order_release); fadeVoice.store(true,std::memory_order_release); }
bool NoteScheduler::popDue(double beat, ScheduledNote& out) noexcept
{
    if (clearRequested.exchange(false, std::memory_order_acq_rel)) { notes.clear(); pendingCount = 0; }
    ScheduledNote incoming;
    while (notes.pop(incoming))
    {
        if (pendingCount == pending.size()) { pendingDropped.fetch_add(1, std::memory_order_relaxed); continue; }
        pending[pendingCount++] = incoming;
    }
    std::size_t due = pendingCount;
    for (std::size_t i = 0; i < pendingCount; ++i)
        if (pending[i].beat <= beat && (due == pendingCount || pending[i].beat < pending[due].beat)) due = i;
    if (due == pendingCount) return false;
    out = pending[due]; pending[due] = pending[--pendingCount]; return true;
}

bool AudioBridge::pushMicrophone (const float* samples, std::size_t count) noexcept
{
    if (samples==nullptr || count==0 || count>maxBlockSamples) return false;
    double sum=0.0;
    for(std::size_t i=0;i<count;++i) { const float x=std::isfinite(samples[i])?samples[i]:0.0f; sum+=double(x)*x; }
    inRms.store(static_cast<float>(std::sqrt(sum/double(count))),std::memory_order_relaxed);
    return microphone.tryWrite([&](AudioBlock& block) noexcept { block.count=static_cast<std::uint32_t>(count); for(std::size_t i=0;i<count;++i) block.samples[i]=std::isfinite(samples[i])?samples[i]:0.0f; });
}

void AudioBridge::renderPreview (float* output, std::size_t count, double rate, double beat,
                                 double bpm, bool playing) noexcept
{
    if(output==nullptr || count==0 || !std::isfinite(rate) || rate<8000 || !std::isfinite(bpm) || bpm<=0 || !std::isfinite(beat)) return;
    const auto begin=renderSample; const double samplesPerBeat=rate*60.0/bpm;
    const double tolerance=double(count)/samplesPerBeat+1.0e-6;
    if (haveTransport && playing && (std::abs(bpm-lastBpm)>1.0e-9 || std::abs(beat-expectedBeat)>tolerance))
    { scheduler.transportChanged(); fadeTotal = std::max(1, int(rate * .008)); fadeRemaining.store(fadeTotal, std::memory_order_relaxed); fadingOut = true; }
    const bool wasPlaying = haveTransport;
    haveTransport=playing; lastBpm=bpm; expectedBeat=beat+double(count)/samplesPerBeat;
    if (wasPlaying && !playing) { scheduler.transportChanged(); if (activePitch >= 0) { fadeTotal = std::max(1, int(rate * .008)); fadeRemaining.store(fadeTotal, std::memory_order_relaxed); fadingOut = true; } }
    double sum=0.0; int fade=fadeRemaining.load(std::memory_order_relaxed);
    if(scheduler.voiceShouldFade()) { fade=std::max(1, static_cast<int>(rate*0.05)); fadeTotal=fade; fadingOut=true; scheduler.voiceStarted(); }
    for(std::size_t i=0;i<count;++i)
    {
        const double sampleBeat=beat+double(i)/samplesPerBeat;
        ScheduledNote note;
        while(playing && scheduler.popDue(sampleBeat,note))
        {
            auto slot = std::find_if(voices.begin(), voices.end(), [](const Voice& v) { return v.pitch < 0; });
            if (slot == voices.end()) { scheduler.notePendingDrop(); continue; }
            slot->pitch = note.pitch; slot->velocity = float(note.velocity) / 127.0f; slot->phase = 0.0;
            slot->start = begin + i; slot->off = slot->start + static_cast<std::uint64_t>(note.length * samplesPerBeat);
        }
        float value=0.0f;
        activePitch = -1;
        for (auto& v : voices) if (v.pitch >= 0)
        {
            const auto sample = begin + i;
            if (sample >= v.off + static_cast<std::uint64_t>(rate * .05)) { v.pitch = -1; continue; }
            const double hz = 440.0 * std::pow(2.0, (v.pitch - 69) / 12.0);
            const double attack = std::min(1.0, double(sample - v.start) / std::max(1.0, rate * .005));
            const double release = sample < v.off ? 1.0 : std::max(0.0, 1.0 - double(sample - v.off) / (rate * .05));
            value += static_cast<float>(std::sin(v.phase) * .04 * v.velocity * attack * release);
            v.phase += 6.283185307179586 * hz / rate; if (v.phase > 6.283185307179586) v.phase -= 6.283185307179586;
            activePitch = v.pitch;
        }
        if(fade>0) { value*=static_cast<float>(fade)/static_cast<float>(std::max(1,fadeTotal)); --fade; }
        output[i]=value; sum+=double(value)*value;
    }
    fadeRemaining.store(fade,std::memory_order_relaxed); renderSample+=count;
    if (fadingOut && fade==0) { activePitch=-1; for (auto& voice : voices) voice.pitch=-1; fadingOut=false; }
    outRms.store(static_cast<float>(std::sqrt(sum/double(count))),std::memory_order_relaxed);
}
} // namespace aurora::body
