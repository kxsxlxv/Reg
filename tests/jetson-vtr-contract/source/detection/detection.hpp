#pragma once

#include "core/frameInfo.hpp"

#include <cstdint>
#include <vector>
#include <optional>
#include <memory>

namespace vision
{
struct MotSnapshot;
struct SkyDebugFrame;

// Bounding boxes use pixel coordinates in the ORIGINAL decoded frame.
// x2/y2 are right/bottom edges, not width/height; classId is model-defined.
struct Detection
{
    float x1 = 0.0F;
    float y1 = 0.0F;
    float x2 = 0.0F;
    float y2 = 0.0F;
    float confidence = 0.0F;
    std::int32_t classId = -1;
};

struct DetectionResult
{
    FrameInfo frame;
    std::vector<Detection> detections;
    float preprocessKernelMs = 0.0F;
    float inferenceMs = 0.0F;
    float copyMs = 0.0F;
    double wallMs = 0.0;
    std::shared_ptr<const SkyDebugFrame> skyDebug;
};

struct TrackedObject
{
    Detection box;
    std::uint64_t id = 0;
    bool selectedSot = false;
};

struct SotObservation
{
    Detection box;
    bool active = false;
    bool lost = false;
    double wallMs = 0;
    float inferenceMs = 0;
};
struct DetectionEvent
{
    std::int64_t detectorBeginNs = 0;
    std::int64_t detectorEndNs = 0;
    std::optional<SotObservation> sot;
    double processingAgeMs = 0;

    bool motActive = false;
    std::vector<TrackedObject> tracks;
    double motMs = 0;

    DetectionResult result;
    double queueWaitMs = 0.0;
    double ageAfterPullMs = 0.0;
    std::shared_ptr<const MotSnapshot> motSnapshot;
};

} // namespace vision
