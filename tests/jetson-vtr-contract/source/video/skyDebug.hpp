#pragma once

#include <cstdint>

namespace vision {

struct SkyDebugOptions {
    bool enabled = false;
    bool mask = true;
    bool skyBoundary = true;
    bool contextBoundary = true;
    bool guardBoundary = true;
    bool probability = true;
    bool canny = true;
    bool density = true;
    bool details = true;
    bool exact = false;
    unsigned waitMs = 35;
    // Legacy defaults; native VTR mode supplies catalogue RGB and opacity.
    std::uint8_t maskRed=36,maskGreen=122,maskBlue=255,maskAlpha=58;

    [[nodiscard]] bool maps() const noexcept
    {
        return enabled && (mask || skyBoundary || contextBoundary || guardBoundary ||
                           probability || canny || density);
    }
};

enum SkyDebugBits : unsigned {
    rawSky = 1,
    contextSky = 2,
    safeSky = 4,
    cannyEdge = 8,
};

// The shared snapshot owns the backing GPU allocation. Pixels are read-only
// after publication, and the detector will reuse a slot only when unreferenced.
struct SkyDebugFrame {
    const std::uint32_t* pixels = nullptr;
    int mapWidth = 0;
    int mapHeight = 0;
    int workWidth = 0;
    int workHeight = 0;
    int candidates = 0;
    int topArea = 0;
    float topSky = 0;
    float topDensity = 0;
    float postprocessMs = 0;
};

} // namespace vision
