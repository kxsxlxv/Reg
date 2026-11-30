#pragma once
#include "vtr/VtrScene.hpp"
#include "vulkan/VulkanError.hpp"
#include <imgui.h>
#include <imgui_impl_vulkan.h>
#include <array>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace reg::render {
// An R8 coverage image is sampled as (1,1,1,R). ImGui multiplies it by
// catalogue RGB/opacity, preserving interleaved vector/raster z-order.
// All uploads are recorded in the existing video command buffer before the
// rendering pass. Each slot is reused only after its video fence retires.
class VtrRasterTextures {
public:
    static constexpr std::size_t kSlots=2,kMaxLayers=16;
    VtrRasterTextures(VkPhysicalDevice physical,VkDevice device):physical_(physical),device_(device){}
    VtrRasterTextures(const VtrRasterTextures&)=delete;
    VtrRasterTextures& operator=(const VtrRasterTextures&)=delete;
    ~VtrRasterTextures(){clear();} // caller must have retired both slots
    void clear() noexcept {
        for(auto& slot:slots_){for(auto& t:slot)destroy(t);slot.clear();}
    }
    void beginSlot(std::size_t slot,std::size_t count){
        if(slot>=kSlots)throw std::invalid_argument("VTR GPU slot");
        current_=&slots_[slot];used_=0;
        count=std::min(count,kMaxLayers);
        while(current_->size()>count){destroy(current_->back());current_->pop_back();}
        current_->resize(count);
    }
    ImTextureID upload(VkCommandBuffer cmd,const vtr::SceneRaster& raster){
        if(!current_||used_>=current_->size())return ImTextureID_Invalid;
        if(!raster.width||!raster.height||std::uint64_t(raster.width)*raster.height!=raster.samples.size()||
            raster.samples.size()>vtr::kSceneMaxRasterBytes)return ImTextureID_Invalid;
        auto& t=(*current_)[used_++];
        ensure(t,raster.width,raster.height);
        std::memcpy(t.mapped,raster.samples.data(),raster.samples.size());
        VkImageMemoryBarrier2 toCopy{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
        toCopy.srcStageMask=t.layout==VK_IMAGE_LAYOUT_UNDEFINED?VK_PIPELINE_STAGE_2_NONE:VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        toCopy.srcAccessMask=t.layout==VK_IMAGE_LAYOUT_UNDEFINED?VK_ACCESS_2_NONE:VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        toCopy.dstStageMask=VK_PIPELINE_STAGE_2_TRANSFER_BIT;toCopy.dstAccessMask=VK_ACCESS_2_TRANSFER_WRITE_BIT;
        toCopy.oldLayout=t.layout;toCopy.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toCopy.srcQueueFamilyIndex=toCopy.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        toCopy.image=t.image;toCopy.subresourceRange=range();
        VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.imageMemoryBarrierCount=1;dependency.pImageMemoryBarriers=&toCopy;
        vkCmdPipelineBarrier2(cmd,&dependency);
        VkBufferImageCopy copy{};copy.imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.layerCount=1;copy.imageExtent={raster.width,raster.height,1};
        vkCmdCopyBufferToImage(cmd,t.staging,t.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
        auto toSample=toCopy;toSample.srcStageMask=VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        toSample.srcAccessMask=VK_ACCESS_2_TRANSFER_WRITE_BIT;toSample.dstStageMask=VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        toSample.dstAccessMask=VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        toSample.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;toSample.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        dependency.pImageMemoryBarriers=&toSample;vkCmdPipelineBarrier2(cmd,&dependency);
        t.layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        return (ImTextureID)(intptr_t)t.descriptor;
    }
private:
    struct Texture{
        VkImage image{};VkDeviceMemory memory{};VkImageView view{};
        VkBuffer staging{};VkDeviceMemory stagingMemory{};void* mapped{};
        VkDescriptorSet descriptor{};std::uint32_t width{},height{};
        VkImageLayout layout{VK_IMAGE_LAYOUT_UNDEFINED};
    };
    static VkImageSubresourceRange range(){return {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};}
    std::uint32_t memoryType(std::uint32_t bits,VkMemoryPropertyFlags flags) const {
        VkPhysicalDeviceMemoryProperties props{};vkGetPhysicalDeviceMemoryProperties(physical_,&props);
        for(std::uint32_t i=0;i<props.memoryTypeCount;++i)
            if((bits&(1U<<i))&&(props.memoryTypes[i].propertyFlags&flags)==flags)return i;
        throw std::runtime_error("No VTR texture memory type");
    }
    void destroy(Texture& t) noexcept{
        if(t.descriptor)ImGui_ImplVulkan_RemoveTexture(t.descriptor);
        if(t.mapped)vkUnmapMemory(device_,t.stagingMemory);
        if(t.staging)vkDestroyBuffer(device_,t.staging,nullptr);
        if(t.stagingMemory)vkFreeMemory(device_,t.stagingMemory,nullptr);
        if(t.view)vkDestroyImageView(device_,t.view,nullptr);
        if(t.image)vkDestroyImage(device_,t.image,nullptr);
        if(t.memory)vkFreeMemory(device_,t.memory,nullptr);
        t={};
    }
    void ensure(Texture& t,std::uint32_t width,std::uint32_t height){
        if(t.image&&t.width==width&&t.height==height)return;
        destroy(t);
        try{
            VkFormatProperties format{};vkGetPhysicalDeviceFormatProperties(physical_,VK_FORMAT_R8_UNORM,&format);
            constexpr auto required=VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
            if((format.optimalTilingFeatures&required)!=required)throw std::runtime_error("VTR R8 texture unsupported");
            VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            image.imageType=VK_IMAGE_TYPE_2D;image.format=VK_FORMAT_R8_UNORM;image.extent={width,height,1};
            image.mipLevels=1;image.arrayLayers=1;image.samples=VK_SAMPLE_COUNT_1_BIT;
            image.tiling=VK_IMAGE_TILING_OPTIMAL;image.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
            image.sharingMode=VK_SHARING_MODE_EXCLUSIVE;image.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
            vulkan::checkVk(vkCreateImage(device_,&image,nullptr,&t.image),"vkCreateImage(VTR R8)");
            VkMemoryRequirements req{};vkGetImageMemoryRequirements(device_,t.image,&req);
            VkMemoryAllocateInfo mem{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            mem.allocationSize=req.size;mem.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            vulkan::checkVk(vkAllocateMemory(device_,&mem,nullptr,&t.memory),"vkAllocateMemory(VTR image)");
            vulkan::checkVk(vkBindImageMemory(device_,t.image,t.memory,0),"vkBindImageMemory(VTR)");
            VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            view.image=t.image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=VK_FORMAT_R8_UNORM;
            view.components={VK_COMPONENT_SWIZZLE_ONE,VK_COMPONENT_SWIZZLE_ONE,VK_COMPONENT_SWIZZLE_ONE,VK_COMPONENT_SWIZZLE_R};
            view.subresourceRange=range();
            vulkan::checkVk(vkCreateImageView(device_,&view,nullptr,&t.view),"vkCreateImageView(VTR)");
            const VkDeviceSize bytes=VkDeviceSize(width)*height;
            VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            buffer.size=bytes;buffer.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;buffer.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
            vulkan::checkVk(vkCreateBuffer(device_,&buffer,nullptr,&t.staging),"vkCreateBuffer(VTR staging)");
            vkGetBufferMemoryRequirements(device_,t.staging,&req);
            mem.allocationSize=req.size;mem.memoryTypeIndex=memoryType(req.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            vulkan::checkVk(vkAllocateMemory(device_,&mem,nullptr,&t.stagingMemory),"vkAllocateMemory(VTR staging)");
            vulkan::checkVk(vkBindBufferMemory(device_,t.staging,t.stagingMemory,0),"vkBindBufferMemory(VTR)");
            vulkan::checkVk(vkMapMemory(device_,t.stagingMemory,0,bytes,0,&t.mapped),"vkMapMemory(VTR)");
            t.descriptor=ImGui_ImplVulkan_AddTexture(t.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            if(!t.descriptor)throw std::runtime_error("VTR texture descriptor allocation");
            t.width=width;t.height=height;
        }catch(...){destroy(t);throw;}
    }
    VkPhysicalDevice physical_;VkDevice device_;
    std::array<std::vector<Texture>,kSlots> slots_{};
    std::vector<Texture>* current_{};std::size_t used_{};
};
} // namespace reg::render
