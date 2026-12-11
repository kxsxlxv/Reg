#pragma once

#include "diagnostics/ExactSyncDiagnostics.hpp"
#include "metadata/FrameMetadata.hpp"
#include "telemetry/GtRangeHistory.hpp"
#include "telemetry/PerfReceiver.hpp"

#include <chrono>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <memory>
#include <string>
#include <vector>

namespace reg::telemetry {

enum class Severity {
    Info,
    Warning,
    Error,
};

struct Event {
    std::chrono::steady_clock::time_point time{};
    Severity severity{Severity::Info};
    std::string message;
};

struct Counters {
    bool rtspConnected{};
    bool videoSignalPresent{};
    std::uint64_t videoFrameAgeMs{};
    bool cvSignalPresent{};
    bool cvReceiverFailed{}; // latched until process restart
    std::uint64_t cvPacketAgeMs{};
    std::optional<bool> overlayStartupFailed; // null when not configured
    std::optional<bool> telemetryStartupFailed;
    std::uint64_t decoderSessions{};
    std::uint64_t reconnects{};

    // Per-process counters, published independently of the Telemetry window.
    std::uint64_t demuxedVideoPackets{}; // compressed packets, never FPS
    std::uint64_t gtKgt1Frames{};
    std::uint64_t gtReadyFrames{};
    std::uint64_t gtParseErrors{};
    std::uint64_t gtOversizePackets{};
    std::uint64_t imuReadyFrames{};
    std::uint64_t imuInvalidFrames{};
    std::uint64_t imuNullFrames{};
    std::uint64_t imuSamplesParsed{}; // overlapping per-frame history
    std::uint64_t gtParseTotalUs{}; // successful GT only
    std::uint64_t gtParseMaxUs{};
    std::uint64_t gtMaxJsonBytes{};
    std::uint64_t skyMissingFrames{},skyEncodedFrames{},skyNonReadyFrames{},skyInvalidFrames{};
    std::uint64_t depthMissingFrames{},depthEncodedFrames{},depthNonReadyFrames{},depthInvalidFrames{};
    std::uint64_t gtMalformedAu{},gtConflictingSei{},gtIdenticalDuplicates{};
    std::uint64_t gtPtsInserted{};
    std::uint64_t gtPtsMatched{};
    std::uint64_t gtPtsMissingPts{};
    std::uint64_t gtPtsMisses{};
    std::uint64_t gtPtsDuplicatePts{};
    std::uint64_t gtPtsConflictingPts{};
    std::uint64_t gtPtsAgeEvicted{};
    std::uint64_t gtPtsSizeEvicted{};
    std::uint64_t gtPtsResets{};
    std::uint64_t gtPtsVerifiedMatches{};
    std::uint64_t gtPtsIdentityMismatch{};
    std::uint64_t gtPtsBestEffort{};
    std::uint64_t gtPtsBestEffortRejected{};
    std::uint64_t gtPtsConflictRejected{};
    std::uint64_t gtWorkerQueueDrops{},gtWorkerLockDrops{};
    std::uint64_t gtWorkerSkyReady{},gtWorkerDepthReady{};
    std::uint64_t gtWorkerInvalidSky{},gtWorkerInvalidDepth{};
    std::uint64_t gtWorkerChecksumFailures{};
    std::uint64_t gtWorkerTotalUs{},gtWorkerMaxUs{};
    std::size_t gtWorkerQueueBytes{},gtWorkerQueueFrames{};
    std::uint64_t gtWorkerQueueAgeMs{};
    std::uint64_t gtFrameAttachedReady{},gtFrameDeferred{},gtFrameDeferredTimeout{};
    std::size_t gtWorkerCacheFrames{},gtWorkerCacheBytes{};
    std::uint64_t gtWorkerEvictedAge{},gtWorkerEvictedCapacity{};
    std::uint64_t gtWorkerLookupHits{},gtWorkerLookupMisses{},gtWorkerLookupBusy{};
    bool gtBenchmarkEnabled{};
    bool gtBenchmarkFailed{};
    std::uint64_t gtArchiveAccepted{},gtArchiveWritten{},gtArchiveDropped{},
                  gtArchiveFileErrors{},gtArchiveBytesWritten{};
    std::size_t gtArchivePendingBytes{},gtArchivePendingPackets{};
    std::uint64_t decodedFrames{};
    std::uint64_t rawPresentedFrames{};
    std::uint64_t overlayPresentedFrames{};
    std::uint64_t overlayMissingMetadataDrops{};
    std::uint64_t overlayBufferEvictions{};
    std::uint64_t overlayMissingIdentity{};

