#include "video/VideoFrame.hpp"

#include <stdexcept>

namespace reg::video {

VideoFrame::VideoFrame(OwnedFrame frame,
                       std::shared_ptr<const media::FrameGtParts> fromPacket)
    : frame_(std::move(frame)), decodedAt_(std::chrono::steady_clock::now()) {
    if (!fromPacket) {
        // Side-data fallback when no packet PTS association was available.
        media::FrameGtParts fallback;
        fallback.source = media::extractFrameIdentity(frame_.get());
        fallback.bbox = media::extractGtSei(frame_.get());
        fromPacket = std::make_shared<const media::FrameGtParts>(std::move(fallback));
    }
    parts_ = std::move(fromPacket);
    // Maps were finalized before publication by makeGtParts. Revalidating
    // them here would mutate storage the worker may already be reading.
    // Only the bbox/IMU rule depends on the decoded dimensions.
    if (media::gtNeedsFrameMismatch(parts_->bbox, parts_->source,
                                   frame_->width, frame_->height)) {
        frameBbox_ = parts_->bbox;
        media::validateGtForFrame(*frameBbox_, parts_->source,
                                 frame_->width, frame_->height);
    }
}

VideoFrame::~VideoFrame() = default;

std::shared_ptr<const VideoFrame> VideoFrame::cloneFrom(
    const AVFrame* source, std::shared_ptr<const media::FrameGtParts> fromPacket) {
    if (source == nullptr) {
        throw std::invalid_argument("VideoFrame::cloneFrom received a null AVFrame");
    }
    if (source->format != AV_PIX_FMT_VULKAN) {
        throw std::runtime_error("Decoded-frame CPU/software fallback is forbidden: expected AV_PIX_FMT_VULKAN");
    }

    OwnedFrame clone(av_frame_clone(source));
    if (!clone) {
        throw std::bad_alloc{};
    }

    return std::shared_ptr<const VideoFrame>(new VideoFrame(std::move(clone), std::move(fromPacket)));
}

AVVkFrame* VideoFrame::vkFrame() const noexcept {
    if (frame_ == nullptr || frame_->format != AV_PIX_FMT_VULKAN) {
        return nullptr;
    }
    return reinterpret_cast<AVVkFrame*>(frame_->data[0]);
}

} // namespace reg::video
