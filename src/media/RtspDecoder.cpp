#include "media/RtspDecoder.hpp"

#include "media/FfmpegError.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixfmt.h>
}

#include <cerrno>
#include <chrono>
#include <span>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace reg::media {
namespace {

// An idle RTSP/UDP demuxer may block indefinitely, or return EAGAIN without
// ever reporting a broken MediaMTX session. These bounds turn silence into
// a recoverable decoder error and allow the outer reconnect loop to run.
constexpr auto kRtspOpenTimeout = std::chrono::seconds{12};
constexpr auto kRtspCloseTimeout = std::chrono::seconds{3};
constexpr auto kRtspPacketSilenceTimeout = std::chrono::seconds{5};

AVPixelFormat selectVulkanFormat(AVCodecContext*, const AVPixelFormat* formats) {
    for (const AVPixelFormat* current = formats; *current != AV_PIX_FMT_NONE; ++current) {
        if (*current == AV_PIX_FMT_VULKAN) {
            return *current;
        }
    }

    // Software fallback is an architecture violation. Returning NONE forces failure.
    return AV_PIX_FMT_NONE;
}

struct PacketDeleter {
    void operator()(AVPacket* packet) const noexcept {
        av_packet_free(&packet);
    }
};

struct FrameDeleter {
    void operator()(AVFrame* frame) const noexcept {
        av_frame_free(&frame);
    }
};

} // namespace

RtspDecoder::RtspDecoder(AVBufferRef* vulkanDevice, RtspDecoderConfig config)
    : config_(std::move(config)) {
    if (vulkanDevice == nullptr) {
        throw std::invalid_argument("RtspDecoder requires a Vulkan AVHWDeviceContext");
    }

    const auto unref = [](AVBufferRef* ref) noexcept { av_buffer_unref(&ref); };
    std::unique_ptr<AVBufferRef, decltype(unref)> device(av_buffer_ref(vulkanDevice), unref);
    if (!device) {
        throw std::bad_alloc{};
    }

    checkFfmpeg(avformat_network_init(), "avformat_network_init");
    vulkanDevice_ = device.release();
}

RtspDecoder::~RtspDecoder() {
    requestStop();
    close();
    av_buffer_unref(&vulkanDevice_);
    avformat_network_deinit();
}

void RtspDecoder::run(
    const RtspDecoderCallbacks& callbacks) {
    if (!callbacks.onFrame) {
        throw std::invalid_argument(
            "RtspDecoder requires an onFrame callback");
    }

    // requestStop() is terminal for this decoder object. Never clear
    // stopRequested_ here: device-loss/application shutdown must not race an
    // automatic reopen of the same decoder object.
    if (stopRequested_.load(
            std::memory_order_acquire)) {
        return;
    }

    try {
        const VideoStreamDescriptorPtr descriptor =
            openInput();
        openDecoder();
        gtPts_.reset();

        if (callbacks.onStreamOpened) {
            callbacks.onStreamOpened(descriptor);
        }

        std::unique_ptr<AVPacket, PacketDeleter>
            packet(av_packet_alloc());
        std::unique_ptr<AVFrame, FrameDeleter>
            frame(av_frame_alloc());

        if (!packet || !frame) {
            throw std::bad_alloc{};
        }

        std::uint64_t packetCount = 0;
        const bool liveRtsp =
            config_.inputKind == VideoInputKind::RtspUdp;
        auto packetDeadline =
            IoDeadline::Clock::now() + kRtspPacketSilenceTimeout;

        while (!stopRequested_.load(
            std::memory_order_acquire)) {
            if (liveRtsp) {
                // This deadline is NOT reset on EAGAIN. Repeated empty reads
                // cannot conceal a dead RTP source from the watchdog.
                ioDeadline_.armUntil(packetDeadline);
            }
            const int result =
                av_read_frame(
                    formatContext_,
                    packet.get());
            const bool timedOut = liveRtsp && ioDeadline_.expired();
            ioDeadline_.disarm();

            if (result == AVERROR_EXIT &&
                stopRequested_.load(
                    std::memory_order_acquire)) {
                break;
            }

            if (timedOut && result < 0) {
                throw std::runtime_error(
                    "RTSP read stalled: no demuxed packets for 5000 ms");
            }

            if (result == AVERROR(EAGAIN)) {
                continue;
            }

            if (result == AVERROR_EOF &&
                config_.inputKind ==
                    VideoInputKind::File) {
                decodePacket(
                    callbacks.onFrame,
                    callbacks.onGtParts,
                    nullptr,
                    frame.get());
                break;
            }

            if (result < 0) {
                throwFfmpegError(
                    "av_read_frame",
                    result);
            }

            ++packetCount;

            if (packet->stream_index ==
                videoStreamIndex_) {
                if (callbacks.onCompressedPacket) {
                    callbacks.onCompressedPacket(
                        CompressedVideoPacket::cloneFrom(
                            packet.get(),
                            descriptor->timeBase()));
                }

                decodePacket(
                    callbacks.onFrame,
                    callbacks.onGtParts,
                    packet.get(),
                    frame.get());
            }

            av_packet_unref(packet.get());
            if (liveRtsp) {
                packetDeadline =
                    IoDeadline::Clock::now() + kRtspPacketSilenceTimeout;
            }
        }

        std::cout
            << "[decoder] session ended after "
            << packetCount
            << " demuxed packets\n";

        close();
    } catch (...) {
        close();
        throw;
    }
}

