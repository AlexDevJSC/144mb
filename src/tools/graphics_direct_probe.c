/* SPDX-License-Identifier: MIT */
/* Model 6 host-side capability proof, not a guest DXGI implementation.
 * D3D12 renders directly into Vulkan WSI-owned images. SDL creates the
 * native window/surface once; no SDL framebuffer, readback or CPU pixels.
 * The intentionally synchronous two-frame test is not a benchmark. */
#define COBJMACROS
#define WIDL_C_INLINE_WRAPPERS
#define VKD3D_WIN32_WCHAR
#include <vkd3d.h>
#include <SDL.h>
#include <SDL_vulkan.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_profile_policy.h"

enum { MAX_IMAGES=8, MAX_DEVICES=32, MAX_FORMATS=128, MAX_EXTENSIONS=32, MAX_QUEUES=256 };
static const uint64_t timeout_ns=UINT64_C(10000000000);
static const GUID device_id={0x189819f1,0x1db6,0x4b57,{0xbe,0x54,0x18,0x21,0x33,0x9b,0x85,0xf7}};
static const GUID queue_id={0x0ec870a6,0x5d7e,0x4c22,{0x8c,0xfc,0x5b,0xaa,0xe0,0x76,0x16,0xed}};
static const GUID allocator_id={0x6102dee4,0xaf59,0x4b09,{0xb9,0x99,0xb4,0x4d,0x73,0xf0,0x9b,0x24}};
static const GUID list_id={0x5b160d0f,0xac1b,0x4185,{0x8b,0xa8,0xb3,0xae,0x42,0xa5,0xa4,0x55}};
static const GUID fence_id={0x0a753dcf,0xc4d8,0x4b91,{0xad,0xf6,0xbe,0x5a,0x60,0xd9,0x5a,0x76}};
static const GUID heap_id={0x8efb471d,0x616c,0x4f49,{0x90,0xf7,0x12,0x7b,0xb7,0x63,0xfa,0x51}};

static HRESULT signal_event(HANDLE event)
{
    /* Only polling fences is used in this host proof; no guest handles. */
    (void)event;
    return E_NOTIMPL;
}

static uint32_t clamp(uint32_t value,uint32_t lo,uint32_t hi)
{return value<lo?lo:value>hi?hi:value;}

static bool presentable(VkPhysicalDevice physical,VkSurfaceKHR surface)
{
    uint32_t count=0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,NULL);
    if(!count || count>MAX_QUEUES) return false;
    VkQueueFamilyProperties properties[MAX_QUEUES];
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,properties);
    for(uint32_t i=0;i<count;i++) {
        VkBool32 supported=VK_FALSE;
        if(properties[i].queueCount && (properties[i].queueFlags&VK_QUEUE_GRAPHICS_BIT) &&
           vkGetPhysicalDeviceSurfaceSupportKHR(physical,i,surface,&supported)==VK_SUCCESS &&
           supported) return true;
    }
    return false;
}

static VkPhysicalDevice choose_device(VkInstance instance,VkSurfaceKHR surface,const char *preference)
{
    VkPhysicalDevice devices[MAX_DEVICES];
    uint32_t count=0;
    if(vkEnumeratePhysicalDevices(instance,&count,NULL)!=VK_SUCCESS || !count || count>MAX_DEVICES ||
       vkEnumeratePhysicalDevices(instance,&count,devices)!=VK_SUCCESS) return VK_NULL_HANDLE;
    VkPhysicalDevice best=VK_NULL_HANDLE;
    int best_rank=-1;
    for(uint32_t i=0;i<count;i++) {
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(devices[i],&properties);
        bool cpu=properties.deviceType==VK_PHYSICAL_DEVICE_TYPE_CPU;
        if((cpu && (!preference || strcmp(preference,"cpu"))) ||
           nt_host_gpu_match(preference,properties.vendorID,cpu)<0 || !presentable(devices[i],surface)) continue;
        int rank=properties.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU?3:cpu?1:2;
        if(rank>best_rank) {best_rank=rank;best=devices[i];}
    }
    return best;
}

