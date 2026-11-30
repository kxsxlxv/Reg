#pragma once

#include <vulkan/vulkan.h>
#include <cstddef>

namespace reg::render {

class VideoOverlayRecorder {
public:
    virtual ~VideoOverlayRecorder() = default;

    // Called outside the rendering pass after the matching slot fence retires.
    virtual void preRecord(VkCommandBuffer,std::size_t) {}

    virtual void record(
        VkCommandBuffer commandBuffer,
        VkFormat colorAttachmentFormat,
        VkExtent2D framebufferExtent) = 0;
};

} // namespace reg::render