void RtspDecoder::run(
    const FrameCallback& onFrame) {
    run(RtspDecoderCallbacks{
        .onFrame = onFrame,
    });
}

void RtspDecoder::requestStop() noexcept {
    stopRequested_.store(true, std::memory_order_release);
}

VideoStreamDescriptorPtr RtspDecoder::openInput() {
    close();

    formatContext_ = avformat_alloc_context();
    if (formatContext_ == nullptr) {
        throw std::bad_alloc{};
    }
    formatContext_->interrupt_callback.callback = &RtspDecoder::interruptCallback;
    formatContext_->interrupt_callback.opaque = this;

    AVDictionary* options = nullptr;

    if (config_.inputKind ==
        VideoInputKind::RtspUdp) {
        av_dict_set(
            &options,
            "rtsp_transport",
            "udp",
            0);
        av_dict_set(
            &options,
            "fflags",
            "nobuffer",
            0);
        av_dict_set_int(
            &options,
            "max_delay",
            config_.maxDelayUs,
            0);
        av_dict_set_int(
            &options,
            "reorder_queue_size",
            config_.reorderQueueSize,
            0);
    }

    const bool liveRtsp =
        config_.inputKind == VideoInputKind::RtspUdp;
    if (liveRtsp) {
        ioDeadline_.armUntil(
            IoDeadline::Clock::now() + kRtspOpenTimeout);
    }
    const int openResult =
        avformat_open_input(
            &formatContext_,
            config_.url.c_str(),
            nullptr,
            &options);
    const bool openTimedOut = liveRtsp && ioDeadline_.expired();
    ioDeadline_.disarm();

    // avformat_open_input() may leave the complete option dictionary untouched
    // when opening the input itself fails (for example, when the RTSP server is
    // not running yet). Those entries are not "unsupported options"; the
    // demuxer simply never had a chance to consume them. Only diagnose
    // leftovers after a successful open.
    if (openResult >= 0 && options != nullptr) {
        const AVDictionaryEntry* entry = nullptr;
        while ((entry = av_dict_iterate(options, entry)) != nullptr) {
            std::cerr
                << "[input] unused FFmpeg option: "
                << entry->key
                << '='
                << entry->value
                << '\n';
        }
    }
    av_dict_free(&options);

    if (openTimedOut && openResult < 0) {
        throw std::runtime_error("RTSP open stalled for 12000 ms");
    }
    checkFfmpeg(openResult, "avformat_open_input");

    if (liveRtsp) {
        ioDeadline_.armUntil(
            IoDeadline::Clock::now() + kRtspOpenTimeout);
    }
    const int streamInfoResult =
        avformat_find_stream_info(formatContext_, nullptr);
    const bool infoTimedOut = liveRtsp && ioDeadline_.expired();
    ioDeadline_.disarm();
    if (infoTimedOut && streamInfoResult < 0) {
        throw std::runtime_error("RTSP stream-info stalled for 12000 ms");
    }
    checkFfmpeg(streamInfoResult, "avformat_find_stream_info");

    videoStreamIndex_ = av_find_best_stream(
        formatContext_,
        AVMEDIA_TYPE_VIDEO,
        -1,
        -1,
        nullptr,
        0);
    checkFfmpeg(videoStreamIndex_, "av_find_best_stream(video)");

    const AVCodecParameters* parameters = formatContext_->streams[videoStreamIndex_]->codecpar;
    if (parameters->codec_id != AV_CODEC_ID_H264) {
        throw std::runtime_error("The MVP accepts H.264 only");
    }

    std::cout
        << (config_.inputKind == VideoInputKind::RtspUdp
                ? "[rtsp] connected: "
                : "[file] opened: ")
        << config_.url
        << '\n';
    std::cout
        << "[input] coded size: "
        << parameters->width
        << 'x'
        << parameters->height
        << '\n';

    const AVStream* videoStream =
        formatContext_->streams[videoStreamIndex_];

    return VideoStreamDescriptor::cloneFrom(
        parameters,
        videoStream->time_base);
}

