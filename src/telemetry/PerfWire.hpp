#pragma once
// KPF1: optional performance telemetry, independent of VTR scene packets.
// Explicit little-endian u64 fields, no compiler ABI or clock synchronization.
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <cmath>
#include <optional>
#include <limits>

namespace cvperf {
enum Stage : unsigned { Pipeline, NN, MOT, SOT, Segmentation, Filter, Count };
struct Totals {
    std::uint64_t frames{}, wallCount{}, wallNs{}, gpuCount{}, gpuNs{};
    void add(double wallMs=-1, double gpuMs=-1) noexcept {
        ++frames;
        if(std::isfinite(wallMs)&&wallMs>=0&&wallMs<1e6){++wallCount;wallNs+=static_cast<std::uint64_t>(wallMs*1e6);}
        if(std::isfinite(gpuMs)&&gpuMs>=0&&gpuMs<1e6){++gpuCount;gpuNs+=static_cast<std::uint64_t>(gpuMs*1e6);}
    }
};
struct Packet {
    std::uint64_t session{}, run{}, monotonicNs{}, mask{};
    std::array<Totals,Count> stages{};
};
constexpr std::size_t Size=8+8*(4+5*Count);
using Bytes=std::array<std::uint8_t,Size>;
inline Bytes encode(const Packet& p) noexcept {
    Bytes b{'K','P','F','1',1,0,0,0}; std::size_t n=8;
    auto put=[&](std::uint64_t v){for(unsigned i=0;i<8;++i)b[n++]=static_cast<std::uint8_t>(v>>(8*i));};
    put(p.session);put(p.run);put(p.monotonicNs);put(p.mask);
    for(const auto& t:p.stages){put(t.frames);put(t.wallCount);put(t.wallNs);put(t.gpuCount);put(t.gpuNs);}
    return b;
}
inline std::optional<Packet> decode(std::span<const std::uint8_t> b) noexcept {
    if(b.size()!=Size||b[0]!='K'||b[1]!='P'||b[2]!='F'||b[3]!='1'||b[4]!=1||b[5]||b[6]||b[7])return {};
    std::size_t n=8;auto get=[&](){std::uint64_t v=0;for(unsigned i=0;i<8;++i)v|=std::uint64_t(b[n++])<<(8*i);return v;};
    Packet p;p.session=get();p.run=get();p.monotonicNs=get();p.mask=get();
    if(!p.session||!p.run||!p.monotonicNs||!p.mask||p.mask>=(1ull<<Count))return {};
    for(auto& t:p.stages){t.frames=get();t.wallCount=get();t.wallNs=get();t.gpuCount=get();t.gpuNs=get();
        if(t.wallCount>t.frames||t.gpuCount>t.frames)return {};
    }
    return p;
}
struct Rate {
    double fps=std::numeric_limits<double>::quiet_NaN();
    double wallMs=std::numeric_limits<double>::quiet_NaN();
    double gpuMs=std::numeric_limits<double>::quiet_NaN();
};
inline std::array<Rate,Count> rates(const Packet& a,const Packet& b) noexcept {
    std::array<Rate,Count> result{};
    if(a.session!=b.session||a.run!=b.run||b.monotonicNs<=a.monotonicNs)return result;
    for(unsigned i=0;i<Count;++i){
        if(!(a.mask&b.mask&(1ull<<i)))continue;
        const auto& x=a.stages[i];const auto& y=b.stages[i];
        if(y.frames<x.frames||y.wallCount<x.wallCount||y.wallNs<x.wallNs||y.gpuCount<x.gpuCount||y.gpuNs<x.gpuNs)continue;
        auto& r=result[i];r.fps=double(y.frames-x.frames)*1e9/double(b.monotonicNs-a.monotonicNs);
        if(y.wallCount>x.wallCount)r.wallMs=double(y.wallNs-x.wallNs)/double(y.wallCount-x.wallCount)/1e6;
        if(y.gpuCount>x.gpuCount)r.gpuMs=double(y.gpuNs-x.gpuNs)/double(y.gpuCount-x.gpuCount)/1e6;
    }
    return result;
}
}
