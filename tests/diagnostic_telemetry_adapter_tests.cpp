#include "diagnostics/adapter/TelemetryAdapter.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <string>

using namespace std::chrono_literals;
using reg::diagnostics::api::Availability;
using reg::diagnostics::api::Provenance;
using reg::diagnostics::adapter::Context;
using reg::diagnostics::adapter::makeSnapshot;
using reg::diagnostics::adapter::ResetIdentityState;
using reg::telemetry::Counters;
using reg::telemetry::Snapshot;

void require(bool x, const char* msg) { if (!x) throw std::runtime_error(msg); }
const auto& section(const reg::diagnostics::api::Snapshot& s, std::string_view name) {
    for (const auto& x : s.sections) if (x.name == name) return x;
    throw std::runtime_error("missing section");
}
const auto& metric(const reg::diagnostics::api::Section& s, std::string_view name) {
    for (const auto& x : s.metrics) if (x.name == name) return x;
    throw std::runtime_error("missing metric");
}
const auto& status(const reg::diagnostics::api::Section& s, std::string_view name) {
    for (const auto& x : s.statuses) if (x.name == name) return x;
    throw std::runtime_error("missing status");
}
Context context(std::int64_t seconds) {
    Context c;
    c.hostId = "reg-host"; c.processSessionId = "p-1";
    c.observedAtUtc = "2026-10-13T00:00:00Z"; c.sequence = 42;
    c.now = std::chrono::steady_clock::time_point{std::chrono::seconds{seconds}};
    c.dataOrigin = "synthetic"; c.testRunId = "test-1";
    return c;
}
void sample(Snapshot& s, std::int64_t seconds, const Counters& c) {
    s.samples.push_back({std::chrono::steady_clock::time_point{std::chrono::seconds{seconds}},c});
    s.counters = c;
}
void unknownAndZero() {
    Snapshot in;
    auto out = makeSnapshot(in, context(100));
    require(out.dataOrigin == "synthetic" && out.testRunId == "test-1" && out.sequence == 42,
            "DTO metadata");
    require(section(out, "rtsp").availability == Availability::Unavailable, "startup section unavailable");
    require(!metric(section(out, "video"), "decoder.decoded_frames_total").counter, "default zero is not observation");
    require(!status(section(out, "rtsp"), "rtspConnected").booleanValue, "default false unknown");
    Counters c; c.decoderSessions = 1;
    sample(in, 100, c);
    out = makeSnapshot(in, context(100));
    require(status(section(out, "rtsp"), "rtspConnected").booleanValue == false, "observed disconnected false");
    require(!status(section(out, "cv"), "cvSignalPresent").booleanValue, "no CV ever observed");
    require(!status(section(out, "cv"), "cvReceiverFailed").booleanValue, "unconfigured VTR failure unknown");
    require(metric(section(out, "video"), "decoder.decoded_frames_total").counter == 0, "observed zero exists");
    // An untimed Counters update may belong to a newer decoder generation;
    // the snapshot is timed only through the last periodic Sample.
    in.counters.decoderSessions = 2;
    in.counters.decodedFrames = 100000;
    out = makeSnapshot(in, context(100));
    require(metric(section(out, "video"), "decoder.decoded_frames_total").counter == 0 &&
            metric(section(out, "video"), "decoder.decoded_frames_total").resetId == "p-1.decoder:1.history:100000000000",
            "do not time-stamp a newer unsampled Counters generation");
    c.metadataPackets = 1; c.exactSync.validEmptyDetectionsTotal = 1;
    sample(in, 101, c);
    out = makeSnapshot(in, context(101));
    require(status(section(out, "cv"), "cvSignalPresent").booleanValue == false, "CV now observed and absent");
    require(metric(section(out, "cv"), "cv.valid_empty_detections_total").counter == 1,
            "accepted zero-target metadata represented");
}
void measuredRates() {
    Snapshot in;
    for (int t = 0; t <= 60; ++t) {
        Counters c; c.decoderSessions=1;c.decodedFrames=1000+60*t;
        c.rawPresentedFrames=50*t;c.overlayPresentedFrames=45*t;
        c.metadataPackets=20*t;c.recorderPacketsWritten=30*t;
        c.exactSync.sessionGeneration=5;c.exactSync.matchedPairs=18*t;
        c.rtspConnected = c.videoSignalPresent = true;
        sample(in,t,c);
    }
    const auto out = makeSnapshot(in,context(60));
    auto rate = [&](std::string_view s,std::string_view n,double v) {
        const auto& m=metric(section(out,s),n);
        require(m.value && std::abs(*m.value-v)<1e-9 && m.windowComplete==true,
                "wrong FPS/rate/window completeness");
        require(m.availability==Availability::Fresh && m.provenance==Provenance::Derived,
                "rate metadata");
    };
    for (auto suffix : {"1s","10s","60s"}) {
        rate("video",std::string("decoder.decoded_fps_")+suffix,60);
        rate("video",std::string("raw.presented_fps_")+suffix,50);
        rate("video",std::string("overlay.presented_decisions_rate_")+suffix,45);
        rate("cv",std::string("cv.packets_rate_")+suffix,20);
        rate("exact_sync",std::string("exact_sync.matched_pairs_rate_")+suffix,18);
        rate("recorder",std::string("recorder.packets_written_rate_")+suffix,30);
    }
    require(metric(section(out,"video"),"decoder.decoded_fps_60s").windowStartNs==0,
            "measured time start");
    require(metric(section(out,"video"),"decoder.decoded_fps_60s").windowEndNs==60'000'000'000LL,
            "measured time end");
}
void insufficientAndResets() {
    Snapshot s;
    Counters c;c.decoderSessions=1;c.decodedFrames=20;
    sample(s,10,c);
    auto out=makeSnapshot(s,context(10));
    require(!metric(section(out,"video"),"decoder.decoded_fps_1s").value,"one sample rate null");
    for(int t=11;t<=20;++t) {c.decodedFrames+=60;sample(s,t,c);}
    out=makeSnapshot(s,context(20));
    require(!metric(section(out,"video"),"decoder.decoded_fps_60s").value,"10s of data cannot prove 60s");
    require(metric(section(out,"video"),"decoder.decoded_fps_10s").value==60,
            "complete ten second rate");
    c.decoderSessions=2;c.decodedFrames=3;sample(s,21,c);
    out=makeSnapshot(s,context(21));
    require(!metric(section(out,"video"),"decoder.decoded_fps_1s").value,"session reset not bridged");
    require(metric(section(out,"video"),"decoder.decoded_frames_total").resetId=="p-1.decoder:2.history:10000000000",
            "decoder session reset id");
    c.decodedFrames=63;sample(s,22,c);
    out=makeSnapshot(s,context(22));
    require(metric(section(out,"video"),"decoder.decoded_fps_1s").value==60,
            "rate resumes post session");
    c.decodedFrames=0;sample(s,23,c);
    out=makeSnapshot(s,context(23));
    require(!metric(section(out,"video"),"decoder.decoded_fps_1s").value,
            "implicit decrease is not wraparound");
    c.decodedFrames=60;sample(s,24,c);
    out=makeSnapshot(s,context(24));
    require(metric(section(out,"video"),"decoder.decoded_fps_1s").value==60,
            "implicit reset recovery");
}
void staleAndSparse() {
    Snapshot s; Counters c;c.decoderSessions=1;c.decodedFrames=100;c.rtspConnected=true;
    sample(s,100,c);c.decodedFrames=160;sample(s,101,c);
    auto out=makeSnapshot(s,context(108));
    require(section(out,"video").availability==Availability::Stale,"section stale");
    require(!metric(section(out,"video"),"decoder.decoded_fps_1s").value,"stale rate absent");
    require(status(section(out,"rtsp"),"rtspConnected").availability==Availability::Stale,
            "rtsp stale status");
    Snapshot sparse;sample(sparse,0,c); c.decodedFrames=220;sample(sparse,2,c);
    out=makeSnapshot(sparse,context(2));
    require(!metric(section(out,"video"),"decoder.decoded_fps_1s").value,
            "large gap is not a complete 1s window");
}
void exactPopulationAndIdentity() {
    Snapshot s;Counters c;c.decoderSessions=1;
    auto& e=c.exactSync;
    e.sessionGeneration=7;e.decidedFramesTotal=10;e.presentedExactTotal=7;e.dropMissingTotal=2;
    e.evictedTotal=1;e.matchedPairs=7;e.latencySampleCount=4;
    e.arrivalDelayP50Ms=10;e.arrivalDelayP95Ms=22;e.arrivalDelayP99Ms=23;
    e.lastVideoKey=reg::media::FrameKey{UINT64_MAX,9007199254740993ULL};
    e.lastMetadataKey=reg::media::FrameKey{UINT64_MAX-1,9007199254740993ULL};
    e.lastMatchedKey=reg::media::FrameKey{UINT64_MAX,9007199254740993ULL};
    e.lastMatchedTargetCount=0;e.validEmptyDetectionsTotal=1;
    e.metadataObservationWindowComplete=false;e.metadataUnobservedAtCapacityTotal=2;
    sample(s,1,c);
    auto out=makeSnapshot(s,context(1));
    const auto& ex=section(out,"exact_sync");
    require(ex.lastFrameKey && ex.lastFrameKey->streamEpoch==UINT64_MAX &&
            ex.lastFrameKey->frameId==9007199254740993ULL,"full FrameKey uint64 fidelity");
    require(section(out,"cv").lastFrameKey->streamEpoch==UINT64_MAX-1,
            "CV FrameKey epoch cannot be assumed from video");
    const auto& coverage=metric(ex,"exact_sync.match_coverage");
    require(coverage.value && std::abs(*coverage.value-0.7)<1e-9 &&
            coverage.eligibleCount==10 && coverage.missingCount==2 && coverage.skippedCount==1,
            "decided-only denominator");
    require(!status(ex,"metadataObservationWindowComplete").booleanValue.value(),
            "pending censored followup not assumed complete");
    require(metric(ex,"exact_sync.pending_frame_count").kind ==
            reg::diagnostics::api::MetricKind::Gauge,
            "pending exact sync lifecycle count is a gauge, not a monotone counter");
    const auto& delay=metric(ex,"exact_sync.arrival_delay_matched_only_ms");
    require(delay.population=="matched_pairs_only_last_256" && delay.sampleCount==4 &&
            delay.p95==22 && delay.windowComplete==false,"matched-only exact sync delay");
    require(status(ex,"lastMatchedTargetCount").unsignedValue==0,
            "matched metadata with zero targets");
    c.exactSync.decidedFramesTotal=0;c.exactSync.presentedExactTotal=0;c.exactSync.dropMissingTotal=0;
    c.exactSync.evictedTotal=0;sample(s,2,c);
    out=makeSnapshot(s,context(2));
    require(!metric(section(out,"exact_sync"),"exact_sync.match_coverage").value,
            "zero denominator unavailable not zero");
}
void resetIdentityCodecAndRetention() {
    ResetIdentityState tracker;
    Snapshot s;
    auto ctx = context(10);
    ctx.resetIdentityState = &tracker;
    Counters c;
    c.decoderSessions = 4;
    c.exactSync.sessionGeneration = 7;
    c.decodedFrames = 1000;
    c.rawPresentedFrames = 900;
    c.exactSync.matchedPairs = 100;
    c.metadataPackets = 100;
    sample(s, 10, c);
    auto out = makeSnapshot(s, ctx);
    const auto decoderBefore = metric(section(out, "video"), "decoder.decoded_frames_total").resetId;
    const auto exactBefore = metric(section(out, "exact_sync"), "exact_sync.matched_pairs_total").resetId;
    const auto processBefore = metric(section(out, "cv"), "cv.packets_total").resetId;
    require(decoderBefore == "p-1.decoder:4" && exactBefore == "p-1.exact:7" &&
            processBefore == "p-1", "canonical path-safe reset IDs");
    auto isToken = [](std::string_view v) {
        if (v.empty() || v.size() > 128) return false;
        for (const unsigned char ch : v) {
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' ||
                ch == '.' || ch == ':') continue;
            return false;
        }
        return true;
    };
    auto validate = [&](const reg::diagnostics::api::Snapshot& v) {
        for (const auto& sec : v.sections)
            for (const auto& m : sec.metrics)
                require(isToken(m.resetId), "reset ID rejected by Agent B codec token policy");
    };
    validate(out);
    // No explicit session generation changes: all three owner domains have
    // independently observed unmarked resets.
    c.decodedFrames = 5; c.rawPresentedFrames = 6;
    c.exactSync.matchedPairs = 2;
    c.metadataPackets = 1;
    sample(s, 11, c); ctx.now = std::chrono::steady_clock::time_point{11s};
    out = makeSnapshot(s, ctx);
    const auto decoderAfter = metric(section(out, "video"), "decoder.decoded_frames_total").resetId;
    const auto exactAfter = metric(section(out, "exact_sync"), "exact_sync.matched_pairs_total").resetId;
    const auto processAfter = metric(section(out, "cv"), "cv.packets_total").resetId;
    require(decoderAfter == "p-1.decoder:4.inferred:1" &&
            exactAfter == "p-1.exact:7.inferred:1" &&
            processAfter == "p-1.inferred:1", "implicit reset requires a new emitted identity");
    require(metric(section(out, "video"), "decoder.decoded_fps_1s").resetId == decoderAfter &&
            metric(section(out, "exact_sync"), "exact_sync.matched_pairs_rate_1s").resetId == exactAfter &&
            metric(section(out, "cv"), "cv.packets_rate_1s").resetId == processAfter,
            "rates and cumulative counters agree on reset identity");
    require(!metric(section(out, "video"), "decoder.decoded_fps_1s").value,
            "counter decrease must not manufacture a rate");
    validate(out);
    // Once the pre-reset sample has been evicted, the owner state must STILL
    // emit the new identity. Retained history alone cannot prove the reset.
    s.samples.erase(s.samples.begin());
    c.decodedFrames = 65; c.exactSync.matchedPairs = 20; c.metadataPackets = 21;
    sample(s, 12, c); ctx.now = std::chrono::steady_clock::time_point{12s};
    out = makeSnapshot(s, ctx);
    require(metric(section(out, "video"), "decoder.decoded_frames_total").resetId == decoderAfter &&
            metric(section(out, "exact_sync"), "exact_sync.matched_pairs_total").resetId == exactAfter &&
            metric(section(out, "cv"), "cv.packets_total").resetId == processAfter,
            "identity must survive pre-reset history eviction");
    require(metric(section(out, "video"), "decoder.decoded_fps_1s").value == 60,
            "rate resumes on post-reset segment");
    // An untracked one-shot call intentionally gets a time-bound history ID,
    // not the long-lived owner-reset identity after ring rotation.
    auto fallback = makeSnapshot(s, context(12));
    require(metric(section(fallback, "video"), "decoder.decoded_frames_total").resetId != decoderBefore,
            "stateless fallback may not alias a previous session population");
    validate(fallback);
    // Explicit generations have disjoint canonical IDs and clear inferred seq.
    c.decoderSessions = 5; c.exactSync.sessionGeneration = 8;
    c.decodedFrames = 1; c.rawPresentedFrames = 1; c.exactSync.matchedPairs = 0;
    sample(s, 13, c); ctx.now = std::chrono::steady_clock::time_point{13s};
    out = makeSnapshot(s, ctx);
    require(metric(section(out, "video"), "decoder.decoded_frames_total").resetId == "p-1.decoder:5" &&
            metric(section(out, "exact_sync"), "exact_sync.matched_pairs_total").resetId == "p-1.exact:8",
            "explicit generation change must reset implicit sequence");
    validate(out);
    // Arbitrary process names can contain paths: reset labels must never
    // expose paths or be converted to JSON null by the codec.
    auto unsafeCtx = context(13);
    unsafeCtx.processSessionId = "C:/private/session/secret";
    out = makeSnapshot(s, unsafeCtx);
    validate(out);
    require(metric(section(out, "video"), "decoder.decoded_frames_total").resetId.find("private") == std::string::npos,
            "raw process path leaked through reset identity");
}
void siblingDomainResetDoesNotBridgeRate() {
    Snapshot s;
    ResetIdentityState tracker;
    auto ctx = context(10);
    ctx.resetIdentityState = &tracker;
    Counters c;
    c.decoderSessions = 1;
    c.metadataInvalid = 50;
    for (int t = 0; t <= 10; ++t) {
        c.decodedFrames = 100 + 60 * t;
        c.rawPresentedFrames = 50 + 50 * t;
        c.metadataPackets = 20 + 20 * t;
        sample(s, t, c);
    }
    auto out = makeSnapshot(s, ctx);
    require(metric(section(out, "video"), "decoder.decoded_fps_10s").value == 60,
            "pre-reset decoder FPS baseline");
    require(metric(section(out, "cv"), "cv.packets_rate_10s").value == 20,
            "pre-reset CV rate baseline");
    // Two different counters reset: decodedFrames and metadataPackets
    // themselves remain strictly increasing.
    c.decodedFrames += 60;
    c.rawPresentedFrames = 1;
    c.metadataPackets += 20;
    c.metadataInvalid = 0;
    sample(s, 11, c);
    ctx.now = std::chrono::steady_clock::time_point{11s};
    out = makeSnapshot(s, ctx);
    require(!metric(section(out, "video"), "decoder.decoded_fps_10s").value &&
            !metric(section(out, "cv"), "cv.packets_rate_10s").value,
            "a rate cannot cross another counter's reset in same owner domain");
    require(metric(section(out, "video"), "decoder.decoded_fps_10s").resetId ==
            metric(section(out, "video"), "decoder.decoded_frames_total").resetId,
            "rate and counter share post-reset decoder identity");
    c.decodedFrames += 60;
    c.rawPresentedFrames += 50;
    c.metadataPackets += 20;
    sample(s, 12, c);
    ctx.now = std::chrono::steady_clock::time_point{12s};
    out = makeSnapshot(s, ctx);
    require(metric(section(out, "video"), "decoder.decoded_fps_1s").value == 60 &&
            metric(section(out, "cv"), "cv.packets_rate_1s").value == 20,
            "single-second rates become measurable after reset boundary");
}
void uint64AndIsolation() {
    Snapshot s;Counters c;c.decoderSessions=1;c.reconnects=UINT64_MAX;
    c.recorderPacketsWritten=UINT64_MAX;c.metadataPackets=UINT64_MAX;
    sample(s,1,c);
    auto out=makeSnapshot(s,context(1));
    require(metric(section(out,"rtsp"),"rtsp.reconnects_total").counter==UINT64_MAX,
            "UINT64_MAX must not pass through double");
    require(metric(section(out,"recorder"),"recorder.packets_written_total").counter==UINT64_MAX,
            "recorder UINT64_MAX");
    require(section(out,"ui").availability==Availability::Unsupported,"uninstrumented UI explicit");
    require(metric(section(out,"video"),"raw.presented_frames_total").population.find("not_scanout")!=std::string::npos,
            "physical scanout not inferred");
    require(metric(section(out,"cv"),"cv.packets_total").owner=="reg", "no Jetson invention");
}

