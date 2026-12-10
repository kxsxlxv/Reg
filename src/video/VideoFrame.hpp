#pragma once

#include "media/FrameIdentity.hpp"
#include "media/GtSei.hpp"
#include "media/GtAccessUnit.hpp"

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/hwcontext_vulkan.h>
}

#include <chrono>
#include <memory>
#include <optional>

namespace reg::video {

class VideoFrame final {
public:
    static std::shared_ptr<const VideoFrame> cloneFrom(
        const AVFrame* source,
        std::shared_ptr<const media::FrameGtParts> fromPacket = {});

    ~VideoFrame();

    VideoFrame(const VideoFrame&) = delete;
    VideoFrame& operator=(const VideoFrame&) = delete;
    VideoFrame(VideoFrame&&) = delete;
    VideoFrame& operator=(VideoFrame&&) = delete;

    AVFrame* avFrame() const noexcept { return frame_.get(); }
    AVVkFrame* vkFrame() const noexcept;

    int width() const noexcept { return frame_->width; }
    int height() const noexcept { return frame_->height; }
    std::optional<media::SourceFrameIdentity> identity() const noexcept { return parts_->source; }
    const media::GtMetadata& gt() const noexcept { return frameBbox_ ? *frameBbox_ : parts_->bbox; }
    const media::CameraImuMetadata& cameraImu() const noexcept {
        return gt().cameraImu;
    }
    const media::GtMapMetadata& skyGt() const noexcept { return parts_->sky; }
    const media::GtMapMetadata& depthGt() const noexcept { return parts_->depth; }
    // Packet-level maps and diagnostics only; use gt() for validated bbox/IMU.
    const media::FrameGtParts& packetGt() const noexcept { return *parts_; }
    std::shared_ptr<const media::FrameGtParts> gtParts() const noexcept { return parts_; }
    std::chrono::steady_clock::time_point decodedAt() const noexcept { return decodedAt_; }

private:
    struct FrameDeleter {
        void operator()(AVFrame* frame) const noexcept { av_frame_free(&frame); }
    };
    using OwnedFrame = std::unique_ptr<AVFrame, FrameDeleter>;
    VideoFrame(OwnedFrame frame, std::shared_ptr<const media::FrameGtParts> fromPacket);

    OwnedFrame frame_;
    std::shared_ptr<const media::FrameGtParts> parts_;
    // A copy is needed only for a frame-specific mismatch; valid frames
    // retain the immutable packet bbox and both compressed maps zero-copy.
    std::optional<media::GtMetadata> frameBbox_;
    std::chrono::steady_clock::time_point decodedAt_{};
};

using VideoFramePtr = std::shared_ptr<const VideoFrame>;

} // namespace reg::video
