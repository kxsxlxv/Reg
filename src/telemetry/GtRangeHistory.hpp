#pragma once

#include "media/GtSei.hpp"
#include "telemetry/GtMatchPolicy.hpp"
#include "metadata/FrameMetadata.hpp"
#include "vtr/VtrFrame.hpp"
#include <set>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace reg::telemetry {

// A view-only best-effort join. Authoritative CV metrics must be measured on the
// originating devices; missing GT frames are never interpreted as missed detections.
struct GtRangePoint {
    std::chrono::steady_clock::time_point time{};
    media::FrameKey frame{};
    std::uint64_t sourceTimeNs{};
    double meters{};
};

struct VtrMarkerStyle {
    std::uint16_t outputId{};
    std::string name;
    vtr::Color color;
    bool dashed{},corners{};
    vtr::IdScope scope{};
    vtr::Lifecycle lifecycle{};
    vtr::GeometryState geometry{};
    bool detector{},selected{},weak{};
};

struct GtCvMatch {
    std::chrono::steady_clock::time_point time{};
    media::FrameKey frame{};
    std::uint64_t sourceTimeNs{};
    std::uint64_t trackId{};
    std::uint16_t flags{};
    std::uint16_t classId{};
    double meters{};
    double iou{};
    float confidence{};
    std::optional<VtrMarkerStyle> vtrStyle;
    GtOverlapScores overlaps{};
    GtMatchPolicy policy{};
};

struct GtRangeTrack {
    std::string id;
    std::chrono::steady_clock::time_point latestAt{};
    double latestMeters{};
    std::deque<GtRangePoint> points;
    std::deque<GtCvMatch> matches;
};

struct GtCvDiagnostics {
    std::uint64_t gtReadyFrames{};
    std::uint64_t gtUnavailableFrames{};
    std::uint64_t joinedFrames{};
    std::uint64_t matchedTargets{};
    std::uint64_t unmatchedCvFrames{};
    std::uint64_t unmatchedCvTargets{};
    std::uint64_t expiredCvFrames{};
    std::uint64_t pendingCvFrames{};
    std::uint64_t noEligibleGtTargets{},noOverlapTargets{},belowThresholdTargets{},assignmentConflictTargets{};
    std::uint64_t excludedOutputObservations{},invalidVtrFrames{};
    std::uint64_t gtHistoryLockDrops{},cvHistoryLockDrops{};
};

class GtRangeHistory final {
public:
    using Clock = std::chrono::steady_clock;
    explicit GtRangeHistory(
        std::chrono::seconds retention = std::chrono::minutes(5))
        : retention_(retention) {}

    void clear() {
        tracks_.clear();
        pending_.clear();
        joined_.clear();joinedOrder_.clear();
        stats_ = {};
    }

    GtCvDiagnostics diagnostics() const noexcept {
        auto result = stats_;
        for (const auto& [key, frame] : pending_) {
            static_cast<void>(key);
            if (frame.cvSeen && !frame.gtSeen) ++result.pendingCvFrames;
        }
        return result;
    }

    void observeGt(const media::GtMetadata& gt, Clock::time_point when) {
        // GtMetadata must already have been validated against RGF1. Invalid,
        // absent and busy SEI do not create samples, including zero samples.
        if (gt.status != media::GtStatus::Ready) {
            ++stats_.gtUnavailableFrames;
            return;
        }
        ++stats_.gtReadyFrames;
        if(joined_.contains(gt.source.key))return;

        auto& frame = pending_[gt.source.key];
        if (frame.gtSeen)
            return;
        frame.gtSeen = true;
        frame.gtAt = when;
        if (frame.firstSeen == Clock::time_point{}) frame.firstSeen = when;
        frame.sourceTimeNs = gt.source.sourceTimeNs;

        for (const auto& object : gt.objects) {
            if (!object.visible || object.id.empty())
                continue;
            const bool hasRange = object.validRange &&
                std::isfinite(object.rangeM) && object.rangeM >= 0.0;
            if (object.validBox) {
                frame.objects.push_back(Candidate{
                    object.id, object.xyxyVideo, gt.videoWidth, gt.videoHeight,
                    hasRange, object.rangeM
                });
            }
            if (!hasRange)
                continue;
            auto& track = tracks_[object.id];
            track.id = object.id;
            // Accept nondecreasing source frame time only; old packet arrivals
            // must not rewind a live chart.
            if (!track.points.empty() && when < track.latestAt)
                continue;
            track.latestAt = when;
            track.latestMeters = object.rangeM;
            // Keep real RGF1 frame IDs for lossless frame-axis navigation.
            // Retention remains five minutes; cap at 18k samples (~60 FPS).
            // Do not synthesize measurements for absent GT frames.
            if (track.points.empty() ||
                track.points.back().frame != gt.source.key) {
                track.points.push_back(GtRangePoint{
                    when, gt.source.key, gt.source.sourceTimeNs, object.rangeM});
                if (track.points.size() > 18000U)
                    track.points.pop_front();
            }
        }

        if (frame.cvSeen)
            matchAndRemove(gt.source.key, frame);
        prune(when);
    }

