#pragma once
#include "telemetry/PerfWire.hpp"
#include "platform/UdpSocket.hpp"
#include <chrono>
#include <mutex>
#include <thread>
#include <iostream>

namespace reg::telemetry {
struct PerfSnapshot {
    std::uint64_t run{},mask{},senderNs{};
    std::array<cvperf::Rate,cvperf::Count> stages{};
    std::chrono::steady_clock::time_point received{};
    bool fresh(std::chrono::steady_clock::time_point now) const noexcept {
        return run&&now>=received&&now-received<=std::chrono::seconds(2);
    }
};
class PerfReceiver {
public:
    PerfReceiver(std::string_view bind,std::uint16_t port,std::uint64_t session)
        : socket_(bind,port,100),session_(session),
          thread_([this](std::stop_token stop){run(stop);}) {}
    PerfSnapshot snapshot() const {
        std::scoped_lock lock(mutex_);return state_;
    }
private:
    void run(std::stop_token stop) noexcept {
        std::optional<cvperf::Packet> previous;
        std::uint64_t retired=0;
        try{
            std::array<std::uint8_t,2048> bytes{};
            while(!stop.stop_requested()){
                const auto size=socket_.receive(bytes);
                const auto p=cvperf::decode(std::span<const std::uint8_t>(bytes.data(),size));
                if(!p||p->session!=session_||p->run==retired)continue;
                if(previous&&p->run==previous->run&&p->monotonicNs<=previous->monotonicNs)continue;
                const auto now=std::chrono::steady_clock::now();
                PerfSnapshot next;
                next.run=p->run;next.mask=p->mask;next.senderNs=p->monotonicNs;next.received=now;
                if(previous&&p->run==previous->run)
                    next.stages=cvperf::rates(*previous,*p);
                else if(previous)retired=previous->run;
                previous=p;
                std::scoped_lock lock(mutex_);state_=next;
            }
        }catch(const std::exception& e){std::cerr<<"Performance UDP stopped: "<<e.what()<<'\n';}
    }
    platform::UdpSocket socket_;
    const std::uint64_t session_;
    mutable std::mutex mutex_;
    PerfSnapshot state_;
    std::jthread thread_; // destroyed/joined before socket
};
}
