/* SPDX-License-Identifier: MIT */
#include <vulkan_core.h>
#include <stdint.h>
void *memset(void *destination,int value,size_t size) {
    volatile unsigned char *p=destination;
    for(size_t i=0;i<size;i++) p[i]=(unsigned char)value;
    return destination;
}
static int transfer_test(VkInstance instance,VkPhysicalDevice physical,VkDevice device,VkQueue queue,
                         uint32_t family,PFN_vkGetDeviceProcAddr gdpa,VkFormat image_format) {
#define GET(name) PFN_##name name=(PFN_##name)gdpa(device,#name); if(!name) return 20
    GET(vkCreateBuffer);GET(vkDestroyBuffer);GET(vkGetBufferMemoryRequirements);
    GET(vkAllocateMemory);GET(vkFreeMemory);GET(vkBindBufferMemory);GET(vkMapMemory);GET(vkUnmapMemory);
    GET(vkCreateCommandPool);GET(vkDestroyCommandPool);GET(vkResetCommandPool);GET(vkAllocateCommandBuffers);GET(vkFreeCommandBuffers);
    GET(vkBeginCommandBuffer);GET(vkEndCommandBuffer);GET(vkResetCommandBuffer);
    GET(vkCmdFillBuffer);GET(vkCmdCopyBuffer);GET(vkCreateFence);GET(vkDestroyFence);
    GET(vkGetFenceStatus);GET(vkResetFences);GET(vkWaitForFences);GET(vkQueueSubmit);
    GET(vkCreateSemaphore);GET(vkDestroySemaphore);
    GET(vkCreateImage);GET(vkDestroyImage);GET(vkGetImageMemoryRequirements);GET(vkBindImageMemory);
    GET(vkCreateImageView);GET(vkDestroyImageView);GET(vkCmdPipelineBarrier);GET(vkCmdClearColorImage);GET(vkCmdCopyImageToBuffer);GET(vkCmdCopyBufferToImage);
#undef GET
    PFN_vkGetPhysicalDeviceMemoryProperties get_memory=(PFN_vkGetPhysicalDeviceMemoryProperties)
        vkGetInstanceProcAddr(instance,"vkGetPhysicalDeviceMemoryProperties");
    if(!get_memory) return 21;
    VkPhysicalDeviceMemoryProperties props;
    get_memory(physical,&props);
    VkBuffer buffers[2]={0};
    VkDeviceMemory memory[2]={0};
    const VkBufferCreateInfo b={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=256,
        .usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        .sharingMode=VK_SHARING_MODE_EXCLUSIVE};
    for(unsigned i=0;i<2;i++) {
        if(vkCreateBuffer(device,&b,NULL,&buffers[i])!=VK_SUCCESS || !buffers[i]) return 22;
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device,buffers[i],&req);
        uint32_t type=UINT32_MAX;
        VkMemoryPropertyFlags required=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        for(uint32_t n=0;n<props.memoryTypeCount;n++)
            if((req.memoryTypeBits&(1u<<n)) && (props.memoryTypes[n].propertyFlags&required)==required) {
                type=n;break;
            }
        if(type==UINT32_MAX || req.size<256) return 23;
        VkMemoryAllocateInfo a={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,.memoryTypeIndex=type};
        if(vkAllocateMemory(device,&a,NULL,&memory[i])!=VK_SUCCESS || !memory[i] ||
           vkBindBufferMemory(device,buffers[i],memory[i],1)!=VK_ERROR_INITIALIZATION_FAILED ||
           vkBindBufferMemory(device,buffers[i],memory[i],0)!=VK_SUCCESS) return 24;
    }
    void *pixels=NULL;
    if(vkMapMemory(device,memory[0],0,256,0,&pixels)!=VK_SUCCESS || !pixels) return 25;
    volatile uint32_t *words=pixels;
    for(uint32_t i=0;i<64;i++) words[i]=i^UINT32_C(0xa5a51234);
    vkUnmapMemory(device,memory[0]);
    const VkCommandPoolCreateInfo pool_info={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,.queueFamilyIndex=family};
    VkCommandPool pool=VK_NULL_HANDLE;
    if(vkCreateCommandPool(device,&pool_info,NULL,&pool)!=VK_SUCCESS) return 26;
    VkCommandBufferAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    VkCommandBuffer command=VK_NULL_HANDLE;
    if(vkAllocateCommandBuffers(device,&alloc,&command)!=VK_SUCCESS) return 27;
    const VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    const VkFenceCreateInfo fence_info={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence=VK_NULL_HANDLE;
    if(vkCreateFence(device,&fence_info,NULL,&fence)!=VK_SUCCESS ||
       vkGetFenceStatus(device,fence)!=VK_NOT_READY ||
       vkWaitForFences(device,1,&fence,VK_TRUE,0)!=VK_TIMEOUT) return 28;
    if(vkBeginCommandBuffer(command,&begin)!=VK_SUCCESS) return 29;
    vkCmdFillBuffer(command,buffers[1],0,256,UINT32_C(0x12345678));
    const VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&command};
    if(vkEndCommandBuffer(command)!=VK_SUCCESS || vkQueueSubmit(queue,1,&submit,fence)!=VK_SUCCESS ||
       vkWaitForFences(device,1,&fence,VK_TRUE,UINT64_C(10000000000))!=VK_SUCCESS ||
       vkGetFenceStatus(device,fence)!=VK_SUCCESS) return 30;
    if(vkMapMemory(device,memory[1],0,256,0,&pixels)!=VK_SUCCESS) return 31;
    words=pixels;
    for(uint32_t i=0;i<64;i++) if(words[i]!=UINT32_C(0x12345678)) return 32;
    vkUnmapMemory(device,memory[1]);
    if(vkResetFences(device,1,&fence)!=VK_SUCCESS || vkResetCommandBuffer(command,0)!=VK_SUCCESS ||
       vkBeginCommandBuffer(command,&begin)!=VK_SUCCESS) return 33;
    const VkBufferCopy copy={0,0,256};
    vkCmdCopyBuffer(command,buffers[0],buffers[1],1,&copy);
    if(vkEndCommandBuffer(command)!=VK_SUCCESS) return 34;
    VkSemaphore semaphore=VK_NULL_HANDLE;
    const VkSemaphoreCreateInfo sem_info={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    if(vkCreateSemaphore(device,&sem_info,NULL,&semaphore)!=VK_SUCCESS) return 39;
    VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo wait_submit=submit;
    wait_submit.waitSemaphoreCount=1;wait_submit.pWaitSemaphores=&semaphore;
    wait_submit.pWaitDstStageMask=&stage;
    /* Reject wait-before-signal, preventing a dependency cycle. */
    if(vkQueueSubmit(queue,1,&wait_submit,fence)==VK_SUCCESS) return 40;
    const VkSubmitInfo signal_submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .signalSemaphoreCount=1,.pSignalSemaphores=&semaphore};
    if(vkQueueSubmit(queue,1,&signal_submit,VK_NULL_HANDLE)!=VK_SUCCESS ||
       vkQueueSubmit(queue,1,&signal_submit,VK_NULL_HANDLE)==VK_SUCCESS ||
       vkQueueSubmit(queue,1,&wait_submit,fence)!=VK_SUCCESS ||
       vkWaitForFences(device,1,&fence,VK_TRUE,UINT64_C(10000000000))!=VK_SUCCESS) return 41;
    vkDestroySemaphore(device,semaphore,NULL);
    if(vkMapMemory(device,memory[1],0,256,0,&pixels)!=VK_SUCCESS) return 35;
    words=pixels;
    for(uint32_t i=0;i<64;i++) if(words[i]!=(i^UINT32_C(0xa5a51234))) return 36;
    vkUnmapMemory(device,memory[1]);
    /* Allocate an actual device image, bind distinct memory, and verify
     * the clear/copy through the existing coherent diagnostic buffer. */
    if(vkResetCommandBuffer(command,0)!=VK_SUCCESS || vkResetFences(device,1,&fence)!=VK_SUCCESS) return 42;
    VkImage image=VK_NULL_HANDLE;
    const VkImageCreateInfo image_info={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.imageType=VK_IMAGE_TYPE_2D,
        .format=image_format,.extent={8,8,1},.mipLevels=1,.arrayLayers=1,
        .samples=VK_SAMPLE_COUNT_1_BIT,.tiling=VK_IMAGE_TILING_OPTIMAL,
        .usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode=VK_SHARING_MODE_EXCLUSIVE,.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED};
    if(vkCreateImage(device,&image_info,NULL,&image)!=VK_SUCCESS || !image) return 43;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device,image,&req);
    uint32_t type=UINT32_MAX;
    for(uint32_t n=0;n<props.memoryTypeCount;n++) if((req.memoryTypeBits&(1u<<n)) &&
        (props.memoryTypes[n].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {type=n;break;}
    if(type==UINT32_MAX) return 44;
    VkDeviceMemory im_memory=VK_NULL_HANDLE;
    const VkMemoryAllocateInfo im_alloc={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,.memoryTypeIndex=type};
    if(vkAllocateMemory(device,&im_alloc,NULL,&im_memory)!=VK_SUCCESS ||
       vkBindImageMemory(device,image,memory[0],0)==VK_SUCCESS ||
       vkBindImageMemory(device,image,im_memory,0)!=VK_SUCCESS) return 45;
    VkImageView view=VK_NULL_HANDLE;
    const VkImageViewCreateInfo vi={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=image,
        .viewType=VK_IMAGE_VIEW_TYPE_2D,.format=image_format,
        .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    if(vkCreateImageView(device,&vi,NULL,&view)!=VK_SUCCESS || !view) return 46;
    if(vkBeginCommandBuffer(command,&begin)!=VK_SUCCESS) return 47;
    VkImageMemoryBarrier barrier={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.image=image,.subresourceRange=vi.subresourceRange};
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&barrier);
    const VkClearColorValue red={{1,0,0,1}};
    vkCmdClearColorImage(command,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&red,1,&vi.subresourceRange);
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&barrier);
    const VkBufferImageCopy region={.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},.imageExtent={8,8,1}};
    vkCmdCopyImageToBuffer(command,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffers[1],1,&region);
    if(vkEndCommandBuffer(command)!=VK_SUCCESS || vkQueueSubmit(queue,1,&submit,fence)!=VK_SUCCESS ||
       vkWaitForFences(device,1,&fence,VK_TRUE,UINT64_C(10000000000))!=VK_SUCCESS) return 48;
    if(vkMapMemory(device,memory[1],0,256,0,&pixels)!=VK_SUCCESS) return 49;
    words=pixels;
    const uint32_t red_bytes=(image_format==VK_FORMAT_B8G8R8A8_UNORM ||
        image_format==VK_FORMAT_B8G8R8A8_SRGB)?UINT32_C(0xffff0000):UINT32_C(0xff0000ff);
    for(uint32_t i=0;i<64;i++) if(words[i]!=red_bytes) return 50;
    vkUnmapMemory(device,memory[1]);
    /* Reuse the pool, upload the original nonuniform buffer, then verify
     * every GPU image byte through the diagnostic readback. */
    if(vkResetCommandPool(device,pool,0)!=VK_SUCCESS ||
       vkResetFences(device,1,&fence)!=VK_SUCCESS ||
       vkBeginCommandBuffer(command,&begin)!=VK_SUCCESS) return 51;
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&barrier);
    vkCmdCopyBufferToImage(command,buffers[0],image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&barrier);
    vkCmdCopyImageToBuffer(command,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffers[1],1,&region);
    if(vkEndCommandBuffer(command)!=VK_SUCCESS || vkQueueSubmit(queue,1,&submit,fence)!=VK_SUCCESS ||
       vkWaitForFences(device,1,&fence,VK_TRUE,UINT64_C(10000000000))!=VK_SUCCESS) return 52;
    if(vkMapMemory(device,memory[1],0,256,0,&pixels)!=VK_SUCCESS) return 53;
    words=pixels;
    for(uint32_t i=0;i<64;i++) if(words[i]!=(i^UINT32_C(0xa5a51234))) return 54;
    vkUnmapMemory(device,memory[1]);
    if(vkResetCommandPool(device,pool,0)!=VK_SUCCESS ||
       vkBeginCommandBuffer(command,&begin)!=VK_SUCCESS) return 55;
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&barrier);
    VkBufferImageCopy invalid_region=region;
    invalid_region.bufferOffset=4; /* 256 bytes do not fit from offset four */
    vkCmdCopyBufferToImage(command,buffers[0],image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&invalid_region);
    if(vkEndCommandBuffer(command)==VK_SUCCESS || vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE)==VK_SUCCESS ||
       vkResetCommandPool(device,pool,0)!=VK_SUCCESS) return 56;
    vkDestroyImageView(device,view,NULL);vkDestroyImage(device,image,NULL);vkFreeMemory(device,im_memory,NULL);
    if(vkBeginCommandBuffer(command,&begin)!=VK_SUCCESS) return 37;
    vkCmdFillBuffer(command,buffers[1],256,4,0); /* out of range: poison, never submit */
    if(vkEndCommandBuffer(command)==VK_SUCCESS || vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE)==VK_SUCCESS) return 38;
    vkFreeCommandBuffers(device,pool,1,&command);
    vkDestroyCommandPool(device,pool,NULL);
    vkDestroyFence(device,fence,NULL);
    for(unsigned i=0;i<2;i++) {vkDestroyBuffer(device,buffers[i],NULL);vkFreeMemory(device,memory[i],NULL);}
    return 0;
}
int import_fixture_entry(void) {
    PFN_vkCreateInstance create=(PFN_vkCreateInstance)vkGetInstanceProcAddr(NULL,"vkCreateInstance");
    PFN_vkEnumerateInstanceVersion version=(PFN_vkEnumerateInstanceVersion)vkGetInstanceProcAddr(NULL,"vkEnumerateInstanceVersion");
    uint32_t api=0;
    if(!create || !version || version(&api)!=VK_SUCCESS || api!=VK_API_VERSION_1_0 ||
       vkGetInstanceProcAddr(NULL,"vkCreateWin32SurfaceKHR")) return 1;
    VkInstanceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    const char *extension="VK_KHR_win32_surface";
    ci.enabledExtensionCount=1; ci.ppEnabledExtensionNames=&extension;
    VkInstance instance=VK_NULL_HANDLE;
    if(create(&ci,NULL,&instance)!=VK_ERROR_EXTENSION_NOT_PRESENT || instance) return 2;
    ci.enabledExtensionCount=0; ci.ppEnabledExtensionNames=NULL;
    if(create(&ci,NULL,&instance)!=VK_SUCCESS || !instance) return 3;
    PFN_vkEnumeratePhysicalDevices enumerate=(PFN_vkEnumeratePhysicalDevices)vkGetInstanceProcAddr(instance,"vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceQueueFamilyProperties families=(PFN_vkGetPhysicalDeviceQueueFamilyProperties)vkGetInstanceProcAddr(instance,"vkGetPhysicalDeviceQueueFamilyProperties");
    PFN_vkGetPhysicalDeviceProperties device_properties=(PFN_vkGetPhysicalDeviceProperties)vkGetInstanceProcAddr(instance,"vkGetPhysicalDeviceProperties");
    PFN_vkCreateDevice create_device=(PFN_vkCreateDevice)vkGetInstanceProcAddr(instance,"vkCreateDevice");
    PFN_vkGetDeviceProcAddr gdpa=(PFN_vkGetDeviceProcAddr)vkGetInstanceProcAddr(instance,"vkGetDeviceProcAddr");
    PFN_vkDestroyInstance destroy_instance=(PFN_vkDestroyInstance)vkGetInstanceProcAddr(instance,"vkDestroyInstance");
    if(!enumerate || !families || !create_device || !gdpa || !destroy_instance || !device_properties) return 4;
    uint32_t count=0;
    if(enumerate(instance,&count,NULL)!=VK_SUCCESS || !count || count>32) return 5;
    VkPhysicalDevice physical[32];
    if(enumerate(instance,&count,physical)!=VK_SUCCESS) return 6;
    VkPhysicalDeviceProperties reported;
    device_properties(physical[0],&reported);
    if(reported.apiVersion!=VK_API_VERSION_1_0) return 12;
    /* Query the actual driver's format capabilities through the Win64
     * bridge; verify the implemented subset is honest. */
    PFN_vkGetPhysicalDeviceImageFormatProperties image_format=
        (PFN_vkGetPhysicalDeviceImageFormatProperties)vkGetInstanceProcAddr(instance,"vkGetPhysicalDeviceImageFormatProperties");
    PFN_vkGetPhysicalDeviceFormatProperties format=
        (PFN_vkGetPhysicalDeviceFormatProperties)vkGetInstanceProcAddr(instance,"vkGetPhysicalDeviceFormatProperties");
    VkImageFormatProperties image_props;
    VkFormatProperties format_props;
    if(!image_format || !format) return 14;
    format(physical[0],VK_FORMAT_R8G8B8A8_UNORM,&format_props);
    if(format_props.linearTilingFeatures || format_props.bufferFeatures ||
       (format_props.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)) return 15;
    if(image_format(physical[0],VK_FORMAT_R8G8B8A8_UNORM,VK_IMAGE_TYPE_2D,
       VK_IMAGE_TILING_OPTIMAL,VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,0,&image_props)!=VK_SUCCESS ||
       image_props.maxExtent.width<8 || image_props.maxExtent.height<8 ||
       image_props.maxMipLevels!=1 || image_props.maxArrayLayers!=1 ||
       image_props.sampleCounts!=VK_SAMPLE_COUNT_1_BIT) return 16;
    if(image_format(physical[0],VK_FORMAT_R8G8B8A8_UNORM,VK_IMAGE_TYPE_2D,
       VK_IMAGE_TILING_OPTIMAL,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,0,&image_props)!=VK_ERROR_FORMAT_NOT_SUPPORTED)
        return 17;
    uint32_t n=0;
    families(physical[0],&n,NULL);
    if(!n || n>256) return 7;
    VkQueueFamilyProperties properties[256]; families(physical[0],&n,properties);
    uint32_t family=0;
    while(family<n && (!properties[family].queueCount || !(properties[family].queueFlags&(VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT|VK_QUEUE_TRANSFER_BIT)))) family++;
    if(family==n) return 8;
    float priority=1.0f;
    VkDeviceQueueCreateInfo q={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=family,.queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo d={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&q};
    VkDevice device=VK_NULL_HANDLE;
    VkPhysicalDeviceFeatures unsupported={.geometryShader=VK_TRUE};
    d.pEnabledFeatures=&unsupported;
    if(create_device(physical[0],&d,NULL,&device)!=VK_ERROR_FEATURE_NOT_PRESENT || device) return 13;
    d.pEnabledFeatures=NULL;
    if(create_device(physical[0],&d,NULL,&device)!=VK_SUCCESS || !device) return 9;
    PFN_vkGetDeviceQueue get_queue=(PFN_vkGetDeviceQueue)gdpa(device,"vkGetDeviceQueue");
    PFN_vkQueueWaitIdle wait_queue=(PFN_vkQueueWaitIdle)gdpa(device,"vkQueueWaitIdle");
    PFN_vkDeviceWaitIdle wait_device=(PFN_vkDeviceWaitIdle)gdpa(device,"vkDeviceWaitIdle");
    PFN_vkDestroyDevice destroy_device=(PFN_vkDestroyDevice)gdpa(device,"vkDestroyDevice");
    if(!get_queue || !wait_queue || !wait_device || !destroy_device || !gdpa(device,"vkQueueSubmit")) return 10;
    VkQueue queue=VK_NULL_HANDLE;
    get_queue(device,family,0,&queue);
    if(!queue || wait_queue(queue)!=VK_SUCCESS || wait_device(device)!=VK_SUCCESS) return 11;
    const VkFormat formats[]={VK_FORMAT_R8G8B8A8_UNORM,VK_FORMAT_R8G8B8A8_SRGB,
                              VK_FORMAT_B8G8R8A8_UNORM,VK_FORMAT_B8G8R8A8_SRGB};
    for(unsigned i=0;i<sizeof(formats)/sizeof(formats[0]);i++) {
        if(image_format(physical[0],formats[i],VK_IMAGE_TYPE_2D,VK_IMAGE_TILING_OPTIMAL,
           VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,
           0,&image_props)!=VK_SUCCESS) return 60+(int)i;
        int transfer=transfer_test(instance,physical[0],device,queue,family,gdpa,formats[i]);
        if(transfer) return transfer;
    }
    destroy_device(device,NULL); destroy_instance(instance,NULL);
    return 0;
}