    void observeCv(const metadata::FrameMetadata& cv) {
        const auto when = cv.receivedAt == Clock::time_point{}
            ? Clock::now() : cv.receivedAt;
        if(joined_.contains(cv.key))return;
        auto& frame = pending_[cv.key];
        if (frame.cvSeen)
            return;
        frame.cvSeen = true;
        if (frame.firstSeen == Clock::time_point{})
            frame.firstSeen = when;
        for(const auto& t:cv.targets)
            frame.targets.push_back({t.id,t.classId,t.flags,t.confidence,t.bbox,std::nullopt});
        if (frame.gtSeen)
            matchAndRemove(cv.key, frame);
        prune(when);
    }

    // Native VTR join; no legacy flag conversion. Independent output channels
    // may each match the same GT object, but only once per output/frame.
    void observeVtr(const vtr::Frame& cv,const vtr::Catalog& catalog) {
        if(!vtr::validateFrame(cv,catalog)){++stats_.invalidVtrFrames;return;}
        if(joined_.contains(cv.scene.key))return;
        const auto when=cv.receivedAt==Clock::time_point{}?Clock::now():cv.receivedAt;
        auto& frame=pending_[cv.scene.key];
        if(frame.cvSeen){
            const auto delta=cv.sequence-frame.sequence;
            if(!frame.native||!delta||delta>=0x80000000U)return;
        }
        frame.cvSeen=true;frame.native=true;frame.sequence=cv.sequence;
        if(frame.firstSeen==Clock::time_point{})frame.firstSeen=when;
        frame.targets.clear();
        frame.sourceWidth=cv.scene.width;frame.sourceHeight=cv.scene.height;
        for(const auto& obs:cv.observations){
            const auto& item=cv.scene.items[obs.itemIndex];
            const auto it=std::find_if(catalog.outputs.begin(),catalog.outputs.end(),
                [&](const vtr::Output& o){return o.id==item.outputId;});
            if(it->benchmark!="bbox_iou"){++stats_.excludedOutputObservations;continue;}
            const auto& box=std::get<vtr::SceneBox>(item.geometry);
            const auto w=static_cast<float>(cv.scene.width),h=static_cast<float>(cv.scene.height);
            frame.targets.push_back({obs.id,obs.classId,0,obs.confidence,
                {box.min.x/w,box.min.y/h,(box.max.x-box.min.x)/w,(box.max.y-box.min.y)/h},
                VtrMarkerStyle{it->id,it->key,it->box.stroke.color,
                    it->box.stroke.pattern=="dashed"||it->box.stroke.pattern=="dash_dot",
                    it->box.corners!="none",obs.scope,obs.lifecycle,obs.geometryState,
                    obs.detector,obs.selected,obs.weak}});
        }
        if(frame.gtSeen)matchAndRemove(cv.scene.key,frame);
        prune(when);
    }

    std::vector<GtRangeTrack> snapshot(Clock::time_point now) const {
        std::vector<GtRangeTrack> result;
        for (const auto& [id, track] : tracks_) {
            if (now >= track.latestAt &&
                now - track.latestAt <= std::chrono::seconds(6))
                result.push_back(track);
        }
        return result;
    }

