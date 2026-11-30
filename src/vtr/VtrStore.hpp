#pragma once
#include "vtr/VtrFrame.hpp"
#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace reg::vtr {
using FramePtr=std::shared_ptr<const Frame>;
enum class StoreResult { Inserted, Replaced, Duplicate, Invalid, Oversize };
// Bound retained scene resources by bytes AND frame count. External shared
// references held by display/analytics are outside this store's budget.
class FrameStore {
public:
    explicit FrameStore(Catalog catalog,std::uint64_t session,
                        std::size_t maxFrames=128,std::size_t maxBytes=64U*1024U*1024U)
        :catalog_(std::move(catalog)),session_(session),maxFrames_(maxFrames),maxBytes_(maxBytes) {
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
        if(replacing){bytes_-=found->bytes;entries_.erase(found);}
        // A newer same-key snapshot counts as newest accepted; old snapshots
        // held by clients are immutable and may remain alive outside the store.
        while(entries_.size()>=maxFrames_||cost>maxBytes_-bytes_) {
            bytes_-=entries_.front().bytes;entries_.pop_front();++evictions_;
        }
        entries_.push_back({ptr,cost});bytes_+=cost;
        if(accepted)*accepted=std::move(ptr);
        return replacing?StoreResult::Replaced:StoreResult::Inserted;
    }
    FramePtr find(media::FrameKey key) const {
        std::scoped_lock lock(mutex_);
        const auto it=std::find_if(entries_.begin(),entries_.end(),
            [&](const Entry& e){return e.frame->scene.key==key;});
        return it==entries_.end()?FramePtr{}:it->frame;
    }
    FramePtr take(media::FrameKey key) {
        std::scoped_lock lock(mutex_);
        const auto it=std::find_if(entries_.begin(),entries_.end(),
            [&](const Entry& e){return e.frame->scene.key==key;});
        if(it==entries_.end())return {};
        auto frame=it->frame;bytes_-=it->bytes;entries_.erase(it);return frame;
    }
    void clear(){std::scoped_lock lock(mutex_);entries_.clear();bytes_=0;}
    void eraseEpoch(std::uint64_t epoch){
        std::scoped_lock lock(mutex_);
        std::erase_if(entries_,[&](const Entry& e){
            if(e.frame->scene.key.streamEpoch!=epoch)return false;
            bytes_-=e.bytes;return true;
        });
    }
    std::size_t bytes() const {std::scoped_lock lock(mutex_);return bytes_;}
    std::size_t size() const {std::scoped_lock lock(mutex_);return entries_.size();}
    std::uint64_t evictions() const {std::scoped_lock lock(mutex_);return evictions_;}
private:
    struct Entry {FramePtr frame;std::size_t bytes;};
    Catalog catalog_;std::uint64_t session_{};
    std::size_t maxFrames_,maxBytes_,bytes_{};
    std::uint64_t evictions_{};
    mutable std::mutex mutex_;
    std::deque<Entry> entries_;
};
} // namespace reg::vtr
