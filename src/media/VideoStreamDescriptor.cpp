#include "media/VideoStreamDescriptor.hpp"

extern "C" {
#include <libavcodec/codec_par.h>
}

#include <new>
#include <stdexcept>
#include <utility>

namespace reg::media {

VideoStreamDescriptor::VideoStreamDescriptor(
    AVCodecParameters* parameters,
    AVRational timeBase) noexcept
    : parameters_(parameters),
      timeBase_(timeBase) {}

VideoStreamDescriptor::~VideoStreamDescriptor() {
    avcodec_parameters_free(&parameters_);
}

std::shared_ptr<const VideoStreamDescriptor>
VideoStreamDescriptor::cloneFrom(
    const AVCodecParameters* parameters,
    AVRational timeBase) {
    if (parameters == nullptr) {
        throw std::invalid_argument(
            "VideoStreamDescriptor requires codec parameters");
    }

    const auto freeParameters = [](AVCodecParameters* value) noexcept {
        avcodec_parameters_free(&value);
    };
    std::unique_ptr<AVCodecParameters, decltype(freeParameters)> clone(
        avcodec_parameters_alloc(), freeParameters);
    if (clone == nullptr) {
        throw std::bad_alloc{};
    }

    const int result =
        avcodec_parameters_copy(
            clone.get(),
            parameters);
    if (result < 0) {
        throw std::runtime_error(
            "avcodec_parameters_copy failed");
    }

    auto owner = std::unique_ptr<VideoStreamDescriptor>(
        new VideoStreamDescriptor(clone.get(), timeBase));
    clone.release();
    return std::shared_ptr<const VideoStreamDescriptor>(std::move(owner));
}

} // namespace reg::media