void RtspDecoder::openDecoder() {
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    if (codec == nullptr) {
        throw std::runtime_error("FFmpeg H.264 decoder is unavailable");
    }

    bool vulkanHwConfigFound = false;
    for (int index = 0;; ++index) {
        const AVCodecHWConfig* hwConfig = avcodec_get_hw_config(codec, index);
        if (hwConfig == nullptr) {
            break;
        }
        if (hwConfig->pix_fmt == AV_PIX_FMT_VULKAN &&
            (hwConfig->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) != 0) {
            vulkanHwConfigFound = true;
            break;
        }
    }
    if (!vulkanHwConfigFound) {
        throw std::runtime_error(
            "The selected FFmpeg H.264 decoder does not expose AV_PIX_FMT_VULKAN via a HW device context");
    }

    codecContext_ = avcodec_alloc_context3(codec);
    if (codecContext_ == nullptr) {
        throw std::bad_alloc{};
    }

    const AVCodecParameters* parameters = formatContext_->streams[videoStreamIndex_]->codecpar;
    checkFfmpeg(avcodec_parameters_to_context(codecContext_, parameters), "avcodec_parameters_to_context");
    // FFmpeg demuxers commonly provide Annex-B AUs, while avcC sets an
    // explicit length-prefix size. Never infer framing by scanning payloads.
    gtAuFraming_ = AuNalFraming::AnnexB;
    if (codecContext_->extradata && codecContext_->extradata_size >= 5 &&
        codecContext_->extradata[0] == 1U) {
        const unsigned width=(codecContext_->extradata[4] & 0x03U)+1U;
        if (width==1U) gtAuFraming_=AuNalFraming::Avcc1;
        else if (width==2U) gtAuFraming_=AuNalFraming::Avcc2;
        else if (width==4U) gtAuFraming_=AuNalFraming::Avcc4;
        else throw std::runtime_error("Unsupported avcC NAL length prefix");
    }

    codecContext_->hw_device_ctx = av_buffer_ref(vulkanDevice_);
    if (codecContext_->hw_device_ctx == nullptr) {
        throw std::bad_alloc{};
    }

    codecContext_->get_format = &selectVulkanFormat;
    codecContext_->extra_hw_frames = config_.extraHwFrames;
    codecContext_->flags |= AV_CODEC_FLAG_LOW_DELAY;

    checkFfmpeg(avcodec_open2(codecContext_, codec, nullptr), "avcodec_open2(H.264 Vulkan)");

    std::cout << "[decoder] opened H.264 decoder with extra_hw_frames="
              << config_.extraHwFrames << '\n';
}

void RtspDecoder::close() noexcept {
    ioDeadline_.disarm();
    if (codecContext_ != nullptr) {
        avcodec_free_context(&codecContext_);
    }
    if (formatContext_ != nullptr) {
        // RTSP TEARDOWN may itself perform network I/O after a relay crash.
        // Keep the FFmpeg interrupt mechanism armed through session cleanup.
        if (config_.inputKind == VideoInputKind::RtspUdp) {
            ioDeadline_.armUntil(
                IoDeadline::Clock::now() + kRtspCloseTimeout);
        }
        avformat_close_input(&formatContext_);
        ioDeadline_.disarm();
    }
    videoStreamIndex_ = -1;
    gtPts_.reset();
}