    std::uint64_t identityMissingFrames{};
    std::uint64_t metadataPackets{};
    std::uint64_t metadataValidFrames{};
    std::uint64_t metadataAcceptedFrames{};
    std::uint64_t metadataTargets{};
    std::uint64_t metadataInvalid{};
    std::uint64_t metadataDuplicates{};
    std::uint64_t metadataSequenceGaps{};
    std::uint64_t metadataOutOfOrder{};
    std::uint64_t metadataStoreEvictions{};

    diagnostics::ExactSyncSnapshot exactSync{};
    std::uint32_t configuredOverlayDelayMs{};

    std::uint64_t recorderPacketsWritten{};
    std::uint64_t recorderQueueDrops{};
    std::uint64_t recorderMetadataWritten{};
    std::uint64_t recorderMetadataQueueDrops{};
    std::uint64_t recorderFailures{};

    std::size_t overlayBufferDepth{};
    std::size_t metadataStoreDepth{};
    std::size_t recorderQueueDepth{};
    bool vtrActive{}; // native VTR configured, even if its optional receiver failed
    std::uint64_t vtrCatalogHash{},vtrExpired{},vtrReassemblyEvictions{};
    std::size_t vtrStoreBytes{};
    std::uint64_t vtrRasterCompleted{},vtrRasterAttached{},vtrRasterDropped{};
    std::optional<GtCvDiagnostics> gtCvSample;
    std::uint64_t gtCvGeneration{};
    PerfSnapshot performance{};
};

struct Sample {
    std::chrono::steady_clock::time_point time{};
    Counters counters{};
};

// Native semantic fields are not CVM1 flags. Output ID is part of the
// observation namespace; a frame-local ID is meaningful only on targetFrame.
struct NativeTargetSemantic {
    std::uint16_t outputId{};
    vtr::IdScope scope{};
    vtr::Lifecycle lifecycle{};
    vtr::GeometryState geometry{};
    bool detector{},selected{},weak{};
};
struct Target {
    std::uint64_t id{};
    std::uint16_t classId{};
    std::uint16_t flags{};
    float confidence{};
    metadata::NormalizedRect bbox{};
    std::optional<NativeTargetSemantic> native;
};

struct Snapshot {
    Counters counters{};
    std::vector<Sample> samples;
    std::vector<Event> events;
    std::vector<Target> targets;
    std::optional<media::FrameKey> targetFrame;
    std::optional<std::uint64_t> targetSession;
    std::shared_ptr<const std::vector<GtRangeTrack>> gtRangeTracks;
    GtCvDiagnostics gtCvDiagnostics{};
};

class TelemetryModel final {
public:
    explicit TelemetryModel(
        std::chrono::milliseconds retention =
            std::chrono::minutes{5},
        std::chrono::milliseconds sampleInterval =
            std::chrono::milliseconds{250},
        std::size_t maxEvents = 4096);

    void updateCounters(
        Counters counters,
        std::chrono::steady_clock::time_point now =
            std::chrono::steady_clock::now());

    void setTargets(
        const metadata::FrameMetadata& metadata);

    // Only the exact synchronized native frame may update the display snapshot.
    bool setVtrTargets(const vtr::Frame&,const vtr::Catalog&,media::FrameKey expected);
    void clearTargets();

    void observeGtRange(const media::GtMetadata& gt,
                        std::chrono::steady_clock::time_point when);
    void observeCvForGt(const metadata::FrameMetadata& metadata);
    void observeVtrForGt(const vtr::Frame& frame,const vtr::Catalog& catalog);
    void resetGtRanges();

    void log(
        Severity severity,
        std::string message,
        std::chrono::steady_clock::time_point now =
            std::chrono::steady_clock::now());

    Snapshot snapshot() const;

private:
    void pruneLocked(
        std::chrono::steady_clock::time_point now);

    mutable std::mutex mutex_;

    std::chrono::milliseconds retention_;
    std::chrono::milliseconds sampleInterval_;
    std::size_t maxEvents_{};

    Counters counters_{};
    std::deque<Sample> samples_;
    std::deque<Event> events_;
    std::vector<Target> targets_;
    std::optional<media::FrameKey> targetFrame_;
    std::optional<std::uint64_t> targetSession_;
    // Separate lock: render snapshots must not block video/CVM1 threads.
    mutable std::mutex gtRangeMutex_;
    GtRangeHistory gtRanges_;
    std::atomic_uint64_t gtHistoryLockDrops_{0},cvHistoryLockDrops_{0};
    std::uint64_t gtCvGeneration_{};
    // Reuse a 10 Hz immutable snapshot across faster UI frames.
    mutable std::shared_ptr<const std::vector<GtRangeTrack>> gtRangeSnapshot_;
    mutable std::chrono::steady_clock::time_point gtRangeSnapshotAt_{};

    std::chrono::steady_clock::time_point lastSampleTime_{};
};

const char* toString(Severity severity) noexcept;

} // namespace reg::telemetry
