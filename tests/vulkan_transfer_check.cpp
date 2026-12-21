// Offscreen Vulkan transfer check. No WSI, window, shader compiler or game assets.
#include "../runtime/render/frame_commands.h"
#include <vulkan/vulkan.h>
#include <cstdio>
#include <stdexcept>
#include <cstring>

static void check(VkResult result) {
    if (result != VK_SUCCESS) throw std::runtime_error("Vulkan status " + std::to_string(result));
}

struct Probe {
    VkInstance instance{};
    VkDevice device{};
    VkQueue queue{};
    VkCommandPool pool{};
    VkImage image{};
    VkBuffer buffer{};
    VkDeviceMemory pixels{}, staging{};
    VkPhysicalDeviceMemoryProperties memory{};
    ~Probe() {
        if (device) {
            vkDeviceWaitIdle(device);
            vkDestroyCommandPool(device,pool,nullptr);
            vkDestroyBuffer(device,buffer,nullptr);
            vkDestroyImage(device,image,nullptr);
            vkFreeMemory(device,staging,nullptr);
            vkFreeMemory(device,pixels,nullptr);
            vkDestroyDevice(device,nullptr);
        }
        vkDestroyInstance(instance,nullptr);
    }
    void open() {
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        check(vkCreateInstance(&info,nullptr,&instance));
        uint32_t n=0;
        check(vkEnumeratePhysicalDevices(instance,&n,nullptr));
        std::vector<VkPhysicalDevice> adapters(n);
        check(vkEnumeratePhysicalDevices(instance,&n,adapters.data()));
        for (auto gpu : adapters) {
            vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,nullptr);
            std::vector<VkQueueFamilyProperties> families(n);
            vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,families.data());
            for (uint32_t i=0;i<n;++i) {
                if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
                float priority=1;
                VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
                q.queueFamilyIndex=i; q.queueCount=1; q.pQueuePriorities=&priority;
                VkDeviceCreateInfo d{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
                d.queueCreateInfoCount=1; d.pQueueCreateInfos=&q;
                check(vkCreateDevice(gpu,&d,nullptr,&device));
                vkGetDeviceQueue(device,i,0,&queue);
                vkGetPhysicalDeviceMemoryProperties(gpu,&memory);
                VkPhysicalDeviceProperties props{};
                vkGetPhysicalDeviceProperties(gpu,&props);
                std::printf("Vulkan device %s\n",props.deviceName);
                VkCommandPoolCreateInfo create{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
                create.queueFamilyIndex=i;
                check(vkCreateCommandPool(device,&create,nullptr,&pool));
                return;
            }
        }
        throw std::runtime_error("Missing Vulkan graphics queue");
    }
    void allocate(VkMemoryRequirements req,VkMemoryPropertyFlags flags,VkDeviceMemory& out) {
        for (uint32_t i=0;i<memory.memoryTypeCount;++i) {
            if (!(req.memoryTypeBits & (1u<<i)) || (memory.memoryTypes[i].propertyFlags & flags)!=flags) continue;
            VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            a.memoryTypeIndex=i; a.allocationSize=req.size;
            check(vkAllocateMemory(device,&a,nullptr,&out));
            return;
        }
        throw std::runtime_error("No suitable memory type");
    }
    void run(const fo2render::Image& target,const fo2render::ClearRegion& clear,
             const fo2render::SurfaceTransfer& transfer,fo2render::Image& output) {
        if (clear.flags!=1 || clear.count || transfer.kind!=fo2render::SurfaceTransfer::Kind::Readback ||
            !transfer.valid(target,output)) throw std::runtime_error("Expected full color clear and readback");
        VkImageCreateInfo im{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        im.imageType=VK_IMAGE_TYPE_2D; im.format=VK_FORMAT_R8G8B8A8_UNORM;
        im.extent={target.width,target.height,1}; im.mipLevels=im.arrayLayers=1;
        im.samples=VK_SAMPLE_COUNT_1_BIT;
        im.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        check(vkCreateImage(device,&im,nullptr,&image));
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device,image,&req);
        allocate(req,0,pixels);
        check(vkBindImageMemory(device,image,pixels,0));
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.size=4ull*target.width*target.height; b.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        check(vkCreateBuffer(device,&b,nullptr,&buffer));
        vkGetBufferMemoryRequirements(device,buffer,&req);
        allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,staging);
        check(vkBindBufferMemory(device,buffer,staging,0));
        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc.commandPool=pool; alloc.commandBufferCount=1;
        VkCommandBuffer cmd{};
        check(vkAllocateCommandBuffers(device,&alloc,&cmd));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        check(vkBeginCommandBuffer(cmd,&begin));
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.image=image; barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0,0,nullptr,0,nullptr,1,&barrier);
        auto channel=[&](unsigned shift) { return ((clear.argb>>shift)&255)/255.f; };
        VkClearColorValue color{{channel(16),channel(8),channel(0),channel(24)}};
        vkCmdClearColorImage(cmd,image,barrier.newLayout,&color,1,&barrier.subresourceRange);
        barrier.oldLayout=barrier.newLayout; barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; copy.imageExtent=im.extent;
        vkCmdCopyImageToBuffer(cmd,image,barrier.newLayout,buffer,1,&copy);
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                             0,1,&host,0,nullptr,0,nullptr);
        check(vkEndCommandBuffer(cmd));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1; submit.pCommandBuffers=&cmd;
        check(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));
        check(vkQueueWaitIdle(queue));
        output.rgba.resize(1); output.rgba[0].resize(b.size);
        void* data=nullptr;
        check(vkMapMemory(device,staging,0,b.size,0,&data));
        std::memcpy(output.rgba[0].data(),data,b.size);
        vkUnmapMemory(device,staging);
    }
};

int main() try {
    fo2render::Image target;
    target.width=37; target.height=19;
    auto output=target;
    Probe probe;
    probe.open();
    probe.run(target,{0,1,0x7937a4ec,1,0},{fo2render::SurfaceTransfer::Kind::Readback},output);
    const uint8_t expected[]={0x37,0xa4,0xec,0x79};
    for (size_t i=0;i<output.rgba.at(0).size();++i)
        if (output.rgba[0][i]!=expected[i%4]) throw std::runtime_error("Unexpected RGBA pixel");
    std::puts("37x19 Vulkan clear and readback passed");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