static bool choose_format(VkPhysicalDevice physical,VkSurfaceKHR surface,VkSurfaceFormatKHR *out)
{
    uint32_t count=0;
    VkSurfaceFormatKHR formats[MAX_FORMATS];
    if(vkGetPhysicalDeviceSurfaceFormatsKHR(physical,surface,&count,NULL)!=VK_SUCCESS ||
       !count || count>MAX_FORMATS ||
       vkGetPhysicalDeviceSurfaceFormatsKHR(physical,surface,&count,formats)!=VK_SUCCESS) return false;
    if(count==1 && formats[0].format==VK_FORMAT_UNDEFINED) {
        *out=(VkSurfaceFormatKHR){VK_FORMAT_B8G8R8A8_UNORM,formats[0].colorSpace};
        return true;
    }
    for(uint32_t i=0;i<count;i++)
        if((formats[i].format==VK_FORMAT_R8G8B8A8_UNORM || formats[i].format==VK_FORMAT_B8G8R8A8_UNORM) &&
           formats[i].colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {*out=formats[i];return true;}
    return false;
}

static bool wait_d3d12(ID3D12CommandQueue *queue,ID3D12Fence *fence,UINT64 value)
{
    if(FAILED(ID3D12CommandQueue_Signal(queue,fence,value))) return false;
    Uint32 start=SDL_GetTicks();
    while((Uint32)(SDL_GetTicks()-start)<10000u) {
        UINT64 done=ID3D12Fence_GetCompletedValue(fence);
        if(done==UINT64_MAX) return false;
        if(done>=value) return true;
        SDL_Delay(1);
    }
    return false;
}

#define REQUIRE(expr,msg) do { if(!(expr)) {fprintf(stderr,"M6 direct probe: %s\n",msg);goto cleanup;} } while(0)
#define VK_OK(expr) do { VkResult result_=(expr); if(result_!=VK_SUCCESS) {fprintf(stderr,"M6 direct probe: %s -> %d\n",#expr,(int)result_);goto cleanup;} } while(0)
#define D3D_OK(expr) do { HRESULT hr_=(expr); if(FAILED(hr_)) {fprintf(stderr,"M6 direct probe: %s -> 0x%08" PRIx32 "\n",#expr,(uint32_t)hr_);goto cleanup;} } while(0)

int main(void)
{
    const char *preference=getenv("NT_HOST_GPU_PREFERENCE");
    if(!nt_host_gpu_valid(preference)) {fputs("invalid NT_HOST_GPU_PREFERENCE\n",stderr);return 2;}
    SDL_Window *window=NULL;
    struct vkd3d_instance *instance=NULL;
    VkInstance vk_instance=VK_NULL_HANDLE;
    VkSurfaceKHR surface=VK_NULL_HANDLE;
    VkDevice vk_device=VK_NULL_HANDLE;
    VkSwapchainKHR swapchain=VK_NULL_HANDLE;
    VkFence acquired=VK_NULL_HANDLE;
    ID3D12Device *device=NULL;
    ID3D12CommandQueue *queue=NULL;
    ID3D12CommandAllocator *allocator=NULL;
    ID3D12GraphicsCommandList *list=NULL;
    ID3D12Fence *fence=NULL;
    ID3D12DescriptorHeap *heap=NULL;
    ID3D12Resource *buffers[MAX_IMAGES]={0};
    VkImage images[MAX_IMAGES];
    unsigned frames=0;
    bool inflight=false;
    int status=1;

    REQUIRE(SDL_Init(SDL_INIT_VIDEO)==0,SDL_GetError());
    window=SDL_CreateWindow("NT Graphics Direct — D3D12 WSI",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
                            320,240,SDL_WINDOW_VULKAN|SDL_WINDOW_SHOWN);
    REQUIRE(window,SDL_GetError());
    const char *extensions[MAX_EXTENSIONS];
    unsigned int extension_count=0;
    REQUIRE(SDL_Vulkan_GetInstanceExtensions(window,&extension_count,NULL) &&
            extension_count && extension_count<=MAX_EXTENSIONS,"surface extension list unavailable");
    REQUIRE(SDL_Vulkan_GetInstanceExtensions(window,&extension_count,extensions),SDL_GetError());
    const struct vkd3d_application_info app={.type=VKD3D_STRUCTURE_TYPE_APPLICATION_INFO,
        .application_name="NT-Graphics-Direct",.api_version=VKD3D_API_VERSION_1_2};
    const struct vkd3d_instance_create_info instance_info={.type=VKD3D_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .next=&app,.pfn_signal_event=signal_event,.wchar_size=sizeof(uint16_t),
        .pfn_vkGetInstanceProcAddr=vkGetInstanceProcAddr,.instance_extensions=extensions,
        .instance_extension_count=extension_count};
    D3D_OK(vkd3d_create_instance(&instance_info,&instance));
    vk_instance=vkd3d_instance_get_vk_instance(instance);
    REQUIRE(SDL_Vulkan_CreateSurface(window,vk_instance,&surface),SDL_GetError());
    VkPhysicalDevice physical=choose_device(vk_instance,surface,preference);
    REQUIRE(physical,"no requested GPU supports the native surface");
    const char *device_extensions[]={VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    const struct vkd3d_device_create_info device_info={.type=VKD3D_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .minimum_feature_level=D3D_FEATURE_LEVEL_11_0,.instance=instance,.vk_physical_device=physical,
        .device_extensions=device_extensions,.device_extension_count=1};
    D3D_OK(vkd3d_create_device(&device_info,&device_id,(void**)&device));
    vk_device=vkd3d_get_vk_device(device);
    const D3D12_COMMAND_QUEUE_DESC queue_desc={.Type=D3D12_COMMAND_LIST_TYPE_DIRECT};
    D3D_OK(ID3D12Device_CreateCommandQueue(device,&queue_desc,&queue_id,(void**)&queue));
    uint32_t family=vkd3d_get_vk_queue_family_index(queue);
    VkBool32 can_present=VK_FALSE;
    VK_OK(vkGetPhysicalDeviceSurfaceSupportKHR(physical,family,surface,&can_present));
    REQUIRE(can_present,"D3D12 graphics queue cannot present to this surface");

    VkSurfaceCapabilitiesKHR caps;
    VK_OK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical,surface,&caps));
    VkSurfaceFormatKHR format;
    REQUIRE(choose_format(physical,surface,&format),"no compatible RGBA/BGRA surface format");
    const VkImageUsageFlags usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    REQUIRE((caps.supportedUsageFlags&usage)==usage,"surface image cannot be a D3D12 render target");
    VkExtent2D extent=caps.currentExtent;
    if(extent.width==UINT32_MAX) {
        int w=0,h=0;SDL_Vulkan_GetDrawableSize(window,&w,&h);
        REQUIRE(w>0 && h>0,"invalid drawable dimensions");
        extent=(VkExtent2D){clamp((uint32_t)w,caps.minImageExtent.width,caps.maxImageExtent.width),
                           clamp((uint32_t)h,caps.minImageExtent.height,caps.maxImageExtent.height)};
    }
    REQUIRE(extent.width && extent.height && extent.width<=4096 && extent.height<=4096,"invalid WSI extent");
    uint32_t count=caps.minImageCount>2?caps.minImageCount:2;
    if(caps.maxImageCount && count>caps.maxImageCount) count=caps.maxImageCount;
    REQUIRE(count && count<=MAX_IMAGES,"unsupported WSI image count");
    VkCompositeAlphaFlagBitsKHR alpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if(!(caps.supportedCompositeAlpha&alpha)) {
        uint32_t bits=caps.supportedCompositeAlpha;
        REQUIRE(bits,"no compositor alpha mode");
        alpha=(VkCompositeAlphaFlagBitsKHR)(bits&(~bits+1u));
    }
    const VkSwapchainCreateInfoKHR create={.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface=surface,.minImageCount=count,.imageFormat=format.format,.imageColorSpace=format.colorSpace,
        .imageExtent=extent,.imageArrayLayers=1,.imageUsage=usage,.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE,
        .preTransform=caps.currentTransform,.compositeAlpha=alpha,.presentMode=VK_PRESENT_MODE_FIFO_KHR,.clipped=VK_TRUE};
    VK_OK(vkCreateSwapchainKHR(vk_device,&create,NULL,&swapchain));
    VK_OK(vkGetSwapchainImagesKHR(vk_device,swapchain,&count,NULL));
    REQUIRE(count && count<=MAX_IMAGES,"WSI returned too many images");
    VK_OK(vkGetSwapchainImagesKHR(vk_device,swapchain,&count,images));
    const VkFenceCreateInfo fence_info={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK_OK(vkCreateFence(vk_device,&fence_info,NULL,&acquired));

    /* Each D3D12 backbuffer is the actual WSI VkImage, not a second
     * allocated render target. libvkd3d owns the COM wrapper, WSI owns
     * the image allocation. No CopyResource / Map / CPU pixel transfer. */
    struct vkd3d_image_resource_create_info wrap={.type=VKD3D_STRUCTURE_TYPE_IMAGE_RESOURCE_CREATE_INFO,
        .desc={.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D,.Width=extent.width,.Height=extent.height,
            .DepthOrArraySize=1,.MipLevels=1,
            .Format=format.format==VK_FORMAT_R8G8B8A8_UNORM?DXGI_FORMAT_R8G8B8A8_UNORM:DXGI_FORMAT_B8G8R8A8_UNORM,
            .SampleDesc={1,0},.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN,.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET},
        .flags=VKD3D_RESOURCE_INITIAL_STATE_TRANSITION|VKD3D_RESOURCE_PRESENT_STATE_TRANSITION,
        .present_state=D3D12_RESOURCE_STATE_PRESENT};
    for(uint32_t i=0;i<count;i++) {
        wrap.vk_image=images[i];
        D3D_OK(vkd3d_create_image_resource(device,&wrap,&buffers[i]));
    }
    const D3D12_DESCRIPTOR_HEAP_DESC heap_desc={.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV,.NumDescriptors=1};
    D3D_OK(ID3D12Device_CreateDescriptorHeap(device,&heap_desc,&heap_id,(void**)&heap));
    D3D_OK(ID3D12Device_CreateCommandAllocator(device,D3D12_COMMAND_LIST_TYPE_DIRECT,&allocator_id,(void**)&allocator));
    D3D_OK(ID3D12Device_CreateCommandList(device,0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator,NULL,&list_id,(void**)&list));
    D3D_OK(ID3D12GraphicsCommandList_Close(list));
    D3D_OK(ID3D12Device_CreateFence(device,0,D3D12_FENCE_FLAG_NONE,&fence_id,(void**)&fence));
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv=ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(heap);

    static const float colors[2][4]={{0.8f,0.05f,0.1f,1},{0.05f,0.8f,0.2f,1}};
    for(unsigned frame=0;frame<2;frame++) {
        SDL_PumpEvents();
        uint32_t index=UINT32_MAX;
        VkResult acquire=vkAcquireNextImageKHR(vk_device,swapchain,timeout_ns,VK_NULL_HANDLE,acquired,&index);
        REQUIRE((acquire==VK_SUCCESS || acquire==VK_SUBOPTIMAL_KHR) && index<count,"acquire failed");
        inflight=true;
        VK_OK(vkWaitForFences(vk_device,1,&acquired,VK_TRUE,timeout_ns));
        VK_OK(vkResetFences(vk_device,1,&acquired));
        D3D_OK(ID3D12CommandAllocator_Reset(allocator));
        D3D_OK(ID3D12GraphicsCommandList_Reset(list,allocator,NULL));
        ID3D12Device_CreateRenderTargetView(device,buffers[index],NULL,rtv);
        D3D12_RESOURCE_BARRIER barrier={.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
            .Transition={.pResource=buffers[index],.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            .StateBefore=D3D12_RESOURCE_STATE_PRESENT,.StateAfter=D3D12_RESOURCE_STATE_RENDER_TARGET}};
        ID3D12GraphicsCommandList_ResourceBarrier(list,1,&barrier);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list,rtv,colors[frame],0,NULL);
        barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_PRESENT;
        ID3D12GraphicsCommandList_ResourceBarrier(list,1,&barrier);
        D3D_OK(ID3D12GraphicsCommandList_Close(list));
        ID3D12CommandList *lists[]={(ID3D12CommandList*)list};
        ID3D12CommandQueue_ExecuteCommandLists(queue,1,lists);
        REQUIRE(wait_d3d12(queue,fence,frame+1),"D3D12 render fence failed or timed out");
        const VkPresentInfoKHR present={.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,.swapchainCount=1,
            .pSwapchains=&swapchain,.pImageIndices=&index};
        VkQueue native_queue=vkd3d_acquire_vk_queue(queue);
        REQUIRE(native_queue,"cannot acquire libvkd3d queue");
        VkResult result=vkQueuePresentKHR(native_queue,&present);
        VkResult idle=vkQueueWaitIdle(native_queue);
        vkd3d_release_vk_queue(queue);
        REQUIRE((result==VK_SUCCESS || result==VK_SUBOPTIMAL_KHR) && idle==VK_SUCCESS,"WSI present failed");
        inflight=false;
        ++frames;
        SDL_Delay(80);
    }
    status=0;
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(physical,&properties);
    printf("PASS M6 D3D12 -> WSI: %u frames; GPU vendor=0x%04" PRIx32 " device=0x%04" PRIx32
           "; device_type=%u; SDL=%s; images=%" PRIu32 "; frame=%" PRIu32 "x%" PRIu32
           "; explicit CPU pixel bytes=0; direct wrapped WSI images\n",
           frames,properties.vendorID,properties.deviceID,(unsigned)properties.deviceType,SDL_GetCurrentVideoDriver(),count,extent.width,extent.height);
cleanup:
    /* On timeout or lost synchronization the short-lived probe exits;
     * do not destroy resources which could still be accessed by GPU. */
    if(inflight) return 1;
    if(vk_device && vkDeviceWaitIdle(vk_device)!=VK_SUCCESS) return 1;
    if(list) ID3D12GraphicsCommandList_Release(list);
    if(allocator) ID3D12CommandAllocator_Release(allocator);
    if(fence) ID3D12Fence_Release(fence);
    if(heap) ID3D12DescriptorHeap_Release(heap);
    for(unsigned i=0;i<MAX_IMAGES;i++) if(buffers[i]) ID3D12Resource_Release(buffers[i]);
    if(acquired) vkDestroyFence(vk_device,acquired,NULL);
    if(swapchain) vkDestroySwapchainKHR(vk_device,swapchain,NULL);
    if(queue) ID3D12CommandQueue_Release(queue);
    if(device) ID3D12Device_Release(device);
    if(surface) vkDestroySurfaceKHR(vk_instance,surface,NULL);
    if(instance) vkd3d_instance_decref(instance);
    if(window) SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}
