#pragma once

#include "media/GtSei.hpp"
#include "media/H264AuSei.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <utility>

namespace reg::media {

// The compressed AU and decoded AVFrame share immutable packet-level parts.
// Frame-dimension-specific bbox validation belongs to VideoFrame, not this AU.
// A separately decoded result can be published through this lifetime-scoped
// slot without relying on an evictable global FrameKey cache. Only the worker
// writes; render and decoder threads may read concurrently.
struct GtDecodedBundle;
struct GtMapResultSlot {
    std::atomic<std::shared_ptr<const GtDecodedBundle>> ready{};
};

struct FrameGtParts final {
    std::optional<SourceFrameIdentity> source;
    GtMetadata bbox;
    GtMapMetadata sky{};
    GtMapMetadata depth{};
    std::shared_ptr<GtMapResultSlot> decodedMaps;
    std::uint32_t unknownSei{};
    std::uint32_t identicalDuplicates{};
    std::uint32_t conflictingFields{};
    FrameGtParts() { sky.kind=GtMapKind::Sky;depth.kind=GtMapKind::Depth; }
    bool malformedAu{};
    bool oversizedAu{};
};

// Owns all compressed metadata before hardware decode can lose SEI side data.
inline std::shared_ptr<const FrameGtParts> makeGtParts(H264AuSei au) {
    FrameGtParts result;
    result.unknownSei=au.unknownUuidMessages;
    result.identicalDuplicates=au.byteIdenticalDuplicates;
    result.malformedAu=au.malformed;
    result.oversizedAu=au.oversized;
    for (bool c:au.conflicts) if (c) ++result.conflictingFields;
    if (au.malformed || au.oversized) return std::make_shared<const FrameGtParts>(std::move(result));
    if (au.get(AuSeiKind::Rgf1)) {
        const auto& payload=*au.get(AuSeiKind::Rgf1);
        if (payload.size()==kFrameIdentityPayloadSize)
            result.source=decodeFrameIdentityPayload(payload);
    }
    if (au.get(AuSeiKind::Kgt1)) {
        const auto& payload=*au.get(AuSeiKind::Kgt1);
        result.bbox=parseGtJson(payload);
    }
    if (au.get(AuSeiKind::Ksm1)) {
        result.sky=parseGtMapBinary(*au.get(AuSeiKind::Ksm1),
                                     GtMapKind::Sky);
    }
    if (au.get(AuSeiKind::Kdm1)) {
        result.depth=parseGtMapBinary(*au.get(AuSeiKind::Kdm1),
                                       GtMapKind::Depth);
    }
    if (au.conflicts[1]) result.bbox.status=GtStatus::ParseError;
    if (au.conflicts[2]) result.sky.status=GtMapStatus::Invalid;
    if (au.conflicts[3]) result.depth.status=GtMapStatus::Invalid;
    if (au.conflicts[0]) result.source.reset();
    validateGtMapForFrame(result.sky,result.source);
    validateGtMapForFrame(result.depth,result.source);
    if(result.source && (result.sky.status==GtMapStatus::Encoded ||
                          result.depth.status==GtMapStatus::Encoded))
        result.decodedMaps=std::make_shared<GtMapResultSlot>();
    return std::make_shared<const FrameGtParts>(std::move(result));
}

// Pending entries are decoder-thread-owned; stats() is safe on observer threads.
// Never pop "next" metadata on frame
// output; HEVC/H264 reordering makes FIFO and latest-frame joins unsafe.
class GtPtsAssociation final {
public:
    using Clock=std::chrono::steady_clock;
    struct Stats {
        std::uint64_t inserted{}, matched{}, missingPts{}, misses{},
                      duplicatePts{}, conflictingPts{}, ageEvicted{},
                      sizeEvicted{}, resets{}, verifiedMatches{}, identityMismatch{},
                      bestEffort{}, bestEffortRejected{}, conflictRejected{};
    };

