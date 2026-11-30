#pragma once
#include "vtr/VtrWire.hpp"
#include <deque>
#include <chrono>

namespace reg::vtr {
struct ReceiverStats {
    std::uint64_t invalid{},foreignSession{},duplicate{},conflict{},expired{},evicted{},completed{},datagrams{};
    std::uint64_t rasterDatagrams{},rasterCompleted{},rasterExpired{},rasterEvicted{},rasterRejected{},rasterAttached{};
};
// Single-threaded per stream; one explicitly selected sender session.
// No arrival-time frame matching, no partial frame publication.
class Receiver {
public:
    using Clock=std::chrono::steady_clock;
    static constexpr std::size_t maxPending=4,maxBytes=32U*1024U*1024U;
    static constexpr auto deadline=std::chrono::milliseconds(150);
    explicit Receiver(Catalog catalog,std::uint64_t session,wire::Channel channel=wire::Channel::Core):catalog_(std::move(catalog)),session_(session),channel_(channel){}
    std::optional<Frame> ingest(std::span<const std::uint8_t>,Clock::time_point now=Clock::now());
    void expire(Clock::time_point now=Clock::now());
    void reset(Catalog catalog,std::uint64_t session);
    const ReceiverStats& stats() const noexcept{return stats_;}
    std::size_t pendingBytes() const noexcept{return bytes_;}
private:
    struct Pending {
        wire::Identity id;
        Clock::time_point started;
        wire::Bytes data;
        std::vector<bool> got;
        std::size_t count{};
    };
    void remember(wire::Identity id);
    void drop(std::deque<Pending>::iterator it);
    Catalog catalog_;std::uint64_t session_{};
    wire::Channel channel_{};
    std::size_t bytes_{};
    std::deque<Pending> pending_;
    std::deque<wire::Identity> recent_;
    ReceiverStats stats_{};
};
} // namespace reg::vtr
