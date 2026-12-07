#pragma once

#include "media/GtSei.hpp"
#include "render/GtDepthPalette.hpp"
#include "telemetry/GtMatchPolicy.hpp"

#include <atomic>
#include <cstdint>

namespace reg::app {

enum class TelemetryPage : std::uint8_t {
    Overview,
    ExactSync,
    NetImgui,
    Gt,
    Events,
    VtrLegend,
};

inline std::atomic<TelemetryPage> gTelemetryPage{
    TelemetryPage::Overview};

inline TelemetryPage telemetryPage() noexcept {
    return gTelemetryPage.load(std::memory_order_relaxed);
}

inline void setTelemetryPage(TelemetryPage page) noexcept {
    gTelemetryPage.store(page, std::memory_order_relaxed);
}

inline void toggleTelemetryPage() noexcept {
    const TelemetryPage current = telemetryPage();
    setTelemetryPage(
        current == TelemetryPage::Overview
            ? TelemetryPage::ExactSync
            : (current == TelemetryPage::ExactSync
                ? TelemetryPage::NetImgui
                : (current == TelemetryPage::NetImgui
                    ? TelemetryPage::Events
                    : TelemetryPage::Overview)));
}

// UI-only freeze; telemetry collection and GT/CVM1 pairing keep running.
inline std::atomic_bool gRangeTimelinePaused{false};
inline bool rangeTimelinePaused() noexcept {
    return gRangeTimelinePaused.load(std::memory_order_relaxed);
}
inline void toggleRangeTimelinePaused() noexcept {
    bool old = gRangeTimelinePaused.load(std::memory_order_relaxed);
    while (!gRangeTimelinePaused.compare_exchange_weak(
        old, !old, std::memory_order_relaxed)) {}
}

// Shared between the telemetry checkbox and the physical Raw-window T key.
inline std::atomic_bool gShowGtBoxes{false};
inline std::atomic_bool gShowGtIds{false};
inline std::atomic_bool gShowGtRanges{false};
inline std::atomic_bool gShowGtSky{false};
inline std::atomic_bool gShowGtDepth{false};
inline std::atomic<float> gGtSkyOpacity{0.35F};
// Both map types always fill the visible RGB viewport; independently
// choose nearest (crisp) or validity-aware bilinear (smooth) upsampling.
inline std::atomic_bool gGtSkySmooth{false};
inline std::atomic_bool gGtDepthSmooth{true};
inline std::atomic<float> gGtDepthOpacity{0.70F};
inline std::atomic<int> gGtDepthPalette{render::kGtDepthDefaultPalette};
inline std::atomic_bool gGtDepthReverse{false};
inline std::atomic_bool gGtDepthLinear{false};
inline std::atomic<int> gGtMatchMode{0}, gGtClassicalMatchMode{1};
inline std::atomic<float> gGtMatchThreshold{0.30F}, gGtClassicalMatchThreshold{0.30F};
inline telemetry::GtMatchPolicy gtMatchPolicy(bool classical) noexcept {
    return telemetry::sanitizeGtMatchPolicy({
        telemetry::sanitizeGtMatchMode(classical?gGtClassicalMatchMode.load():gGtMatchMode.load()),
        classical?gGtClassicalMatchThreshold.load():gGtMatchThreshold.load()});
}
inline std::atomic<float> gGtDepthNearM{1.0F};
// Outdoor/aerial KDM1 often extends well beyond 250 m. A 250 m
// default saturated all farther pixels at the same blue stop, even when
// the colour transfer was logarithmic. Explicit user near/far overrides
// remain available on the GT depth card.
inline std::atomic<float> gGtDepthFarM{5000.0F};
inline std::atomic<media::GtMapStatus> gPresentedSkyStatus{media::GtMapStatus::Missing};
inline std::atomic<media::GtMapStatus> gPresentedDepthStatus{media::GtMapStatus::Missing};
inline std::atomic_bool gPresentedSkyMapReady{false};
inline std::atomic_uint32_t gPresentedRawWidth{0},gPresentedRawHeight{0};
inline std::atomic_uint32_t gPresentedSkyWidth{0},gPresentedSkyHeight{0};
inline std::atomic_uint32_t gPresentedDepthWidth{0},gPresentedDepthHeight{0};
inline std::atomic_bool gPresentedDepthMapReady{false};
inline std::atomic_bool gPresentedGtGpuError{false};
inline std::atomic<media::GtStatus> gPresentedGtStatus{media::GtStatus::Missing};
inline std::atomic_uint64_t gGtReadyFrames{0};
inline std::atomic_uint64_t gGtNotReadyFrames{0};
inline std::atomic_uint64_t gGtMissingFrames{0};
inline std::atomic_uint64_t gGtParseErrors{0};
inline std::atomic_uint64_t gGtMismatchedFrames{0};

inline bool showGtSky() noexcept {
    return gShowGtSky.load(std::memory_order_relaxed);
}
inline bool showGtDepth() noexcept {
    return gShowGtDepth.load(std::memory_order_relaxed);
}
inline bool showGtBoxes() noexcept {
    return gShowGtBoxes.load(std::memory_order_relaxed);
}
inline bool showGtRanges() noexcept {
    return gShowGtRanges.load(std::memory_order_relaxed);
}
inline void setShowGtRanges(bool value) noexcept {
    gShowGtRanges.store(value, std::memory_order_relaxed);
}
inline bool showGtIds() noexcept {
    return gShowGtIds.load(std::memory_order_relaxed);
}
inline void setShowGtBoxes(bool value) noexcept {
    gShowGtBoxes.store(value, std::memory_order_relaxed);
}
inline void setShowGtIds(bool value) noexcept {
    gShowGtIds.store(value, std::memory_order_relaxed);
}
inline void toggleGtBoxes() noexcept {
    bool previous = gShowGtBoxes.load(std::memory_order_relaxed);
    while (!gShowGtBoxes.compare_exchange_weak(
        previous, !previous, std::memory_order_relaxed)) {}
}
inline void observeGt(media::GtStatus status) noexcept {
    switch (status) {
    case media::GtStatus::Ready:
        gGtReadyFrames.fetch_add(1, std::memory_order_relaxed);
        break;
    case media::GtStatus::NotReady:
    case media::GtStatus::Busy:
    case media::GtStatus::AmbiguousViewport:
    case media::GtStatus::Unavailable:
        gGtNotReadyFrames.fetch_add(1, std::memory_order_relaxed);
        break;
    case media::GtStatus::Missing:
        gGtMissingFrames.fetch_add(1, std::memory_order_relaxed);
        break;
    case media::GtStatus::ParseError:
        gGtParseErrors.fetch_add(1, std::memory_order_relaxed);
        break;
    case media::GtStatus::FrameMismatch:
        gGtMismatchedFrames.fetch_add(1, std::memory_order_relaxed);
        break;
    }
}

} // namespace reg::app