    void setMinimumIou(double threshold) noexcept {
        if (std::isfinite(threshold))
            defaultPolicy_.threshold = std::clamp(threshold, 0.0, 1.0);
    }
    void setMatchPolicies(GtMatchPolicy normal,GtMatchPolicy classical) noexcept {
        defaultPolicy_=sanitizeGtMatchPolicy(normal);
        classicalPolicy_=sanitizeGtMatchPolicy(classical);
    }

private:
    struct Candidate {
        std::string id;
        std::array<double, 4> box{};
        std::uint32_t width{};
        std::uint32_t height{};
        bool hasRange{};
        double rangeM{};
    };

    struct CvCandidate {
        std::uint64_t id{};
        std::uint16_t classId{},flags{};
        float confidence{};
        metadata::NormalizedRect bbox{};
        std::optional<VtrMarkerStyle> style;
    };
    struct Pending {
        bool native{};
        std::uint32_t sequence{},sourceWidth{},sourceHeight{};
        bool gtSeen{};
        bool cvSeen{};
        Clock::time_point firstSeen{};
        Clock::time_point gtAt{};
        std::uint64_t sourceTimeNs{};
        std::vector<Candidate> objects;
        std::vector<CvCandidate> targets;
    };

    struct Pair {
        std::size_t gt{};
        std::size_t cv{};
        double score{};
        GtOverlapScores overlaps{};
        GtMatchPolicy policy{};
    };

    static GtOverlapScores overlap(const Candidate& gt,
                          const metadata::NormalizedRect& cv) noexcept {
        if (gt.width == 0 || gt.height == 0 ||
            !std::isfinite(cv.x) || !std::isfinite(cv.y) ||
            !std::isfinite(cv.width) || !std::isfinite(cv.height) ||
            cv.width <= 0 || cv.height <= 0)
            return {};
        const double ax0 = gt.box[0] / gt.width;
        const double ay0 = gt.box[1] / gt.height;
        const double ax1 = gt.box[2] / gt.width;
        const double ay1 = gt.box[3] / gt.height;
        const double bx0 = cv.x, by0 = cv.y;
        const double bx1 = bx0 + cv.width, by1 = by0 + cv.height;
        const double w = std::max(0.0, std::min(ax1, bx1) - std::max(ax0, bx0));
        const double h = std::max(0.0, std::min(ay1, by1) - std::max(ay0, by0));
        const double intersection = w * h;
        const double gtArea=(ax1-ax0)*(ay1-ay0);
        const double cvArea=static_cast<double>(cv.width)*cv.height;
        const double total=gtArea+cvArea-intersection;
        if(gtArea<=0.0||cvArea<=0.0||total<=0.0)return {};
        return {intersection/total,intersection/cvArea,intersection/gtArea};
    }