void RtspDecoder::decodePacket(
    const FrameCallback& onFrame,
    const std::function<void(std::shared_ptr<const FrameGtParts>)>& onGtParts,
    AVPacket* packet,
    AVFrame* frame) {
    const auto drainFrames = [&]() {
        while (true) {
            const int receiveResult = avcodec_receive_frame(codecContext_, frame);
            if (receiveResult == AVERROR(EAGAIN) || receiveResult == AVERROR_EOF) {
                return;
            }
            checkFfmpeg(receiveResult, "avcodec_receive_frame");

            if (frame->format != AV_PIX_FMT_VULKAN) {
                throw std::runtime_error(
                    "Decoder returned a non-Vulkan frame. CPU/software decode fallback is forbidden.");
            }

            // AVFrame is presentation ordered; packet order is not.
            // A PTS hit must not override independently decoded RGF1.
            // Best-effort PTS alone is not proof of identity.
            const bool usedBestEffort=frame->pts==AV_NOPTS_VALUE &&
                frame->best_effort_timestamp!=AV_NOPTS_VALUE;
            const auto decodedIdentity=extractFrameIdentity(frame);
            const auto decodedKey=decodedIdentity ?
                std::optional<FrameKey>{decodedIdentity->key} : std::nullopt;
            const auto pts=usedBestEffort ? frame->best_effort_timestamp : frame->pts;
            auto gt=gtPts_.take(pts,GtPtsAssociation::Clock::now(),
                                decodedKey,usedBestEffort);
            onFrame(video::VideoFrame::cloneFrom(frame, std::move(gt)));
            av_frame_unref(frame);
        }
    };

    std::shared_ptr<const FrameGtParts> packetGt;
    if (packet != nullptr && packet->size > 0 && packet->data != nullptr) {
        // Do this before hardware decode strips extra unregistered-SEI entries.
        // Parsing owns compressed bytes only; never maps an AVVkFrame to CPU.
        const auto bytes=std::span<const std::uint8_t>(
            packet->data,static_cast<std::size_t>(packet->size));
        auto au=parseH264AccessUnitSei(bytes,gtAuFraming_);
        bool hasGt=au.malformed || au.oversized;
        for(const auto& entry:au.payloads) hasGt=hasGt || entry.has_value();
        for(bool conflict:au.conflicts) hasGt=hasGt || conflict;
        if (hasGt) {
            try {
                auto gtParts=makeGtParts(std::move(au));
                // The worker owns only immutable compressed map data.
                // Enqueue now, allowing metric map decode to overlap the
                // subsequent FFmpeg/Vulkan hardware video decode.
                if(onGtParts) onGtParts(gtParts);
                packetGt=std::move(gtParts);
            } catch (...) {
                // Optional GT metadata must not abort RGB decoding.
                gtPts_.reset();
            }
        }
    }
    int sendResult = avcodec_send_packet(codecContext_, packet);
    if (sendResult == AVERROR(EAGAIN)) {
        drainFrames();
        sendResult = avcodec_send_packet(codecContext_, packet);
    }
    checkFfmpeg(sendResult, "avcodec_send_packet");
    // Register only once the AU is accepted: an EAGAIN drain can emit
    // earlier frames while this packet has not entered the decoder.
    if (packetGt) {
        try {
            gtPts_.remember(packet->pts,std::move(packetGt),
                            static_cast<std::size_t>(packet->size));
        } catch (...) {
            gtPts_.reset(); // Optional GT must not interrupt RGB decoding.
        }
    }
    drainFrames();
}

int RtspDecoder::interruptCallback(void* opaque) {
    const auto* self = static_cast<const RtspDecoder*>(opaque);
    return (self->stopRequested_.load(std::memory_order_acquire) ||
            self->ioDeadline_.expired()) ? 1 : 0;
}

} // namespace reg::media
