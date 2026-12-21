// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/body/BodyLink.h"
#include <algorithm>
#include <cmath>

namespace aurora::body
{
namespace {
constexpr std::uint32_t magic = 0x41555242; // AURB
constexpr std::uint16_t version = 1;
constexpr std::size_t headerBytes = 20;
template<class T> void put(std::byte* p, T v) noexcept { for (std::size_t i=0;i<sizeof(T);++i) p[i]=std::byte((std::uint64_t(v)>>(i*8))&255); }
template<class T> T get(const std::byte* p) noexcept { std::uint64_t v=0; for(std::size_t i=0;i<sizeof(T);++i) v|=std::uint64_t(std::to_integer<unsigned char>(p[i]))<<(i*8); return static_cast<T>(v); }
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
bool NoteScheduler::schedule(const ScheduledNote& n) noexcept
{
    if (!std::isfinite(n.beat) || !std::isfinite(n.length) || n.beat<0 || n.length<=0 || n.pitch>127 || n.velocity>127) return false;
    return notes.push(n);
}
void NoteScheduler::cancelFuture() noexcept { notes.clear(); }
void NoteScheduler::transportChanged() noexcept { notes.clear(); }
void NoteScheduler::disconnected() noexcept { notes.clear(); fadeVoice.store(true,std::memory_order_release); }
bool NoteScheduler::popDue(double beat, ScheduledNote& out) noexcept
{
    // Preserve future head by staging it in the fixed FIFO; no allocation or locks.
    ScheduledNote n; if (!notes.pop(n)) return false;
    if (n.beat<=beat) { out=n; return true; }
    (void) notes.push(n); return false;
}
} // namespace aurora::body
