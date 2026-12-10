#include "media/CompressedVideoPacket.hpp"

extern "C" {
#include <libavcodec/packet.h>
}

#include <new>
#include <stdexcept>
#include <utility>

namespace reg::media {

CompressedVideoPacket::CompressedVideoPacket(
    AVPacket* packet,
    AVRational timeBase,
    std::chrono::steady_clock::time_point receivedAt) noexcept
    : packet_(packet),
      timeBase_(timeBase),
      receivedAt_(receivedAt) {}

CompressedVideoPacket::~CompressedVideoPacket() {
    av_packet_free(&packet_);
}

std::shared_ptr<const CompressedVideoPacket>
CompressedVideoPacket::cloneFrom(
    const AVPacket* packet,
    AVRational timeBase) {
    return cloneFrom(
        packet,
        timeBase,
        std::chrono::steady_clock::now());
}

std::shared_ptr<const CompressedVideoPacket>
CompressedVideoPacket::cloneFrom(
    const AVPacket* packet,
    AVRational timeBase,
    std::chrono::steady_clock::time_point receivedAt) {
    if (packet == nullptr) {
        throw std::invalid_argument(
            "CompressedVideoPacket requires AVPacket");
    }

    const auto freePacket = [](AVPacket* value) noexcept { av_packet_free(&value); };
    std::unique_ptr<AVPacket, decltype(freePacket)> clone(av_packet_clone(packet), freePacket);
    if (clone == nullptr) {
        throw std::bad_alloc{};
    }

    auto owner = std::unique_ptr<CompressedVideoPacket>(
        new CompressedVideoPacket(clone.get(), timeBase, receivedAt));
    clone.release();
    return std::shared_ptr<const CompressedVideoPacket>(std::move(owner));
}

bool CompressedVideoPacket::keyFrame() const noexcept {
    return packet_ != nullptr &&
           (packet_->flags & AV_PKT_FLAG_KEY) != 0;
}

} // namespace reg::media
