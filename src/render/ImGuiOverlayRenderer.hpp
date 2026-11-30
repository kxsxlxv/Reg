#pragma once

#include "render/OverlayPrimitives.hpp"
#include "render/VideoOverlayRecorder.hpp"
#include "vtr/VtrFrame.hpp"

#include <memory>

namespace reg::vulkan {
class Swapchain;
class VulkanContext;
}

namespace reg::render {

class ImGuiOverlayRenderer final : public VideoOverlayRecorder {
public:
    ImGuiOverlayRenderer(
        const vulkan::VulkanContext& vulkan,
        const vulkan::Swapchain& initialSwapchain);
    ~ImGuiOverlayRenderer() override;

    ImGuiOverlayRenderer(const ImGuiOverlayRenderer&) = delete;
    ImGuiOverlayRenderer& operator=(const ImGuiOverlayRenderer&) = delete;

    void prepare(
        const OverlayScene& scene,
        const vulkan::Swapchain& swapchain);

    bool prepareVtr(std::shared_ptr<const vtr::Frame> frame,const vtr::Catalog& catalog,
        media::FrameKey expected,const video::VideoTransform& transform,
        const vulkan::Swapchain& swapchain);

    // Prepares a centered Material Symbols + Roboto no-signal indication. The
    // caller records it over a black BlankRenderer pass; this does not stop or
    // restart either the RTSP decoder or the CVM1 receiver. Subtitle is optional.
    void prepareNoSignal(
        const vulkan::Swapchain& swapchain,
        const char* subtitle = nullptr);

    void preRecord(VkCommandBuffer commandBuffer,std::size_t slot) override;
    void record(
        VkCommandBuffer commandBuffer,
        VkFormat colorAttachmentFormat,
        VkExtent2D framebufferExtent) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace reg::render