    void reset() noexcept {
        entries_.clear();
        bytes_=0;
        sourceEpoch_.reset();
        stats_.resets.fetch_add(1,std::memory_order_relaxed);
    }
    // Caller supplies packet.pts from the actual *complete* compressed AU.
    // Null/invalid PTS cannot be joined safely to a decoded video image.
    void remember(std::int64_t pts,
                  std::shared_ptr<const FrameGtParts> gt,
                  std::size_t packetGtBytes,
                  Clock::time_point now=Clock::now()) {
        prune(now);
        if (pts==std::numeric_limits<std::int64_t>::min() || !gt) {
            stats_.missingPts.fetch_add(1,std::memory_order_relaxed); return;
        }
        if (gt->source) {
            const auto epoch=gt->source->key.streamEpoch;
            if (sourceEpoch_ && *sourceEpoch_!=epoch) reset();
            sourceEpoch_=epoch;
        }
        if (packetGtBytes>kMaxPendingBytes) {stats_.sizeEvicted.fetch_add(1,std::memory_order_relaxed);return;}
        if (auto it=entries_.find(pts);it!=entries_.end()) {
            // A PTS collision cannot be resolved by packet arrival order.
            stats_.duplicatePts.fetch_add(1,std::memory_order_relaxed);
            // Matching identity and packet size DO NOT prove byte identity:
            // conflicting same-PTS payloads would otherwise silently join.
            // Only the same immutable owned object can be repeated safely.
            if (it->second.gt == gt && !it->second.conflict) return;
            it->second.conflict=true;
            stats_.conflictingPts.fetch_add(1,std::memory_order_relaxed);
            return;
        }
        entries_.emplace(pts, Entry{std::move(gt),now,packetGtBytes,false});
        bytes_+=packetGtBytes;
        stats_.inserted.fetch_add(1,std::memory_order_relaxed);
        prune(now);
    }
    // Exact frame.pts; best_effort_timestamp is only a lookup candidate when
    // independently decoded RGF1 confirms the FrameKey. No DTS/FIFO join.
    [[nodiscard]] std::shared_ptr<const FrameGtParts> take(
        std::int64_t presentationPts,
        Clock::time_point now=Clock::now(),
        std::optional<FrameKey> decodedKey=std::nullopt,
        bool usedBestEffort=false) {
        prune(now);
        if (usedBestEffort) stats_.bestEffort.fetch_add(1,std::memory_order_relaxed);
        if (presentationPts==std::numeric_limits<std::int64_t>::min()) {
            stats_.missingPts.fetch_add(1,std::memory_order_relaxed);return {};
        }
        if (usedBestEffort && !decodedKey) {
            stats_.bestEffortRejected.fetch_add(1,std::memory_order_relaxed); return {};
        }
        const auto it=entries_.find(presentationPts);
        if (it==entries_.end()) {stats_.misses.fetch_add(1,std::memory_order_relaxed);return {};}
        auto found=it->second.gt;
        const bool conflict=it->second.conflict;
        bytes_-=it->second.bytes;
        entries_.erase(it);
        if (conflict) {
            stats_.conflictingPts.fetch_add(1,std::memory_order_relaxed);
            stats_.conflictRejected.fetch_add(1,std::memory_order_relaxed);
            return {};
        }
        // Never allow packet metadata to override independently decoded RGF1.
        if (decodedKey) {
            if (!found->source || found->source->key!=*decodedKey) {
                stats_.identityMismatch.fetch_add(1,std::memory_order_relaxed);
                return {};
            }
            stats_.verifiedMatches.fetch_add(1,std::memory_order_relaxed);
        }
        stats_.matched.fetch_add(1,std::memory_order_relaxed);
        return found;
    }
    // Individually monotonic process counters, not a transactional snapshot.
    [[nodiscard]] Stats stats() const noexcept {
        return Stats{
            .inserted=stats_.inserted.load(std::memory_order_relaxed),
            .matched=stats_.matched.load(std::memory_order_relaxed),
            .missingPts=stats_.missingPts.load(std::memory_order_relaxed),
            .misses=stats_.misses.load(std::memory_order_relaxed),
            .duplicatePts=stats_.duplicatePts.load(std::memory_order_relaxed),
            .conflictingPts=stats_.conflictingPts.load(std::memory_order_relaxed),
            .ageEvicted=stats_.ageEvicted.load(std::memory_order_relaxed),
            .sizeEvicted=stats_.sizeEvicted.load(std::memory_order_relaxed),
            .resets=stats_.resets.load(std::memory_order_relaxed),
            .verifiedMatches=stats_.verifiedMatches.load(std::memory_order_relaxed),
            .identityMismatch=stats_.identityMismatch.load(std::memory_order_relaxed),
            .bestEffort=stats_.bestEffort.load(std::memory_order_relaxed),
            .bestEffortRejected=stats_.bestEffortRejected.load(std::memory_order_relaxed),
            .conflictRejected=stats_.conflictRejected.load(std::memory_order_relaxed),
        };
    }
    [[nodiscard]] std::size_t pendingBytes() const noexcept {return bytes_;}
    [[nodiscard]] std::size_t pendingFrames() const noexcept {return entries_.size();}

private:
    struct Entry {
        std::shared_ptr<const FrameGtParts> gt;
        Clock::time_point inserted;
        std::size_t bytes{};
        bool conflict{};
    };
    void prune(Clock::time_point now) {
        // Age eviction is deterministic even if video PTS order changes.
        for (auto it=entries_.begin(); it!=entries_.end();) {
            if (now>=it->second.inserted &&
                now-it->second.inserted>std::chrono::seconds(2)) {
                bytes_-=it->second.bytes;
                it=entries_.erase(it);
                stats_.ageEvicted.fetch_add(1,std::memory_order_relaxed);
            } else ++it;
        }
        while ((entries_.size()>128U || bytes_>kMaxPendingBytes) &&
               !entries_.empty()) {
            auto oldest=entries_.begin();
            for (auto it=entries_.begin();it!=entries_.end();++it)
                if (it->second.inserted<oldest->second.inserted) oldest=it;
            bytes_-=oldest->second.bytes;
            entries_.erase(oldest);
            stats_.sizeEvicted.fetch_add(1,std::memory_order_relaxed);
        }
    }
    static constexpr std::size_t kMaxPendingBytes=32U*1024U*1024U;
    std::map<std::int64_t,Entry> entries_;
    std::size_t bytes_{};
    std::optional<std::uint64_t> sourceEpoch_;
    struct AtomicStats {
        std::atomic_uint64_t inserted{};
        std::atomic_uint64_t matched{};
        std::atomic_uint64_t missingPts{};
        std::atomic_uint64_t misses{};
        std::atomic_uint64_t duplicatePts{};
        std::atomic_uint64_t conflictingPts{};
        std::atomic_uint64_t ageEvicted{};
        std::atomic_uint64_t sizeEvicted{};
        std::atomic_uint64_t resets{};
        std::atomic_uint64_t verifiedMatches{};
        std::atomic_uint64_t identityMismatch{};
        std::atomic_uint64_t bestEffort{};
        std::atomic_uint64_t bestEffortRejected{};
        std::atomic_uint64_t conflictRejected{};
    } stats_;
};

} // namespace reg::media
