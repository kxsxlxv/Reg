#include "video/FrameSynchronizer.hpp"

#include <utility>

namespace reg::video {

SyncDecision FrameSynchronizer::next(
    std::chrono::steady_clock::time_point now) {
    auto due = frames_.takeDue(now);
    if (!due) {
        return {};
    }

    auto metadata = metadata_?metadata_->take(due->key):metadata::FrameMetadataPtr{};
    auto scene = vtr_?vtr_->take(due->key):vtr::FramePtr{};
    if(scene && due->video &&
       (scene->scene.width!=static_cast<std::uint32_t>(due->video->width())||
        scene->scene.height!=static_cast<std::uint32_t>(due->video->height())))scene.reset();
    if (!metadata&&!scene) {
        return SyncDecision{
            .type = SyncDecisionType::DropMissingMetadata,
            .frame = std::nullopt,
            .droppedKey = due->key,
            .droppedDeadline = due->deadline,
        };
    }

    return SyncDecision{
        .type = SyncDecisionType::Present,
        .frame = SynchronizedFrame{
            .buffered = std::move(*due),
            .metadata = std::move(metadata),
            .vtrFrame = std::move(scene),
        },
        .droppedKey = std::nullopt,
        .droppedDeadline = std::nullopt,
    };
}

} // namespace reg::video
