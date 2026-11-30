// Real offscreen Vulkan acceptance. No window, decoder, or Jetson required.
// Exercises production R8 upload, swizzled views, ImGui descriptors and
// interleaved z-order; reads actual framebuffer bytes after submission.
#include "render/VtrRasterTextures.hpp"
#include "vtr/VtrSceneDraw.hpp"
#include "capture/BmpWriter.hpp"
#include "vulkan/VulkanError.hpp"
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>
#include <cmath>

using reg::vulkan::checkVk;
namespace {
constexpr std::uint32_t W=1920,H=1080;
constexpr VkFormat Format=VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkDeviceSize Size=VkDeviceSize(W)*H*4;
struct Context {
    VkInstance instance{};VkPhysicalDevice physical{};VkDevice device{};VkQueue queue{};
    std::uint32_t family{};VkDescriptorPool descriptors{};VkCommandPool pool{};
    VkCommandBuffer cmd{};VkFence fence{};
    VkImage target{};VkDeviceMemory targetMemory{};VkImageView view{};
    VkBuffer readback{};VkDeviceMemory readbackMemory{};void* mapped{};
    ImGuiContext* gui{};bool backend{};
    std::unique_ptr<reg::render::VtrRasterTextures> textures;
    ~Context(){
        if(device)vkDeviceWaitIdle(device);
        if(gui)ImGui::SetCurrentContext(gui);
        textures.reset();
        if(backend)ImGui_ImplVulkan_Shutdown();
        if(gui)ImGui::DestroyContext(gui);
        if(mapped)vkUnmapMemory(device,readbackMemory);
        if(readback)vkDestroyBuffer(device,readback,nullptr);
        if(readbackMemory)vkFreeMemory(device,readbackMemory,nullptr);
        if(view)vkDestroyImageView(device,view,nullptr);
        if(target)vkDestroyImage(device,target,nullptr);
        if(targetMemory)vkFreeMemory(device,targetMemory,nullptr);
        if(fence)vkDestroyFence(device,fence,nullptr);
        if(pool)vkDestroyCommandPool(device,pool,nullptr);
        if(descriptors)vkDestroyDescriptorPool(device,descriptors,nullptr);
        if(device)vkDestroyDevice(device,nullptr);
        if(instance)vkDestroyInstance(instance,nullptr);
    }
    std::uint32_t memType(std::uint32_t bits,VkMemoryPropertyFlags flags){
        VkPhysicalDeviceMemoryProperties p{};vkGetPhysicalDeviceMemoryProperties(physical,&p);
        for(std::uint32_t i=0;i<p.memoryTypeCount;++i)
            if((bits&(1U<<i))&&(p.memoryTypes[i].propertyFlags&flags)==flags)return i;
        throw std::runtime_error("No offscreen memory type");
    }
    void init(){
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.pApplicationName="Reg VTR offscreen";
        app.apiVersion=VK_API_VERSION_1_3;
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ci.pApplicationInfo=&app;
        checkVk(vkCreateInstance(&ci,nullptr,&instance),"offscreen instance");
        std::uint32_t count=0;checkVk(vkEnumeratePhysicalDevices(instance,&count,nullptr),"enumerate GPU");
        std::vector<VkPhysicalDevice> devices(count);checkVk(vkEnumeratePhysicalDevices(instance,&count,devices.data()),"enumerate GPU");
        int score=-1;
        for(auto candidate:devices){
            VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(candidate,&props);
            if(props.apiVersion<VK_API_VERSION_1_3)continue;
            VkPhysicalDeviceVulkan13Features features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
            VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};query.pNext=&features;
            vkGetPhysicalDeviceFeatures2(candidate,&query);
            if(!features.dynamicRendering||!features.synchronization2)continue;
            std::uint32_t n=0;vkGetPhysicalDeviceQueueFamilyProperties(candidate,&n,nullptr);
            std::vector<VkQueueFamilyProperties> families(n);vkGetPhysicalDeviceQueueFamilyProperties(candidate,&n,families.data());
            for(std::uint32_t i=0;i<n;++i)if(families[i].queueCount&&(families[i].queueFlags&VK_QUEUE_GRAPHICS_BIT)){
                int rank=props.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU?3:props.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU?2:1;
                if(rank>score){physical=candidate;family=i;score=rank;}break;
            }
        }
        if(!physical)throw std::runtime_error("No Vulkan 1.3 graphics device with dynamic rendering/sync2");
        VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(physical,&props);
        std::cout<<"Offscreen Vulkan device: "<<props.deviceName<<"\n";
        float priority=1;
        VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};q.queueFamilyIndex=family;q.queueCount=1;q.pQueuePriorities=&priority;
        VkPhysicalDeviceVulkan13Features features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        features.dynamicRendering=VK_TRUE;features.synchronization2=VK_TRUE;
        VkDeviceCreateInfo d{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};d.pNext=&features;d.queueCreateInfoCount=1;d.pQueueCreateInfos=&q;
        checkVk(vkCreateDevice(physical,&d,nullptr,&device),"offscreen device");vkGetDeviceQueue(device,family,0,&queue);
        VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,64},{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,64},{VK_DESCRIPTOR_TYPE_SAMPLER,16}};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};dp.flags=VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        dp.maxSets=128;dp.poolSizeCount=3;dp.pPoolSizes=sizes;checkVk(vkCreateDescriptorPool(device,&dp,nullptr,&descriptors),"offscreen descriptors");
        VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};cp.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;cp.queueFamilyIndex=family;
        checkVk(vkCreateCommandPool(device,&cp,nullptr,&pool),"offscreen command pool");
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ca.commandPool=pool;ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ca.commandBufferCount=1;
        checkVk(vkAllocateCommandBuffers(device,&ca,&cmd),"offscreen command buffer");
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};checkVk(vkCreateFence(device,&fc,nullptr,&fence),"offscreen fence");
        VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};image.imageType=VK_IMAGE_TYPE_2D;image.format=Format;image.extent={W,H,1};
        image.mipLevels=1;image.arrayLayers=1;image.samples=VK_SAMPLE_COUNT_1_BIT;image.tiling=VK_IMAGE_TILING_OPTIMAL;
        image.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;image.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        checkVk(vkCreateImage(device,&image,nullptr,&target),"offscreen image");
        VkMemoryRequirements req{};vkGetImageMemoryRequirements(device,target,&req);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};alloc.allocationSize=req.size;alloc.memoryTypeIndex=memType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        checkVk(vkAllocateMemory(device,&alloc,nullptr,&targetMemory),"offscreen image memory");checkVk(vkBindImageMemory(device,target,targetMemory,0),"offscreen image bind");
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};vi.image=target;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=Format;vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        checkVk(vkCreateImageView(device,&vi,nullptr,&view),"offscreen view");
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bi.size=Size;bi.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;bi.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        checkVk(vkCreateBuffer(device,&bi,nullptr,&readback),"offscreen readback");vkGetBufferMemoryRequirements(device,readback,&req);
        alloc.allocationSize=req.size;alloc.memoryTypeIndex=memType(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        checkVk(vkAllocateMemory(device,&alloc,nullptr,&readbackMemory),"offscreen readback memory");
        checkVk(vkBindBufferMemory(device,readback,readbackMemory,0),"offscreen readback bind");
        checkVk(vkMapMemory(device,readbackMemory,0,Size,0,&mapped),"offscreen map");
        gui=ImGui::CreateContext();ImGui::SetCurrentContext(gui);
        auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={float(W),float(H)};io.DisplayFramebufferScale={1,1};io.DeltaTime=1.0F/60;
        VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};rendering.colorAttachmentCount=1;rendering.pColorAttachmentFormats=&Format;
        ImGui_ImplVulkan_InitInfo info{};info.ApiVersion=VK_API_VERSION_1_3;info.Instance=instance;info.PhysicalDevice=physical;
        info.Device=device;info.QueueFamily=family;info.Queue=queue;info.DescriptorPool=descriptors;info.MinImageCount=2;info.ImageCount=2;
        info.PipelineInfoMain.MSAASamples=VK_SAMPLE_COUNT_1_BIT;info.PipelineInfoMain.PipelineRenderingCreateInfo=rendering;
        info.UseDynamicRendering=true;info.CheckVkResultFn=[](VkResult result){checkVk(result,"ImGui Vulkan");};
        if(!ImGui_ImplVulkan_Init(&info))throw std::runtime_error("offscreen ImGui init");
        backend=true;textures=std::make_unique<reg::render::VtrRasterTextures>(physical,device);
    }
    void barrier(VkImageLayout oldLayout,VkImageLayout newLayout,VkPipelineStageFlags2 src,VkAccessFlags2 access,
                 VkPipelineStageFlags2 dst,VkAccessFlags2 dstAccess){
        VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};b.srcStageMask=src;b.srcAccessMask=access;b.dstStageMask=dst;b.dstAccessMask=dstAccess;
        b.oldLayout=oldLayout;b.newLayout=newLayout;b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.image=target;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};di.imageMemoryBarrierCount=1;di.pImageMemoryBarriers=&b;vkCmdPipelineBarrier2(cmd,&di);
    }
    void run(const reg::vtr::Scene& scene,const reg::vtr::Catalog& catalog,std::size_t iteration){
        checkVk(vkResetCommandBuffer(cmd,0),"offscreen reset");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        checkVk(vkBeginCommandBuffer(cmd,&begin),"offscreen begin");
        ImGui_ImplVulkan_NewFrame();ImGui::NewFrame();
        textures->beginSlot(iteration%2,2);
        auto* list=ImGui::GetBackgroundDrawList();
        const auto upload=[&](const reg::vtr::SceneRaster& raster){return textures->upload(cmd,raster);};
        const reg::video::VideoTransform transform(W,H,W,H);
        if(!reg::vtr::draw::sceneVideo(list,scene,catalog,scene.key,transform,upload))throw std::runtime_error("offscreen scene rejected");
        ImGui::Render();auto* draw=ImGui::GetDrawData();
        if(draw->TotalVtxCount>100)throw std::runtime_error("raster is not a textured quad");
        // Backend font uploads can use a separate submission. Keep it
        // outside dynamic rendering and pre-upload any font requests.
        if(draw->Textures)for(auto* tex:*draw->Textures)
            if(tex->Status!=ImTextureStatus_OK)ImGui_ImplVulkan_UpdateTexture(tex);
        barrier(iteration?VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            iteration?VK_PIPELINE_STAGE_2_TRANSFER_BIT:VK_PIPELINE_STAGE_2_NONE,iteration?VK_ACCESS_2_TRANSFER_READ_BIT:VK_ACCESS_2_NONE,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};color.imageView=view;color.imageLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;color.clearValue.color={{18/255.0F,22/255.0F,30/255.0F,1}};
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};rendering.renderArea.extent={W,H};rendering.layerCount=1;
        rendering.colorAttachmentCount=1;rendering.pColorAttachments=&color;vkCmdBeginRendering(cmd,&rendering);
        ImGui_ImplVulkan_RenderDrawData(draw,cmd);vkCmdEndRendering(cmd);
        barrier(VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,VK_PIPELINE_STAGE_2_TRANSFER_BIT,VK_ACCESS_2_TRANSFER_READ_BIT);
        VkBufferImageCopy copy{};copy.imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;copy.imageSubresource.layerCount=1;copy.imageExtent={W,H,1};
        vkCmdCopyImageToBuffer(cmd,target,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&copy);
        VkBufferMemoryBarrier2 host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};host.srcStageMask=VK_PIPELINE_STAGE_2_TRANSFER_BIT;host.srcAccessMask=VK_ACCESS_2_TRANSFER_WRITE_BIT;
        host.dstStageMask=VK_PIPELINE_STAGE_2_HOST_BIT;host.dstAccessMask=VK_ACCESS_2_HOST_READ_BIT;host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        host.buffer=readback;host.size=VK_WHOLE_SIZE;VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};di.bufferMemoryBarrierCount=1;di.pBufferMemoryBarriers=&host;
        vkCmdPipelineBarrier2(cmd,&di);checkVk(vkEndCommandBuffer(cmd),"offscreen end");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        checkVk(vkResetFences(device,1,&fence),"offscreen reset fence");checkVk(vkQueueSubmit(queue,1,&submit,fence),"offscreen submit");
        checkVk(vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ULL),"offscreen wait");
    }
    void pixel(unsigned x,unsigned y,int r,int g,int b){
        const auto* p=static_cast<const std::uint8_t*>(mapped)+(std::size_t(y)*W+x)*4;
        if(std::abs(int(p[0])-r)>3||std::abs(int(p[1])-g)>3||std::abs(int(p[2])-b)>3){
            std::cerr<<"pixel "<<x<<","<<y<<" actual "<<int(p[0])<<","<<int(p[1])<<","<<int(p[2])<<" expected "<<r<<","<<g<<","<<b<<"\n";
            throw std::runtime_error("Vulkan VTR pixel mismatch");
        }
    }
};
}
int main(int argc,char** argv){
    try{
        if(argc!=2)return 2;
        using namespace reg::vtr;
        Context c;c.init();
        Catalog catalog;catalog.hash=1;
        Output lower;lower.id=1;lower.geometry="mask";lower.osd.stroke.color={1,0,0};lower.osd.alpha=.5F;
        Output box;box.id=2;box.geometry="bbox";box.zOrder=10;box.box.stroke.pattern="none";box.box.fill={0,1,0};box.box.fillAlpha=1;
        Output upper;upper.id=3;upper.geometry="mask";upper.zOrder=20;upper.osd.stroke.color={0,0,1};upper.osd.alpha=.5F;
        catalog.outputs={upper,box,lower};
        SceneRaster red{W,H,std::vector<std::uint8_t>(std::size_t(W)*H,0)};
        for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W/2;++x)red.samples[std::size_t(y)*W+x]=255;
        // A single-pixel line proves the full 1920x1080 raster survives.
        for(unsigned y=0;y<H;++y)red.samples[std::size_t(y)*W+1501]=255;
        SceneRaster blue{W,H,std::vector<std::uint8_t>(std::size_t(W)*H,0)};
        for(unsigned y=H/2;y<H;++y)for(unsigned x=0;x<W;++x)blue.samples[std::size_t(y)*W+x]=255;
        Scene scene{{1,1},1,W,H,{{3,std::move(blue)},{2,SceneBox{{400,300},{1200,800},""}},{1,std::move(red)}}};
        for(std::size_t i=0;i<3;++i){
            // Slot 0 is reused with changed pixels, not just identical content.
            auto& red=std::get<SceneRaster>(scene.items[2].geometry);
            const unsigned line=1501+static_cast<unsigned>(i);
            for(unsigned y=0;y<H;++y){
                for(unsigned x=1501;x<=1503;++x)red.samples[std::size_t(y)*W+x]=0;
                red.samples[std::size_t(y)*W+line]=255;
            }
            scene.key.frameId=i+1;c.run(scene,catalog,i);
            c.pixel(100,100,137,11,15);c.pixel(1500,100,18,22,30);
            c.pixel(line,100,137,11,15);c.pixel(line-1,100,18,22,30);c.pixel(line+1,100,18,22,30);
            c.pixel(600,400,0,255,0);c.pixel(600,700,0,127,128);c.pixel(1600,900,9,11,143);
        }
        reg::capture::writeBmp32(argv[1],W,H,{static_cast<const std::uint8_t*>(c.mapped),static_cast<std::size_t>(Size)},reg::capture::PixelOrder::Rgba8);
        std::cout<<"VTR Vulkan R8 / exact pixel / interleaved composition / fence slot reuse PASS\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
