#pragma once
#include "vtr/VtrReceiver.hpp"
#include "vtr/VtrStore.hpp"
#include "platform/UdpSocket.hpp"
#include <array>
#include <string_view>

namespace reg::vtr {
// Native UDP input; poll on one receiver thread, query store on other threads.
// Explicit fixed catalogue/session. No legacy protocol auto-detection.
// A full UDP-sized receive buffer makes oversized packets rejectable rather
// than treating a truncated Windows datagram as a fatal socket error.
class UdpInput {
public:
    UdpInput(std::string_view bindAddress,std::uint16_t port,Catalog catalog,
             std::uint64_t session,std::uint32_t timeoutMs=20)
        :socket_(bindAddress,port,timeoutMs),receiver_(catalog,session),
         store_(std::move(catalog),session){}
    std::uint16_t localPort() const{return socket_.localPort();}
    std::optional<StoreResult> poll(){
        auto n=socket_.receive(buffer_);
        auto now=Receiver::Clock::now();
        if(!n){receiver_.expire(now);return std::nullopt;}
        auto frame=receiver_.ingest({buffer_.data(),n},now);
        if(!frame)return std::nullopt;
        return store_.insert(std::move(*frame));
    }
    FrameStore& store() noexcept{return store_;}
    const ReceiverStats& stats() const noexcept{return receiver_.stats();}
private:
    platform::UdpSocket socket_;
    Receiver receiver_;
    FrameStore store_;
    std::array<std::uint8_t,65536> buffer_{};
};
} // namespace reg::vtr
