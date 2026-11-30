#include "vtr/VtrReceiver.hpp"
#include <algorithm>
#include <utility>

namespace reg::vtr {
void Receiver::remember(wire::Identity id){
    if(recent_.size()==128)recent_.pop_front();
    recent_.push_back(id);
}
void Receiver::drop(std::deque<Pending>::iterator it){
    remember(it->id);bytes_-=it->data.size();pending_.erase(it);
}
void Receiver::expire(Clock::time_point now){
    // deque erase invalidates iterators: restart from front after each erase.
    for(auto it=pending_.begin();it!=pending_.end();){
        if(now>=it->started&&now-it->started>=deadline){++stats_.expired;drop(it);it=pending_.begin();}
        else ++it;
    }
}
void Receiver::reset(Catalog catalog,std::uint64_t session){
    catalog_=std::move(catalog);session_=session;pending_.clear();recent_.clear();bytes_=0;stats_={};
}
std::optional<Frame> Receiver::ingest(std::span<const std::uint8_t> bytes,Clock::time_point now){
    expire(now);
    ++stats_.datagrams;
    const auto f=wire::decodeFragment(bytes);
    if(!f||f->channel!=channel_){++stats_.invalid;return std::nullopt;}
    if(f->identity.session!=session_){++stats_.foreignSession;return std::nullopt;}
    if(std::find(recent_.begin(),recent_.end(),f->identity)!=recent_.end()){
        ++stats_.duplicate;return std::nullopt;
    }
    auto it=std::find_if(pending_.begin(),pending_.end(),[&](const Pending& p){return p.id==f->identity;});
    if(it==pending_.end()){
        while(pending_.size()>=maxPending||f->total>maxBytes-bytes_){
            ++stats_.evicted;drop(pending_.begin());
        }
        pending_.push_back({f->identity,now,wire::Bytes(f->total),std::vector<bool>(f->count,false),0});
        bytes_+=f->total;it=std::prev(pending_.end());
    }
    if(it->data.size()!=f->total||it->got.size()!=f->count){
        ++stats_.conflict;drop(it);return std::nullopt;
    }
    auto destination=it->data.begin()+static_cast<std::ptrdiff_t>(std::size_t(f->index)*wire::kChunkBytes);
    if(it->got[f->index]){
        if(!std::equal(f->payload.begin(),f->payload.end(),destination)){++stats_.conflict;drop(it);}
        else ++stats_.duplicate;
        return std::nullopt;
    }
    std::copy(f->payload.begin(),f->payload.end(),destination);
    it->got[f->index]=true;
    if(++it->count!=it->got.size())return std::nullopt;
    auto frame=wire::decode(it->data,catalog_);
    const auto id=it->id;
    drop(it);
    if(!frame||frame->sessionId!=id.session||frame->scene.key!=id.key||frame->sequence!=id.sequence){
        ++stats_.invalid;return std::nullopt;
    }
    if(channel_==wire::Channel::Raster&&!wire::rasterOnly(*frame)){++stats_.invalid;return std::nullopt;}
    frame->receivedAt=now;++stats_.completed;return frame;
}
} // namespace reg::vtr
