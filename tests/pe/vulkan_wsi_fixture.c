/* SPDX-License-Identifier: MIT */
#include <windows.h>
#include <vulkan_core.h>
#include <vulkan_win32.h>
#include <stdint.h>
void *memset(void *destination,int value,size_t size)
{
    volatile unsigned char *p=destination;
    for(size_t i=0;i<size;i++) p[i]=(unsigned char)value;
    return destination;
}
static LRESULT CALLBACK wndproc(HWND window,UINT message,WPARAM wp,LPARAM lp)
{
    return DefWindowProcA(window,message,wp,lp);
}
static int present_test(VkInstance instance,VkPhysicalDevice physical,uint32_t family,VkSurfaceKHR surface,
                        const VkSurfaceCapabilitiesKHR *caps)
{
    PFN_vkCreateDevice create=(PFN_vkCreateDevice)vkGetInstanceProcAddr(instance,"vkCreateDevice");
    PFN_vkGetDeviceProcAddr gdpa=(PFN_vkGetDeviceProcAddr)vkGetInstanceProcAddr(instance,"vkGetDeviceProcAddr");
    PFN_vkEnumerateDeviceExtensionProperties enumerate=(PFN_vkEnumerateDeviceExtensionProperties)
        vkGetInstanceProcAddr(instance,"vkEnumerateDeviceExtensionProperties");
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR formats=(PFN_vkGetPhysicalDeviceSurfaceFormatsKHR)
        vkGetInstanceProcAddr(instance,"vkGetPhysicalDeviceSurfaceFormatsKHR");
    uint32_t count=0;
    if(!create || !gdpa || !enumerate || !formats ||
       enumerate(physical,NULL,&count,NULL)!=VK_SUCCESS || count!=1) return 20;
    VkExtensionProperties ext;
    if(enumerate(physical,NULL,&count,&ext)!=VK_SUCCESS || count!=1) return 21;
    const char *names[]={VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    float priority=1.0f;
    VkDeviceQueueCreateInfo q={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=family,
        .queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&q,
        .enabledExtensionCount=1,.ppEnabledExtensionNames=names};
    VkDevice device=VK_NULL_HANDLE;
    if(create(physical,&ci,NULL,&device)!=VK_SUCCESS || !device) return 22;
#define GET(name) PFN_##name name=(PFN_##name)gdpa(device,#name); if(!name) return 23
    GET(vkDestroyDevice);GET(vkGetDeviceQueue);GET(vkCreateSwapchainKHR);GET(vkDestroySwapchainKHR);
    GET(vkGetSwapchainImagesKHR);GET(vkAcquireNextImageKHR);GET(vkQueuePresentKHR);
    GET(vkCreateCommandPool);GET(vkDestroyCommandPool);GET(vkAllocateCommandBuffers);GET(vkFreeCommandBuffers);
    GET(vkBeginCommandBuffer);GET(vkEndCommandBuffer);GET(vkResetCommandBuffer);
    GET(vkCmdPipelineBarrier);GET(vkCmdClearColorImage);GET(vkQueueSubmit);
    GET(vkCreateSemaphore);GET(vkDestroySemaphore);GET(vkCreateFence);GET(vkDestroyFence);
    GET(vkWaitForFences);GET(vkResetFences);
#undef GET
    VkQueue queue=VK_NULL_HANDLE;
    vkGetDeviceQueue(device,family,0,&queue);
    if(!queue || !(caps->supportedUsageFlags&VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return 24;
    VkSurfaceFormatKHR available[32];count=32;
    VkResult result=formats(physical,surface,&count,available);
    if(result!=VK_SUCCESS || !count) return 25;
    VkFormat format=VK_FORMAT_UNDEFINED;
    for(uint32_t i=0;i<count;i++) if(available[i].colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
        if(available[i].format==VK_FORMAT_B8G8R8A8_UNORM || available[i].format==VK_FORMAT_R8G8B8A8_UNORM) {
            format=available[i].format;break;
        }
        if(available[i].format==VK_FORMAT_UNDEFINED) {format=VK_FORMAT_B8G8R8A8_UNORM;break;}
    }
    if(!format) return 26;
    VkExtent2D extent=caps->currentExtent;
    if(extent.width==UINT32_MAX) extent=(VkExtent2D){320,240};
    uint32_t alpha=caps->supportedCompositeAlpha;
    VkSwapchainCreateInfoKHR sc={.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,.surface=surface,
        .minImageCount=caps->minImageCount,.imageFormat=format,.imageColorSpace=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
        .imageExtent=extent,.imageArrayLayers=1,.imageUsage=VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .imageSharingMode=VK_SHARING_MODE_EXCLUSIVE,.preTransform=caps->currentTransform,
        .compositeAlpha=(VkCompositeAlphaFlagBitsKHR)(alpha&(~alpha+1u)),.presentMode=VK_PRESENT_MODE_FIFO_KHR,.clipped=VK_TRUE};
    VkSwapchainKHR swap=VK_NULL_HANDLE,duplicate=VK_NULL_HANDLE;
    if(vkCreateSwapchainKHR(device,&sc,NULL,&swap)!=VK_SUCCESS || !swap ||
       vkCreateSwapchainKHR(device,&sc,NULL,&duplicate)!=VK_ERROR_NATIVE_WINDOW_IN_USE_KHR || duplicate) return 27;
    count=0;
    if(vkGetSwapchainImagesKHR(device,swap,&count,NULL)!=VK_SUCCESS || !count || count>8) return 28;
    VkImage images[8];
    if(vkGetSwapchainImagesKHR(device,swap,&count,images)!=VK_SUCCESS) return 29;
    VkCommandPool pool=VK_NULL_HANDLE;
    const VkCommandPoolCreateInfo pool_info={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,.queueFamilyIndex=family};
    if(vkCreateCommandPool(device,&pool_info,NULL,&pool)!=VK_SUCCESS) return 30;
    VkCommandBuffer cmd=VK_NULL_HANDLE;
    const VkCommandBufferAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    if(vkAllocateCommandBuffers(device,&alloc,&cmd)!=VK_SUCCESS) return 31;
    const VkSemaphoreCreateInfo si={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    const VkFenceCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkSemaphore acquired=VK_NULL_HANDLE,rendered=VK_NULL_HANDLE;
    VkFence fence=VK_NULL_HANDLE;
    if(vkCreateSemaphore(device,&si,NULL,&acquired)!=VK_SUCCESS ||
       vkCreateSemaphore(device,&si,NULL,&rendered)!=VK_SUCCESS ||
       vkCreateFence(device,&fi,NULL,&fence)!=VK_SUCCESS) return 32;
    const VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    for(uint32_t frame=0;frame<6;frame++) {
        uint32_t index=UINT32_MAX;
        if(vkAcquireNextImageKHR(device,swap,0,VK_NULL_HANDLE,VK_NULL_HANDLE,&index)==VK_SUCCESS) return 33;
        result=vkAcquireNextImageKHR(device,swap,UINT64_C(10000000000),acquired,VK_NULL_HANDLE,&index);
        if((result!=VK_SUCCESS && result!=VK_SUBOPTIMAL_KHR) || index>=count) return 34;
        if(vkBeginCommandBuffer(cmd,&begin)!=VK_SUCCESS) return 35;
        VkImageMemoryBarrier barrier={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.image=images[index],
            .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&barrier);
        const VkClearColorValue color={{frame&1?0.2f:0.8f,0.2f,frame&1?0.8f:0.2f,1}};
        vkCmdClearColorImage(cmd,images[index],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&color,1,&barrier.subresourceRange);
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=0;
        barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,NULL,0,NULL,1,&barrier);
        if(vkEndCommandBuffer(cmd)!=VK_SUCCESS) return 36;
        VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=1,.pWaitSemaphores=&acquired,
            .pWaitDstStageMask=&stage,.commandBufferCount=1,.pCommandBuffers=&cmd,.signalSemaphoreCount=1,.pSignalSemaphores=&rendered};
        if(vkQueueSubmit(queue,1,&submit,fence)!=VK_SUCCESS) return 37;
        VkPresentInfoKHR present={.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,.waitSemaphoreCount=1,
            .pWaitSemaphores=&rendered,.swapchainCount=1,.pSwapchains=&swap,.pImageIndices=&index};
        result=vkQueuePresentKHR(queue,&present);
        if((result!=VK_SUCCESS && result!=VK_SUBOPTIMAL_KHR) ||
           vkWaitForFences(device,1,&fence,VK_TRUE,0)!=VK_SUCCESS ||
           vkResetFences(device,1,&fence)!=VK_SUCCESS || vkResetCommandBuffer(cmd,0)!=VK_SUCCESS) return 38;
    }
    vkFreeCommandBuffers(device,pool,1,&cmd);vkDestroyCommandPool(device,pool,NULL);
    sc.oldSwapchain=swap;
    VkSwapchainKHR replacement=VK_NULL_HANDLE;
    if(vkCreateSwapchainKHR(device,&sc,NULL,&replacement)!=VK_SUCCESS || !replacement) return 39;
    uint32_t retired_index=UINT32_MAX;
    if(vkAcquireNextImageKHR(device,swap,0,VK_NULL_HANDLE,fence,&retired_index)!=VK_ERROR_OUT_OF_DATE_KHR)
        return 40;
    vkDestroyFence(device,fence,NULL);vkDestroySemaphore(device,rendered,NULL);vkDestroySemaphore(device,acquired,NULL);
    vkDestroySwapchainKHR(device,swap,NULL);
    vkDestroySwapchainKHR(device,replacement,NULL);
    vkDestroyDevice(device,NULL);
    return 0;
}
int import_fixture_entry(void)
{
    PFN_vkCreateInstance create=(PFN_vkCreateInstance)vkGetInstanceProcAddr(NULL,"vkCreateInstance");
    PFN_vkEnumerateInstanceExtensionProperties extensions=(PFN_vkEnumerateInstanceExtensionProperties)
        vkGetInstanceProcAddr(NULL,"vkEnumerateInstanceExtensionProperties");
    uint32_t count=0;
    if(!create || !extensions || extensions(NULL,&count,NULL)!=VK_SUCCESS || count!=2) return 1;
    VkExtensionProperties advertised[2];
    count=1;
    if(extensions(NULL,&count,advertised)!=VK_INCOMPLETE || count!=1) return 2;
    const char *names[]={VK_KHR_SURFACE_EXTENSION_NAME,VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .enabledExtensionCount=2,.ppEnabledExtensionNames=names};
    VkInstance instance=VK_NULL_HANDLE;
    if(create(&ci,NULL,&instance)!=VK_SUCCESS || !instance) return 3;
#define GET(name) PFN_##name name=(PFN_##name)vkGetInstanceProcAddr(instance,#name); if(!name) return 4
    GET(vkDestroyInstance);GET(vkEnumeratePhysicalDevices);GET(vkGetPhysicalDeviceQueueFamilyProperties);
    GET(vkCreateWin32SurfaceKHR);GET(vkDestroySurfaceKHR);GET(vkGetPhysicalDeviceWin32PresentationSupportKHR);
    GET(vkGetPhysicalDeviceSurfaceSupportKHR);GET(vkGetPhysicalDeviceSurfaceCapabilitiesKHR);
    GET(vkGetPhysicalDeviceSurfaceFormatsKHR);GET(vkGetPhysicalDeviceSurfacePresentModesKHR);
#undef GET
    const WNDCLASSA wc={.lpfnWndProc=wndproc,.hInstance=GetModuleHandleA(NULL),
        .lpszClassName="NTVulkanWin32Surface"};
    if(!RegisterClassA(&wc)) return 5;
    HWND hwnd=CreateWindowExA(0,wc.lpszClassName,"Vulkan Win32 surface",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
                              0,0,320,240,NULL,NULL,wc.hInstance,NULL);
    if(!hwnd) return 6;
    VkWin32SurfaceCreateInfoKHR surface_info={.sType=VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
        .hinstance=wc.hInstance,.hwnd=hwnd};
    VkSurfaceKHR surface=VK_NULL_HANDLE,duplicate=VK_NULL_HANDLE;
    if(vkCreateWin32SurfaceKHR(instance,&surface_info,NULL,&surface)!=VK_SUCCESS || !surface) return 7;
    if(vkCreateWin32SurfaceKHR(instance,&surface_info,NULL,&duplicate)!=VK_ERROR_NATIVE_WINDOW_IN_USE_KHR ||
       duplicate) return 8;
    count=0;
    if(vkEnumeratePhysicalDevices(instance,&count,NULL)!=VK_SUCCESS || !count || count>32) return 9;
    VkPhysicalDevice physical[32];
    if(vkEnumeratePhysicalDevices(instance,&count,physical)!=VK_SUCCESS) return 10;
    VkBool32 supported=VK_FALSE;
    uint32_t family_count=0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical[0],&family_count,NULL);
    uint32_t family=0;
    for(;family<family_count;family++) {
        if(vkGetPhysicalDeviceSurfaceSupportKHR(physical[0],family,surface,&supported)!=VK_SUCCESS) return 11;
        if(supported && vkGetPhysicalDeviceWin32PresentationSupportKHR(physical[0],family)) break;
        supported=VK_FALSE;
    }
    if(!supported) return 12;
    VkSurfaceCapabilitiesKHR caps;
    if(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical[0],surface,&caps)!=VK_SUCCESS ||
       !caps.minImageCount || !caps.supportedUsageFlags) return 13;
    uint32_t formats=0,modes=0;
    if(vkGetPhysicalDeviceSurfaceFormatsKHR(physical[0],surface,&formats,NULL)!=VK_SUCCESS || !formats ||
       vkGetPhysicalDeviceSurfacePresentModesKHR(physical[0],surface,&modes,NULL)!=VK_SUCCESS || !modes) return 14;
    VkSurfaceFormatKHR format;
    formats=1;
    VkResult result=vkGetPhysicalDeviceSurfaceFormatsKHR(physical[0],surface,&formats,&format);
    if((result!=VK_SUCCESS && result!=VK_INCOMPLETE) || formats!=1) return 15;
    int result_present=present_test(instance,physical[0],family,surface,&caps);
    if(result_present) return result_present;
    vkDestroySurfaceKHR(instance,surface,NULL);
    if(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical[0],surface,&caps)!=VK_ERROR_SURFACE_LOST_KHR) return 16;
    surface=VK_NULL_HANDLE;
    if(vkCreateWin32SurfaceKHR(instance,&surface_info,NULL,&surface)!=VK_SUCCESS || !surface) return 17;
    vkDestroySurfaceKHR(instance,surface,NULL);
    vkDestroyInstance(instance,NULL);
    return DestroyWindow(hwnd)?0:18;
}
