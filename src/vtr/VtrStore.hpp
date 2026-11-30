#pragma once
#include "vtr/VtrWire.hpp"
#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace reg::vtr {
using FramePtr=std::shared_ptr<const Frame>;
enum class StoreResult { Inserted, Replaced, Duplicate, Invalid, Oversize, Augmented, Missing };
// Bound retained scene resources by bytes AND frame count. External shared
// references held by display/analytics are outside this store's budget.
class FrameStore {
public:
    explicit FrameStore(Catalog catalog,std::uint64_t session,
                        std::size_t maxFrames=128,std::size_t maxBytes=64U*1024U*1024U,
                        std::size_t maxRasterBytes=64U*1024U*1024U)
        :catalog_(std::move(catalog)),session_(session),maxFrames_(maxFrames),maxBytes_(maxBytes),maxRasterBytes_(maxRasterBytes) {
        if(!session_||!maxFrames_||!maxBytes_)throw std::invalid_argument("invalid VTR store limits");
    }
    static std::size_t ownedBytes(const Frame& f) noexcept {
        // Estimate owned capacity, not allocator bookkeeping or shared_ptr overhead.
        // On untrusted direct input saturate additions at SIZE_MAX.
        std::size_t n=sizeof(Frame);
        const auto add=[&](std::size_t count,std::size_t element) {
            const auto max=std::numeric_limits<std::size_t>::max();
            if(count>(max-n)/element)n=max;else n+=count*element;
        };
        add(f.scene.items.capacity(),sizeof(SceneItem));
        add(f.observations.capacity(),sizeof(Observation));
        for(const auto& item:f.scene.items) {
            if(const auto* b=std::get_if<SceneBox>(&item.geometry))add(b->label.capacity(),1);
            else if(const auto* p=std::get_if<ScenePath>(&item.geometry))add(p->points.capacity(),sizeof(ScenePoint));
            else if(const auto* t=std::get_if<SceneText>(&item.geometry))add(t->text.capacity(),1);
            else if(const auto* r=std::get_if<SceneRaster>(&item.geometry))add(r->samples.capacity(),1);
        }
        return n;
    }
    StoreResult insert(Frame f,FramePtr* accepted=nullptr) {
        if(accepted)accepted->reset();
        if(f.sessionId!=session_||!validateFrame(f,catalog_))return StoreResult::Invalid;
        const auto cost=ownedBytes(f);
        if(cost>maxBytes_)return StoreResult::Oversize;
        std::scoped_lock lock(mutex_);
        const auto found=std::find_if(entries_.begin(),entries_.end(),
            [&](const Entry& e){return e.frame->scene.key==f.scene.key;});
        const bool replacing=found!=entries_.end();
        if(replacing) {
            const auto delta=f.sequence-found->frame->sequence;
            if(!delta||delta>=0x80000000U)return StoreResult::Duplicate;
        }
        auto ptr=std::make_shared<const Frame>(std::move(f));
        if(replacing){bytes_-=found->bytes;rasterBytes_-=found->rasterBytes;entries_.erase(found);}
        // A newer same-key snapshot counts as newest accepted; old snapshots
        // held by clients are immutable and may remain alive outside the store.
        while(entries_.size()>=maxFrames_||cost>maxBytes_-bytes_) {
            bytes_-=entries_.front().bytes;rasterBytes_-=entries_.front().rasterBytes;entries_.pop_front();++evictions_;
        }
        entries_.push_back({ptr,cost});bytes_+=cost;
        if(accepted)*accepted=std::move(ptr);
        return replacing?StoreResult::Replaced:StoreResult::Inserted;
    }
    // Optional bytes have an independent budget; attaching never evicts
    // essential frames. Do not resurrect a frame already taken by Exact Sync.
    StoreResult attachRaster(const Frame& raster,FramePtr* accepted=nullptr){
        if(accepted)accepted->reset();
        if(raster.sessionId!=session_||!wire::rasterOnly(raster)||!validateFrame(raster,catalog_))return StoreResult::Invalid;
        std::scoped_lock lock(mutex_);
        const auto it=std::find_if(entries_.begin(),entries_.end(),[&](const Entry& e){return e.frame->scene.key==raster.scene.key;});
        if(it==entries_.end())return StoreResult::Missing;
        const auto& core=*it->frame;
        if(core.sequence!=raster.sequence||core.scene.catalogHash!=raster.scene.catalogHash||
           core.scene.width!=raster.scene.width||core.scene.height!=raster.scene.height||
           core.cvBeginNs!=raster.cvBeginNs||core.cvEndNs!=raster.cvEndNs)return StoreResult::Invalid;
        if(it->augmented||wire::hasRaster(core))return StoreResult::Duplicate;
        if(raster.scene.items.size()>kSceneMaxItems-core.scene.items.size())return StoreResult::Invalid;
        const auto estimated=ownedBytes(raster);
        if(estimated>maxRasterBytes_)return StoreResult::Oversize;
        Frame full=core;
        full.scene.items.insert(full.scene.items.end(),raster.scene.items.begin(),raster.scene.items.end());
        if(!validateFrame(full,catalog_))return StoreResult::Invalid;
        const auto cost=ownedBytes(full);
        if(cost>maxRasterBytes_)return StoreResult::Oversize;
        // An RTSP probe may discard early RGB frames while VTR already
        // arrives. These unmatched cores must not pin all optional memory
        // forever. Reclaim optional snapshots of older accepted cores only;
        // keep every essential snapshot, and never evict a newer raster for
        // a late older batch. External immutable snapshots remain valid.
        if(cost>maxRasterBytes_-rasterBytes_){
            auto available=maxRasterBytes_-rasterBytes_;
            for(auto old=entries_.begin();old!=it;++old)available+=old->rasterBytes;
            if(cost>available)return StoreResult::Oversize;
            for(auto old=entries_.begin();old!=it&&cost>maxRasterBytes_-rasterBytes_;++old){
                if(!old->augmented)continue;
                rasterBytes_-=old->rasterBytes;old->rasterBytes=0;
                old->augmented.reset();++rasterEvictions_;
            }
        }
        it->augmented=std::make_shared<const Frame>(std::move(full));
        it->rasterBytes=cost;rasterBytes_+=cost;
        if(accepted)*accepted=it->augmented;
        return StoreResult::Augmented;
    }
    FramePtr find(media::FrameKey key) const {
        std::scoped_lock lock(mutex_);
        const auto it=std::find_if(entries_.begin(),entries_.end(),
            [&](const Entry& e){return e.frame->scene.key==key;});
        return it==entries_.end()?FramePtr{}:(it->augmented?it->augmented:it->frame);
    }
    FramePtr take(media::FrameKey key) {
        std::scoped_lock lock(mutex_);
        const auto it=std::find_if(entries_.begin(),entries_.end(),
            [&](const Entry& e){return e.frame->scene.key==key;});
        if(it==entries_.end())return {};
        auto frame=it->augmented?it->augmented:it->frame;bytes_-=it->bytes;rasterBytes_-=it->rasterBytes;entries_.erase(it);return frame;
    }
    void clear(){std::scoped_lock lock(mutex_);entries_.clear();bytes_=0;rasterBytes_=0;}
    void eraseEpoch(std::uint64_t epoch){
        std::scoped_lock lock(mutex_);
        std::erase_if(entries_,[&](const Entry& e){
            if(e.frame->scene.key.streamEpoch!=epoch)return false;
            bytes_-=e.bytes;rasterBytes_-=e.rasterBytes;return true;
        });
    }
    std::size_t bytes() const {std::scoped_lock lock(mutex_);return bytes_+rasterBytes_;}
    std::size_t size() const {std::scoped_lock lock(mutex_);return entries_.size();}
    std::uint64_t evictions() const {std::scoped_lock lock(mutex_);return evictions_;}
    std::uint64_t rasterEvictions() const {std::scoped_lock lock(mutex_);return rasterEvictions_;}
private:
    struct Entry {FramePtr frame;std::size_t bytes;FramePtr augmented{};std::size_t rasterBytes{};};
    Catalog catalog_;std::uint64_t session_{};
    std::size_t maxFrames_,maxBytes_,bytes_{},maxRasterBytes_,rasterBytes_{};
    std::uint64_t evictions_{},rasterEvictions_{};
    mutable std::mutex mutex_;
    std::deque<Entry> entries_;
};
} // namespace reg::vtr
