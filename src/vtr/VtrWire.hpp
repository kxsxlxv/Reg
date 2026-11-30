#pragma once
#include "vtr/VtrFrame.hpp"
#include <span>

namespace reg::vtr::wire {
using Bytes=std::vector<std::uint8_t>;
inline constexpr std::size_t kMaxFrameBytes=18U*1024U*1024U;
inline constexpr std::size_t kFrameHeader=76,kFragmentHeader=44,kCrcBytes=4;
inline constexpr std::size_t kMaxDatagram=1200;
inline constexpr std::size_t kChunkBytes=kMaxDatagram-kFragmentHeader-kCrcBytes;
std::uint32_t crc32c(std::span<const std::uint8_t> bytes) noexcept;
// Invalid frame/oversize encode throws invalid_argument; malformed wire returns nullopt.
Bytes encode(const Frame&,const Catalog&);
std::optional<Frame> decode(std::span<const std::uint8_t>,const Catalog&);
struct Identity {
    std::uint64_t session{};
    media::FrameKey key{};
    std::uint32_t sequence{};
    auto operator<=>(const Identity&) const = default;
};
enum class Channel : std::uint8_t { Core, Raster };
struct Fragment {
    Channel channel{};
    Identity identity;
    std::uint32_t total{};
    std::uint16_t index{},count{};
    std::span<const std::uint8_t> payload;
};
std::vector<Bytes> fragment(const Frame&,const Catalog&,Channel channel=Channel::Core);
// Core is published immediately, optional raster batch never gates it.
// Archive VTR1 remains self-contained; no change to logical frame layout.
struct Parts { Frame core,raster; };
Parts splitFrame(const Frame&);
bool rasterOnly(const Frame&) noexcept;
bool hasRaster(const Frame&) noexcept;
struct PacketParts { std::vector<Bytes> core,raster; };
PacketParts fragmentParts(const Frame&,const Catalog&);
std::optional<Fragment> decodeFragment(std::span<const std::uint8_t>);
} // namespace reg::vtr::wire