void cameraImuObservabilityAndFpsSeparation() {
    Snapshot history;
    for (int second = 0; second <= 10; ++second) {
        Counters c;
        c.decoderSessions = 2;
        c.videoSignalPresent = true;
        c.rtspConnected = true;
        c.demuxedVideoPackets = static_cast<std::uint64_t>(70 * second);
        c.decodedFrames = static_cast<std::uint64_t>(60 * second);
        c.rawPresentedFrames = static_cast<std::uint64_t>(45 * second);
        c.gtKgt1Frames = static_cast<std::uint64_t>(50 * second);
        c.gtPtsInserted = static_cast<std::uint64_t>(1 * second);
        c.gtPtsMatched = static_cast<std::uint64_t>(2 * second);
        c.gtPtsMissingPts = static_cast<std::uint64_t>(3 * second);
        c.gtPtsMisses = static_cast<std::uint64_t>(4 * second);
        c.gtPtsDuplicatePts = static_cast<std::uint64_t>(5 * second);
        c.gtPtsConflictingPts = static_cast<std::uint64_t>(6 * second);
        c.gtPtsAgeEvicted = static_cast<std::uint64_t>(7 * second);
        c.gtPtsSizeEvicted = static_cast<std::uint64_t>(8 * second);
        c.gtPtsResets = static_cast<std::uint64_t>(9 * second);
        c.gtPtsVerifiedMatches = static_cast<std::uint64_t>(10 * second);
        c.gtPtsIdentityMismatch = static_cast<std::uint64_t>(11 * second);
        c.gtPtsBestEffort = static_cast<std::uint64_t>(12 * second);
        c.gtPtsBestEffortRejected = static_cast<std::uint64_t>(13 * second);
        c.gtPtsConflictRejected = static_cast<std::uint64_t>(14 * second);
        c.gtReadyFrames = static_cast<std::uint64_t>(49 * second);
        c.gtParseErrors = static_cast<std::uint64_t>(second);
        c.gtOversizePackets = static_cast<std::uint64_t>(second / 2);
        c.imuReadyFrames = static_cast<std::uint64_t>(40 * second);
        c.imuInvalidFrames = static_cast<std::uint64_t>(9 * second);
        c.imuSamplesParsed = static_cast<std::uint64_t>(4000 * second);
        c.gtParseTotalUs = static_cast<std::uint64_t>(8000 * second);
        c.gtParseMaxUs = 600;
        c.gtMaxJsonBytes = 23790;
        sample(history, second, c);
    }
    const auto out = makeSnapshot(history, context(10));
    const auto& video = section(out, "video");
    require(metric(video, "decoder.demuxed_video_packets_total").counter == 700,
            "packet count is independent of decoded frames");
    require(metric(video, "decoder.demuxed_video_packet_rate_10s").value == 70,
            "compressed video packet rate is not FPS");
    require(metric(video, "decoder.decoded_fps_10s").value == 60 &&
            metric(video, "raw.presented_fps_10s").value == 45,
            "independent decode and presentation rates");
    require(metric(video, "gt.pts_inserted_total").counter == 10 &&
            metric(video, "gt.pts_inserted_total").resetScope == "process",
            "GT PTS inserted counter and scope");
    require(metric(video, "gt.pts_matched_total").counter == 20 &&
            metric(video, "gt.pts_matched_total").resetScope == "process",
            "GT PTS matched counter and scope");
    require(metric(video, "gt.pts_missing_pts_total").counter == 30 &&
            metric(video, "gt.pts_missing_pts_total").resetScope == "process",
            "GT PTS missingPts counter and scope");
    require(metric(video, "gt.pts_misses_total").counter == 40 &&
            metric(video, "gt.pts_misses_total").resetScope == "process",
            "GT PTS misses counter and scope");
    require(metric(video, "gt.pts_duplicate_pts_total").counter == 50 &&
            metric(video, "gt.pts_duplicate_pts_total").resetScope == "process",
            "GT PTS duplicatePts counter and scope");
    require(metric(video, "gt.pts_conflicting_pts_total").counter == 60 &&
            metric(video, "gt.pts_conflicting_pts_total").resetScope == "process",
            "GT PTS conflictingPts counter and scope");
    require(metric(video, "gt.pts_age_evicted_total").counter == 70 &&
            metric(video, "gt.pts_age_evicted_total").resetScope == "process",
            "GT PTS ageEvicted counter and scope");
    require(metric(video, "gt.pts_size_evicted_total").counter == 80 &&
            metric(video, "gt.pts_size_evicted_total").resetScope == "process",
            "GT PTS sizeEvicted counter and scope");
    require(metric(video, "gt.pts_resets_total").counter == 90 &&
            metric(video, "gt.pts_resets_total").resetScope == "process",
            "GT PTS resets counter and scope");
    require(metric(video, "gt.pts_verified_matches_total").counter == 100 &&
            metric(video, "gt.pts_verified_matches_total").resetScope == "process",
            "GT PTS verifiedMatches counter and scope");
    require(metric(video, "gt.pts_identity_mismatch_total").counter == 110 &&
            metric(video, "gt.pts_identity_mismatch_total").resetScope == "process",
            "GT PTS identityMismatch counter and scope");
    require(metric(video, "gt.pts_best_effort_total").counter == 120 &&
            metric(video, "gt.pts_best_effort_total").resetScope == "process",
            "GT PTS bestEffort counter and scope");
    require(metric(video, "gt.pts_best_effort_rejected_total").counter == 130 &&
            metric(video, "gt.pts_best_effort_rejected_total").resetScope == "process",
            "GT PTS bestEffortRejected counter and scope");
    require(metric(video, "gt.pts_conflict_rejected_total").counter == 140 &&
            metric(video, "gt.pts_conflict_rejected_total").resetScope == "process",
            "GT PTS conflictRejected counter and scope");
    require(metric(video, "gt.oversize_packets_total").counter == 5,
            "oversize KGT1 diagnostic counter");
    require(metric(video, "gt.imu_invalid_frames_total").counter == 90 &&
            metric(video, "gt.imu_ready_frames_total").counter == 400,
            "valid IMU counts independent from GT bbox");
    require(metric(video, "gt.imu_samples_parsed_total").counter == 40000,
            "overlapping history sample count");
    require(metric(video, "gt.parse_total_us").unit == "us" &&
            metric(video, "gt.parse_total_us").resetScope == "process" &&
            metric(video, "gt.parse_total_us").counter == 80000,
            "parse duration units and scope");
    require(metric(video, "gt.parse_max_us").value == 600 &&
            metric(video, "gt.max_json_bytes").value == 23790,
            "correct max gauges");
    require(metric(video, "gt.parse_errors_total").counter == 10 &&
            metric(video, "decoder.decoded_fps_10s").value == 60,
            "GT parse error does not redefine decode FPS");
}
void nativeVtrSignalAndGtAssociationMetrics(){
    Snapshot in;Counters c;c.vtrActive=true;
    sample(in,100,c);
    auto out=makeSnapshot(in,context(100));
    require(status(section(out,"cv"),"cvSignalPresent").booleanValue==false,"configured receiver no signal");
    require(status(section(out,"cv"),"cvReceiverFailed").booleanValue==false,"no signal is not a receiver failure");
    require(!metric(section(out,"cv"),"cv.last_packet_age_ms").value,"no accepted frame age");
    require(!metric(section(out,"cv"),"gt_cv.below_threshold_total").counter,"unsampled chart unknown");
    c.cvSignalPresent=true;c.metadataAcceptedFrames=1;c.cvPacketAgeMs=20;c.gtCvGeneration=4;
    c.gtCvSample=reg::telemetry::GtCvDiagnostics{};c.gtCvSample->belowThresholdTargets=3;
    c.gtCvSample->cvHistoryLockDrops=2;c.gtCvSample->pendingCvFrames=5;
    sample(in,101,c);out=makeSnapshot(in,context(101));
    const auto& cv=section(out,"cv");
    require(status(cv,"cvSignalPresent").booleanValue==true,"native receiver active");
    require(metric(cv,"cv.last_packet_age_ms").value==20,"accepted frame age");
    const auto& below=metric(cv,"gt_cv.below_threshold_total");
    require(below.counter==3&&below.resetId=="p-1.gt_history:4","chart association count and scope");
    require(metric(cv,"gt_cv.cv_lock_drops_total").counter==2,"chart-side drop count");
    require(metric(cv,"gt_cv.pending_cv_frames").value==5,"pending count");
    c.gtCvGeneration=5;c.gtCvSample=reg::telemetry::GtCvDiagnostics{};
    sample(in,102,c);out=makeSnapshot(in,context(102));
    require(metric(section(out,"cv"),"gt_cv.below_threshold_total").resetId=="p-1.gt_history:5","history reset scope");
    c.cvReceiverFailed=true;c.cvSignalPresent=false;c.rawPresentedFrames=12;c.recorderPacketsWritten=24;
    sample(in,103,c);out=makeSnapshot(in,context(103));
    require(status(section(out,"cv"),"cvReceiverFailed").booleanValue==true,"receiver fault is explicit");
    require(status(section(out,"cv"),"cvSignalPresent").booleanValue==false,"fault is not signal");
    require(!metric(section(out,"cv"),"cv.last_packet_age_ms").value,"failed input age unavailable");
    require(metric(section(out,"recorder"),"recorder.packets_written_total").counter==24,"recording progress independent");
    c.decoderSessions=2;c.rawPresentedFrames=20;c.recorderPacketsWritten=30;
    sample(in,104,c);out=makeSnapshot(in,context(104));
    require(status(section(out,"cv"),"cvReceiverFailed").booleanValue==true,"decoder restart does not reset receiver fault");
    Snapshot restart;Counters fresh;fresh.vtrActive=true;sample(restart,105,fresh);
    out=makeSnapshot(restart,context(105));
    require(status(section(out,"cv"),"cvReceiverFailed").booleanValue==false,"new process can retry receiver");
}
void recorderStartupFailureMetric(){
    Snapshot in;Counters c;c.recorderFailures=1;c.rawPresentedFrames=12;
    sample(in,100,c);
    auto out=makeSnapshot(in,context(100));
    const auto& failure=metric(section(out,"recorder"),"recorder.failures_total");
    require(failure.counter==1 && failure.resetScope=="process","startup failure counts without recorder instance");
    require(metric(section(out,"recorder"),"recorder.packets_written_total").counter==0,"no recorded packets");
    c.decoderSessions=2;c.rawPresentedFrames=24;sample(in,101,c);
    out=makeSnapshot(in,context(101));
    require(metric(section(out,"recorder"),"recorder.failures_total").counter==1,"RTSP reopen does not reset startup failure");
    Snapshot restart;Counters fresh;sample(restart,102,fresh);
    out=makeSnapshot(restart,context(102));
    require(metric(section(out,"recorder"),"recorder.failures_total").counter==0,"new process clears failure");
}
void optionalDisplayStartupStatus(){
    Snapshot in;Counters c;c.overlayStartupFailed=true;c.telemetryStartupFailed=false;
    c.rawPresentedFrames=12;c.recorderPacketsWritten=24;
    sample(in,100,c);
    auto out=makeSnapshot(in,context(100));
    require(status(section(out,"video"),"overlayStartupFailed").booleanValue==true,"overlay startup fault explicit");
    require(status(section(out,"video"),"telemetryStartupFailed").booleanValue==false,"independent telemetry starts");
    require(metric(section(out,"recorder"),"recorder.packets_written_total").counter==24,"recording independent");
    c.decoderSessions=2;c.rawPresentedFrames=24;sample(in,101,c);
    out=makeSnapshot(in,context(101));
    require(status(section(out,"video"),"overlayStartupFailed").booleanValue==true,"decoder reopen preserves display startup fault");
    Snapshot restart;Counters fresh;sample(restart,102,fresh);
    out=makeSnapshot(restart,context(102));
    require(!status(section(out,"video"),"overlayStartupFailed").booleanValue.has_value(),"unconfigured output unknown");
    fresh.overlayStartupFailed=false;sample(restart,103,fresh);
    out=makeSnapshot(restart,context(103));
    require(status(section(out,"video"),"overlayStartupFailed").booleanValue==false,"new runtime starts output");
}
int main(){
 try {optionalDisplayStartupStatus();recorderStartupFailureMetric();nativeVtrSignalAndGtAssociationMetrics();unknownAndZero();measuredRates();insufficientAndResets();staleAndSparse();
      cameraImuObservabilityAndFpsSeparation();exactPopulationAndIdentity();uint64AndIsolation();resetIdentityCodecAndRetention();siblingDomainResetDoesNotBridgeRate();
      std::cout<<"diagnostic_telemetry_adapter_tests: PASS\n";return 0;}
 catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
}