    void matchAndRemove(const media::FrameKey& key, const Pending& frame) {
        ++stats_.joinedFrames;
        std::uint64_t matched = 0;
        std::vector<Pair> pairs;
        // Stage: 0=no eligible GT, 1=disjoint, 2=below threshold, 3=eligible, 4=assigned.
        std::vector<unsigned char> stage(frame.targets.size(),0);
        for (std::size_t g = 0; g < frame.objects.size(); ++g) {
            if (!frame.objects[g].hasRange)
                continue;
            if(frame.native&&(frame.objects[g].width!=frame.sourceWidth||
                frame.objects[g].height!=frame.sourceHeight))continue;
            for (std::size_t c = 0; c < frame.targets.size(); ++c) {
                const auto& candidate=frame.targets[c];
                const bool classical=candidate.style&&candidate.style->name=="canny_detection";
                const auto policy=classical?classicalPolicy_:defaultPolicy_;
                const auto scores=overlap(frame.objects[g],candidate.bbox);
                stage[c]=std::max<unsigned char>(stage[c],1);
                if(scores.iou>0.0)stage[c]=std::max<unsigned char>(stage[c],2);
                if(scores.accepts(policy)){
                    stage[c]=3;
                    pairs.push_back(Pair{g,c,scores.score(policy.mode),scores,policy});
                }
            }
        }
        std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) {
            if(a.score!=b.score)return a.score>b.score;
            if(a.overlaps.iou!=b.overlaps.iou)return a.overlaps.iou>b.overlaps.iou;
            if(a.gt!=b.gt)return a.gt<b.gt;
            return a.cv<b.cv;
        });
        std::set<std::pair<std::uint16_t,std::size_t>> usedGt;
        std::vector<bool> usedCv(frame.targets.size(), false);
        for (const auto& pair : pairs) {
            const auto& candidate=frame.targets[pair.cv];
            const auto group=candidate.style?candidate.style->outputId:std::uint16_t{};
            if (usedGt.contains({group,pair.gt}) || usedCv[pair.cv])
                continue;
            usedGt.emplace(group,pair.gt);
            usedCv[pair.cv] = true;
            stage[pair.cv]=4;
            ++matched;
            const auto& gt = frame.objects[pair.gt];
            const auto& cv = frame.targets[pair.cv];
            auto it = tracks_.find(gt.id);
            if (it == tracks_.end())
                continue;
            // A matched marker is a GT measurement at the exact source FrameKey.
            it->second.matches.push_back(GtCvMatch{
                frame.gtAt, key, frame.sourceTimeNs, cv.id, cv.flags,
                cv.classId, gt.rangeM, pair.overlaps.iou, cv.confidence,cv.style,pair.overlaps,pair.policy});
            if (it->second.matches.size() > 6000U)
                it->second.matches.pop_front();
        }
        for(const auto s:stage){
            switch(s){
            case 0: ++stats_.noEligibleGtTargets;break;
            case 1: ++stats_.noOverlapTargets;break;
            case 2: ++stats_.belowThresholdTargets;break;
            case 3: ++stats_.assignmentConflictTargets;break;
            default:break;
            }
        }
        stats_.matchedTargets += matched;
        const auto total = static_cast<std::uint64_t>(frame.targets.size());
        if (total > matched) {
            ++stats_.unmatchedCvFrames;
            stats_.unmatchedCvTargets += total - matched;
        }
        pending_.erase(key);
        joined_.insert(key);joinedOrder_.push_back(key);
        if(joinedOrder_.size()>4096){joined_.erase(joinedOrder_.front());joinedOrder_.pop_front();}
    }

    void prune(Clock::time_point now) {
        const auto earliest = now - retention_;
        for (auto it = tracks_.begin(); it != tracks_.end();) {
            auto& track = it->second;
            while (!track.points.empty() && track.points.front().time < earliest)
                track.points.pop_front();
            while (!track.matches.empty() && track.matches.front().time < earliest)
                track.matches.pop_front();
            if (track.latestAt < earliest)
                it = tracks_.erase(it);
            else
                ++it;
        }
        for (auto it = pending_.begin(); it != pending_.end();) {
            if (now >= it->second.firstSeen &&
                now - it->second.firstSeen > std::chrono::seconds(3)) {
                if (it->second.cvSeen && !it->second.gtSeen)
                    ++stats_.expiredCvFrames;
                it = pending_.erase(it);
            } else
                ++it;
        }
        // Bounded even with a stream of CV-only frames.
        while (pending_.size() > 256) {
            const auto oldest = std::min_element(
                pending_.begin(), pending_.end(),
                [](const auto& a, const auto& b) {
                    return a.second.firstSeen < b.second.firstSeen;
                });
            if (oldest->second.cvSeen && !oldest->second.gtSeen)
                ++stats_.expiredCvFrames;
            pending_.erase(oldest);
        }
    }

    GtCvDiagnostics stats_{};
    std::chrono::seconds retention_;
    GtMatchPolicy defaultPolicy_{};
    GtMatchPolicy classicalPolicy_{GtMatchMode::AnyOverlap,0.30};
    std::map<std::string, GtRangeTrack> tracks_;
    std::map<media::FrameKey, Pending> pending_;
    std::set<media::FrameKey> joined_;
    std::deque<media::FrameKey> joinedOrder_;
};

} // namespace reg::telemetry
