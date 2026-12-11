#pragma once

#include "media/CompressedVideoPacket.hpp"
#include "media/IoDeadline.hpp"
#include "media/GtAccessUnit.hpp"
#include "media/VideoStreamDescriptor.hpp"
#include "video/VideoFrame.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

struct AVBufferRef;
struct AVCodecContext;
struct AVFormatContext;
struct AVFrame;
struct AVPacket;

namespace reg::media {

enum class VideoInputKind {
    RtspUdp,
    File,
};

struct RtspDecoderConfig {
    std::string url;
    VideoInputKind inputKind{VideoInputKind::RtspUdp};
    std::int64_t maxDelayUs{0};
    int reorderQueueSize{0};
    int extraHwFrames{32};
};

struct RtspDecoderCallbacks {
    std::function<void(
        VideoStreamDescriptorPtr)> onStreamOpened;

    std::function<void(
        CompressedVideoPacketPtr)> onCompressedPacket;

    // Called with immutable compressed GT after SEI parsing but BEFORE
    // hardware decode. Off-path map inflation can overlap Vulkan decode.
    std::function<void(
        std::shared_ptr<const FrameGtParts>)> onGtParts;

    std::function<void(
        video::VideoFramePtr)> onFrame;
};

class RtspDecoder final {
public:
    using FrameCallback =
        std::function<void(video::VideoFramePtr)>;

    RtspDecoder(
        AVBufferRef* vulkanDevice,
        RtspDecoderConfig config);
    ~RtspDecoder();

    RtspDecoder(const RtspDecoder&) = delete;
    RtspDecoder& operator=(
        const RtspDecoder&) = delete;

    void run(const RtspDecoderCallbacks& callbacks);

    // Compatibility convenience for decode-only consumers.
    void run(const FrameCallback& onFrame);

    void requestStop() noexcept;

    [[nodiscard]] auto gtPtsStats() const noexcept { return gtPts_.stats(); }

private:
    VideoStreamDescriptorPtr openInput();
    void openDecoder();
    void close() noexcept;

    void decodePacket(
        const FrameCallback& onFrame,
        const std::function<void(std::shared_ptr<const FrameGtParts>)>& onGtParts,
        AVPacket* packet,
        AVFrame* frame);

    static int interruptCallback(void* opaque);

    AVBufferRef* vulkanDevice_{nullptr};
    RtspDecoderConfig config_;

    AVFormatContext* formatContext_{nullptr};
    AVCodecContext* codecContext_{nullptr};
    int videoStreamIndex_{-1};
    AuNalFraming gtAuFraming_{AuNalFraming::AnnexB};
    GtPtsAssociation gtPts_;

    std::atomic_bool stopRequested_{false};
    IoDeadline ioDeadline_{};
};

} // namespace reg::media
