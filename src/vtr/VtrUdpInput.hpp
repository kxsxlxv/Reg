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
        :socket_(bindAddress,port,timeoutMs),receiver_(catalog,session),rasterReceiver_(catalog,session,wire::Channel::Raster),
         store_(std::move(catalog),session){}
    std::uint16_t localPort() const{return socket_.localPort();}
    std::optional<StoreResult> poll(FramePtr* accepted=nullptr){
        if(accepted)accepted->reset();
        auto n=socket_.receive(buffer_);
        auto now=Receiver::Clock::now();
        receiver_.expire(now);rasterReceiver_.expire(now);
        while(!early_.empty()&&now-early_.front().receivedAt>=Receiver::deadline){
            earlyBytes_-=FrameStore::ownedBytes(early_.front());early_.pop_front();++earlyExpired_;
        }
        std::optional<StoreResult> result;
        if(n){
            const auto bytes=std::span<const std::uint8_t>(buffer_.data(),n);
            const bool raster=n>=4&&bytes[0]=='V'&&bytes[1]=='T'&&bytes[2]=='A'&&bytes[3]=='1';
            auto frame=raster?rasterReceiver_.ingest(bytes,now):receiver_.ingest(bytes,now);
            if(frame&&raster){
                const auto status=store_.attachRaster(*frame,accepted);
                if(status==StoreResult::Augmented){++attached_;result=status;}
                else if(status==StoreResult::Missing){
                    const auto cost=FrameStore::ownedBytes(*frame);
                    if(cost<=earlyLimit){
                        while(!early_.empty()&&(early_.size()>=4||cost>earlyLimit-earlyBytes_)){
                            earlyBytes_-=FrameStore::ownedBytes(early_.front());early_.pop_front();++earlyEvicted_;
                        }
                        earlyBytes_+=cost;early_.push_back(std::move(*frame));
                    }else ++rasterRejected_;
                }else ++rasterRejected_;
            }else if(frame){
                const auto key=frame->scene.key;const auto sequence=frame->sequence;
                result=store_.insert(std::move(*frame),accepted);
                if(*result==StoreResult::Inserted||*result==StoreResult::Replaced){
                    for(auto it=early_.begin();it!=early_.end();){
                        if(it->scene.key==key&&it->sequence==sequence){
                            FramePtr augmented;
                            if(store_.attachRaster(*it,&augmented)==StoreResult::Augmented){
                                ++attached_;if(accepted)*accepted=std::move(augmented);
                            }else ++rasterRejected_;
                            earlyBytes_-=FrameStore::ownedBytes(*it);it=early_.erase(it);
                        }else ++it;
                    }
                }
            }
        }
        {std::scoped_lock lock(statsMutex_);statsSnapshot_=receiver_.stats();
            const auto& s=rasterReceiver_.stats();statsSnapshot_.rasterDatagrams=s.datagrams;
            statsSnapshot_.rasterCompleted=s.completed;statsSnapshot_.rasterExpired=s.expired+earlyExpired_;
            statsSnapshot_.rasterEvicted=s.evicted+earlyEvicted_+store_.rasterEvictions();statsSnapshot_.rasterRejected=s.invalid+s.conflict+s.foreignSession+rasterRejected_;
            statsSnapshot_.rasterAttached=attached_;
        }
        return result;
    }
    FrameStore& store() noexcept{return store_;}
    ReceiverStats stats() const {std::scoped_lock lock(statsMutex_);return statsSnapshot_;}
private:
    platform::UdpSocket socket_;
    Receiver receiver_,rasterReceiver_;
    static constexpr std::size_t earlyLimit=32U*1024U*1024U;
    std::deque<Frame> early_;
    std::size_t earlyBytes_{};
    std::uint64_t earlyExpired_{},earlyEvicted_{},rasterRejected_{},attached_{};
    FrameStore store_;
    mutable std::mutex statsMutex_;
    ReceiverStats statsSnapshot_{};
    std::array<std::uint8_t,65536> buffer_{};
};
} // namespace reg::vtr
