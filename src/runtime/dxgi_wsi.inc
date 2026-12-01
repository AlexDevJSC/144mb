/* SPDX-License-Identifier: MIT */
/* Included after the DXGI chain definitions. Native WSI presentation.
 * Guest logical backbuffers have stable identity and GPU-local memory.
 * A GPU blit translates DXGI's cyclic index/extent/format to acquired WSI
 * images. No CPU staging or mapping. Only the desktop owner thread may
 * change the surface/chain; concurrent guest submissions are not supported. */
#include <SDL.h>
#include <SDL_vulkan.h>
#include <inttypes.h>
#include <stdio.h>
#include <time.h>

enum { WSI_MAX_IMAGES=8,WSI_MAX_FORMATS=128,WSI_MAX_MODES=32 };
#define WSI_TIMEOUT UINT64_C(10000000000)
#define CHAIN_BUSY ((HRESULT)0x887a000a)
struct wsi_frame {
    VkImage image;
    VkDeviceMemory memory;
    ID3D12Resource *resource;
    VkCommandBuffer command;
    VkCommandBuffer cached[WSI_MAX_IMAGES];
    VkFence fence;
    VkSemaphore acquire;
};
struct nt_wsi {
    void *native;
    VkInstance instance;
    VkPhysicalDevice physical;
    VkDevice device;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkCommandPool pool;
    VkExtent2D extent;
    VkFormat format,source_format;
    VkPresentModeKHR mode;
    uint32_t family,count;
    VkImage images[WSI_MAX_IMAGES];
    VkSemaphore ready[WSI_MAX_IMAGES];
    struct wsi_frame frames[CHAIN_MAX_BUFFERS];
    bool stale,surface_lost;
    uint64_t refreshes;
    uint64_t gpu_bytes,wait_ns,present_ns,frames_done,copy_frames,blit_frames,recorded,cache_hits,blocked_fences;
    uint64_t render_wait_ns;
};
static uint64_t wsi_now(void)
{
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t)) return 0;
    return (uint64_t)t.tv_sec*UINT64_C(1000000000)+(uint64_t)t.tv_nsec;
}
static HRESULT wsi_hr(VkResult r)
{
    switch(r) {
    case VK_SUCCESS:case VK_SUBOPTIMAL_KHR:return S_OK;
    case VK_TIMEOUT:case VK_NOT_READY:return CHAIN_BUSY;
    case VK_ERROR_OUT_OF_DATE_KHR:case VK_ERROR_SURFACE_LOST_KHR:return NT_DXGI_ERROR_NOT_CURRENTLY_AVAILABLE;
    case VK_ERROR_DEVICE_LOST:return CHAIN_REMOVED;
    case VK_ERROR_OUT_OF_DEVICE_MEMORY:case VK_ERROR_OUT_OF_HOST_MEMORY:return E_OUTOFMEMORY;
    default:return NT_DXGI_ERROR_UNSUPPORTED;
    }
}
static uint32_t wsi_clamp(uint32_t x,uint32_t a,uint32_t b)
{return x<a?a:x>b?b:x;}
static void wsi_barrier(VkCommandBuffer cmd,VkImage image,VkImageLayout old,VkImageLayout new_layout,
                        VkAccessFlags src,VkAccessFlags dst,VkPipelineStageFlags src_stage,VkPipelineStageFlags dst_stage)
{
    VkImageMemoryBarrier barrier={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask=src,.dstAccessMask=dst,.oldLayout=old,.newLayout=new_layout,
        .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
        .image=image,.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
    vkCmdPipelineBarrier(cmd,src_stage,dst_stage,0,0,NULL,0,NULL,1,&barrier);
}
static bool wsi_resources_idle(struct nt_wsi *w)
{
    for(size_t i=0;i<CHAIN_MAX_BUFFERS;i++) if(w->frames[i].resource) {
        ID3D12Resource *res=w->frames[i].resource;
        ULONG count=ID3D12Resource_AddRef(res);
        ID3D12Resource_Release(res);
        if(count!=2) return false;
        /* libvkd3d internal references can survive COM refs, e.g. an
         * allocator still records a resource. Never free its VkImage. */
        ULONG internal=vkd3d_resource_incref(res);
        vkd3d_resource_decref(res);
        if(internal!=2) return false;
    }
    return true;
}
static VkResult wsi_queue_idle(struct readback_chain *c)
{
    VkQueue q=vkd3d_acquire_vk_queue(c->queue);
    if(!q) return VK_ERROR_DEVICE_LOST;
    VkResult r=vkQueueWaitIdle(q);
    vkd3d_release_vk_queue(c->queue);
    return r;
}
static bool wsi_destroy(struct readback_chain *c)
{
    struct nt_wsi *w=c->wsi;
    if(!w) return true;
    if(!nt_runtime_desktop_active() || c->broken) return false;
    /* Queue idle is teardown/resize only. It also retires WSI presentation
     * semaphores; per-frame path never waits for the entire queue. */
    if(w->device && wsi_queue_idle(c)!=VK_SUCCESS) return false;
    if(!wsi_resources_idle(w)) return false;
    if(w->pool) vkDestroyCommandPool(w->device,w->pool,NULL);
    for(size_t i=0;i<CHAIN_MAX_BUFFERS;i++) {
        struct wsi_frame *f=&w->frames[i];
        if(f->resource) ID3D12Resource_Release(f->resource);
        if(f->image) vkDestroyImage(w->device,f->image,NULL);
        if(f->memory) vkFreeMemory(w->device,f->memory,NULL);
        if(f->acquire) vkDestroySemaphore(w->device,f->acquire,NULL);
        if(f->fence) vkDestroyFence(w->device,f->fence,NULL);
        c->buffers.images[i]=NULL;
    }
    for(size_t i=0;i<WSI_MAX_IMAGES;i++) if(w->ready[i]) vkDestroySemaphore(w->device,w->ready[i],NULL);
    if(w->swapchain) vkDestroySwapchainKHR(w->device,w->swapchain,NULL);
    if(w->surface) vkDestroySurfaceKHR(w->instance,w->surface,NULL);
    if(w->native) nt_runtime_vulkan_window_release(c->window,w->native);
    if(w->frames_done)
        fprintf(stderr,"NT-GRAPHICS direct frames=%" PRIu64 " gpu_blit_source_bytes=%" PRIu64
            " cpu_pixel_bytes=0 acquire_wait_ns=%" PRIu64 " present_call_ns=%" PRIu64
            " copy_frames=%" PRIu64 " blit_frames=%" PRIu64 " recorded=%" PRIu64 " cache_hits=%" PRIu64
            " blocked_fences=%" PRIu64 " d3d12_wait_ns=%" PRIu64 " wsi_refreshes=%" PRIu64 "\n",
            w->frames_done,w->gpu_bytes,w->wait_ns,w->present_ns,w->copy_frames,w->blit_frames,
            w->recorded,w->cache_hits,w->blocked_fences,w->render_wait_ns,w->refreshes);
    free(w);c->wsi=NULL;
    return true;
}
static HRESULT wsi_choose_format(struct nt_wsi *w,VkSurfaceFormatKHR *out)
{
    uint32_t count=0;VkSurfaceFormatKHR formats[WSI_MAX_FORMATS];
    VkResult r=vkGetPhysicalDeviceSurfaceFormatsKHR(w->physical,w->surface,&count,NULL);
    if(r!=VK_SUCCESS || !count || count>WSI_MAX_FORMATS) return NT_DXGI_ERROR_UNSUPPORTED;
    r=vkGetPhysicalDeviceSurfaceFormatsKHR(w->physical,w->surface,&count,formats);
    if(r!=VK_SUCCESS) return wsi_hr(r);
    for(unsigned pass=0;pass<2;pass++) for(uint32_t i=0;i<count;i++) {
        VkFormat format=formats[i].format;
        if(format==VK_FORMAT_UNDEFINED) format=w->source_format;
        if(pass==0 && format!=w->source_format) continue;
        if(format!=VK_FORMAT_R8G8B8A8_UNORM && format!=VK_FORMAT_B8G8R8A8_UNORM) continue;
        if(formats[i].colorSpace!=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) continue;
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(w->physical,format,&props);
        if(!(props.optimalTilingFeatures&VK_FORMAT_FEATURE_TRANSFER_DST_BIT)) continue;
        if(!(props.optimalTilingFeatures&VK_FORMAT_FEATURE_BLIT_DST_BIT)) continue;
        *out=(VkSurfaceFormatKHR){format,formats[i].colorSpace};return S_OK;
    }
    return NT_DXGI_ERROR_UNSUPPORTED;
}
static HRESULT wsi_swapchain(struct nt_wsi *w,VkSwapchainKHR old,bool *retired)
{
    VkBool32 supported=VK_FALSE;
    VkResult r=vkGetPhysicalDeviceSurfaceSupportKHR(w->physical,w->family,w->surface,&supported);
    if(r!=VK_SUCCESS || !supported) return NT_DXGI_ERROR_UNSUPPORTED;
    VkSurfaceCapabilitiesKHR caps;
    r=vkGetPhysicalDeviceSurfaceCapabilitiesKHR(w->physical,w->surface,&caps);
    if(r!=VK_SUCCESS) return wsi_hr(r);
    if(!(caps.supportedUsageFlags&VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return NT_DXGI_ERROR_UNSUPPORTED;
    VkSurfaceFormatKHR format={0};
    HRESULT hr=wsi_choose_format(w,&format);
    if(hr!=S_OK) return hr;
    w->format=format.format;
    w->extent=caps.currentExtent;
    if(w->extent.width==UINT32_MAX) {
        int width=0,height=0;SDL_Vulkan_GetDrawableSize(w->native,&width,&height);
        if(width<=0 || height<=0) return NT_DXGI_ERROR_NOT_CURRENTLY_AVAILABLE;
        w->extent=(VkExtent2D){wsi_clamp((uint32_t)width,caps.minImageExtent.width,caps.maxImageExtent.width),
            wsi_clamp((uint32_t)height,caps.minImageExtent.height,caps.maxImageExtent.height)};
    }
    if(!w->extent.width || !w->extent.height || w->extent.width>CHAIN_MAX_SIDE || w->extent.height>CHAIN_MAX_SIDE)
        return NT_DXGI_ERROR_UNSUPPORTED;
    uint32_t count=caps.minImageCount>2?caps.minImageCount:2;
    if(caps.maxImageCount && count>caps.maxImageCount) count=caps.maxImageCount;
    if(!count || count>WSI_MAX_IMAGES) return NT_DXGI_ERROR_UNSUPPORTED;
    VkCompositeAlphaFlagBitsKHR alpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if(!(caps.supportedCompositeAlpha&alpha)) {
        uint32_t bits=caps.supportedCompositeAlpha;
        if(!bits) return NT_DXGI_ERROR_UNSUPPORTED;
        alpha=(VkCompositeAlphaFlagBitsKHR)(bits&(~bits+1u));
    }
    /* FIFO guaranteed. MAILBOX opt-in via explicit interval-0 policy is a
     * separate future contract: do not advertise tearing support. */
    w->mode=VK_PRESENT_MODE_FIFO_KHR;
    VkSwapchainCreateInfoKHR info={.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface=w->surface,.minImageCount=count,.imageFormat=format.format,.imageColorSpace=format.colorSpace,
        .imageExtent=w->extent,.imageArrayLayers=1,.imageUsage=VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .imageSharingMode=VK_SHARING_MODE_EXCLUSIVE,.preTransform=caps.currentTransform,
        .compositeAlpha=alpha,.presentMode=w->mode,.clipped=VK_TRUE,.oldSwapchain=old};
    if(old && retired) *retired=true;
    r=vkCreateSwapchainKHR(w->device,&info,NULL,&w->swapchain);
    if(r!=VK_SUCCESS) return wsi_hr(r);
    r=vkGetSwapchainImagesKHR(w->device,w->swapchain,&w->count,NULL);
    if(r!=VK_SUCCESS || !w->count || w->count>WSI_MAX_IMAGES ||
       (uint64_t)w->extent.width*w->extent.height*4*w->count>UINT64_C(256)*1024*1024)
        return NT_DXGI_ERROR_UNSUPPORTED;
    r=vkGetSwapchainImagesKHR(w->device,w->swapchain,&w->count,w->images);
    if(r!=VK_SUCCESS) return wsi_hr(r);
    VkSemaphoreCreateInfo sem={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for(uint32_t i=0;i<w->count;i++) {
        r=vkCreateSemaphore(w->device,&sem,NULL,&w->ready[i]);
        if(r!=VK_SUCCESS) return wsi_hr(r);
    }
    return S_OK;
}
static HRESULT wsi_frame_create(struct readback_chain *c,const struct chain_desc1 *d,uint32_t i,VkFormat format)
{
    struct nt_wsi *w=c->wsi;
    struct wsi_frame *f=&w->frames[i];
    VkImageCreateInfo image={.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,.imageType=VK_IMAGE_TYPE_2D,
        .format=format,.extent={d->width,d->height,1},.mipLevels=1,.arrayLayers=1,
        .samples=VK_SAMPLE_COUNT_1_BIT,.tiling=VK_IMAGE_TILING_OPTIMAL,
        .usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|
            VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode=VK_SHARING_MODE_EXCLUSIVE,.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED};
    VkImageFormatProperties limits;
    VkResult r=vkGetPhysicalDeviceImageFormatProperties(w->physical,format,image.imageType,image.tiling,
        image.usage,0,&limits);
    if(r!=VK_SUCCESS || d->width>limits.maxExtent.width || d->height>limits.maxExtent.height)
        return NT_DXGI_ERROR_UNSUPPORTED;
    r=vkCreateImage(w->device,&image,NULL,&f->image);
    if(r!=VK_SUCCESS) return wsi_hr(r);
    VkMemoryRequirements req;
    VkPhysicalDeviceMemoryProperties mem;
    vkGetImageMemoryRequirements(w->device,f->image,&req);
    vkGetPhysicalDeviceMemoryProperties(w->physical,&mem);
    uint32_t type=UINT32_MAX;
    for(uint32_t t=0;t<mem.memoryTypeCount;t++)
        if((req.memoryTypeBits&(1u<<t)) && (mem.memoryTypes[t].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            {type=t;break;}
    if(type==UINT32_MAX || req.size>CHAIN_MAX_BYTES/d->count) return E_OUTOFMEMORY;
    VkMemoryAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,.memoryTypeIndex=type};
    r=vkAllocateMemory(w->device,&alloc,NULL,&f->memory);
    if(r!=VK_SUCCESS) return wsi_hr(r);
    r=vkBindImageMemory(w->device,f->image,f->memory,0);
    if(r!=VK_SUCCESS) return wsi_hr(r);
    /* Present is a transfer-source state for these logical backbuffers;
     * initial layout is established by us, not libvkd3d. */
    const struct vkd3d_image_resource_create_info wrap={.type=VKD3D_STRUCTURE_TYPE_IMAGE_RESOURCE_CREATE_INFO,
        .vk_image=f->image,.desc={.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D,.Width=d->width,.Height=d->height,
            .DepthOrArraySize=1,.MipLevels=1,.Format=d->format,.SampleDesc={1,0},
            .Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN,.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET},
        .flags=VKD3D_RESOURCE_PRESENT_STATE_TRANSITION,.present_state=D3D12_RESOURCE_STATE_COPY_SOURCE};
    HRESULT hr=vkd3d_create_image_resource(c->device,&wrap,&f->resource);
    if(FAILED(hr)) return hr;
    c->buffers.images[i]=f->resource;
    VkFenceCreateInfo fence={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,.flags=VK_FENCE_CREATE_SIGNALED_BIT};
    VkSemaphoreCreateInfo sem={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkCommandBufferAllocateInfo cmds={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=w->pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    if((r=vkCreateFence(w->device,&fence,NULL,&f->fence))!=VK_SUCCESS ||
       (r=vkCreateSemaphore(w->device,&sem,NULL,&f->acquire))!=VK_SUCCESS ||
       (r=vkAllocateCommandBuffers(w->device,&cmds,&f->command))!=VK_SUCCESS) return wsi_hr(r);
    return S_OK;
}
static HRESULT wsi_init_images(struct readback_chain *c,const struct chain_desc1 *d)
{
    struct nt_wsi *w=c->wsi;
    struct wsi_frame *first=&w->frames[0];
    const VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VkResult r=vkBeginCommandBuffer(first->command,&begin);
    if(r!=VK_SUCCESS) return wsi_hr(r);
    for(uint32_t i=0;i<d->count;i++) {
        VkImage image=w->frames[i].image;
        wsi_barrier(first->command,image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,
            VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        const VkClearColorValue black={{0,0,0,1}};
        const VkImageSubresourceRange range={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdClearColorImage(first->command,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&black,1,&range);
        wsi_barrier(first->command,image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
    }
    if((r=vkEndCommandBuffer(first->command))!=VK_SUCCESS ||
       (r=vkResetFences(w->device,1,&first->fence))!=VK_SUCCESS) return wsi_hr(r);
    VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&first->command};
    VkQueue q=vkd3d_acquire_vk_queue(c->queue);
    if(!q) return CHAIN_REMOVED;
    r=vkQueueSubmit(q,1,&submit,first->fence);
    vkd3d_release_vk_queue(c->queue);
    if(r!=VK_SUCCESS) return wsi_hr(r);
    r=vkWaitForFences(w->device,1,&first->fence,VK_TRUE,WSI_TIMEOUT);
    if(r!=VK_SUCCESS) {c->broken=true;return CHAIN_REMOVED;}
    return S_OK;
}
static HRESULT wsi_create(struct readback_chain *c,const struct chain_desc1 *d)
{
    struct nt_wsi *w=calloc(1,sizeof(*w));
    if(!w) return E_OUTOFMEMORY;
    c->wsi=w;
    w->instance=vkd3d_instance_get_vk_instance(vkd3d_instance_from_device(c->device));
    w->device=vkd3d_get_vk_device(c->device);w->physical=vkd3d_get_vk_physical_device(c->device);
    w->family=vkd3d_get_vk_queue_family_index(c->queue);
    if(w->physical) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(w->physical,&props);
        const char *pref=getenv("NT_HOST_GPU_PREFERENCE");
        if(props.deviceType==VK_PHYSICAL_DEVICE_TYPE_CPU && (!pref || strcmp(pref,"cpu")))
            return NT_DXGI_ERROR_UNSUPPORTED;
    }
    if(!w->instance || !w->device ||
       !vkGetDeviceProcAddr(w->device,"vkCreateSwapchainKHR") ||
       !vkGetInstanceProcAddr(w->instance,"vkGetPhysicalDeviceSurfaceSupportKHR"))
        return NT_DXGI_ERROR_UNSUPPORTED;
    w->native=nt_runtime_vulkan_window_acquire(c->window);
    if(!w->native) return NT_DXGI_ERROR_UNSUPPORTED;
    if(!SDL_Vulkan_CreateSurface(w->native,w->instance,&w->surface) ||
       !nt_runtime_vulkan_window_commit(c->window,w->native))
        return NT_DXGI_ERROR_UNSUPPORTED;
    w->source_format=d->format==DXGI_FORMAT_R8G8B8A8_UNORM?VK_FORMAT_R8G8B8A8_UNORM:VK_FORMAT_B8G8R8A8_UNORM;
    HRESULT hr=wsi_swapchain(w,VK_NULL_HANDLE,NULL);
    if(FAILED(hr)) return hr;
    VkFormat format=d->format==DXGI_FORMAT_R8G8B8A8_UNORM?VK_FORMAT_R8G8B8A8_UNORM:VK_FORMAT_B8G8R8A8_UNORM;
    VkFormatProperties props;
    vkGetPhysicalDeviceFormatProperties(w->physical,format,&props);
    if(!(props.optimalTilingFeatures&VK_FORMAT_FEATURE_BLIT_SRC_BIT)) return NT_DXGI_ERROR_UNSUPPORTED;
    VkCommandPoolCreateInfo pool={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,.queueFamilyIndex=w->family};
    VkResult r=vkCreateCommandPool(w->device,&pool,NULL,&w->pool);
    if(r!=VK_SUCCESS) return wsi_hr(r);
    for(uint32_t i=0;i<d->count;i++) {
        hr=wsi_frame_create(c,d,i,format);
        if(FAILED(hr)) return hr;
    }
    return wsi_init_images(c,d);
}
/* Recreate only compositor-owned images. Preserve the HWND, native SDL
 * lease, logical D3D12 buffers, COM identity and current DXGI index.
 * oldSwapchain is retired even if vkCreateSwapchainKHR fails. */
static void wsi_invalidate_commands(struct nt_wsi *w)
{
    for(size_t i=0;i<CHAIN_MAX_BUFFERS;i++)
        for(size_t j=0;j<WSI_MAX_IMAGES;j++) if(w->frames[i].cached[j]) {
            vkFreeCommandBuffers(w->device,w->pool,1,&w->frames[i].cached[j]);
            w->frames[i].cached[j]=VK_NULL_HANDLE;
        }
}
static HRESULT wsi_refresh(struct readback_chain *c)
{
    struct nt_wsi *w=c->wsi;
    if(w->surface_lost) return NT_DXGI_ERROR_NOT_CURRENTLY_AVAILABLE;
    if(wsi_queue_idle(c)!=VK_SUCCESS) {c->broken=true;return CHAIN_REMOVED;}
    struct nt_wsi next=*w;
    next.swapchain=VK_NULL_HANDLE;next.count=0;
    memset(next.ready,0,sizeof(next.ready));
    memset(next.images,0,sizeof(next.images));
    bool retired=false;
    HRESULT hr=wsi_swapchain(&next,w->swapchain,&retired);
    if(hr!=S_OK) {
        for(size_t i=0;i<WSI_MAX_IMAGES;i++) if(next.ready[i])
            vkDestroySemaphore(w->device,next.ready[i],NULL);
        if(next.swapchain) vkDestroySwapchainKHR(w->device,next.swapchain,NULL);
        if(retired) c->broken=true;
        return hr;
    }
    wsi_invalidate_commands(w);
    for(size_t i=0;i<WSI_MAX_IMAGES;i++) if(w->ready[i])
        vkDestroySemaphore(w->device,w->ready[i],NULL);
    vkDestroySwapchainKHR(w->device,w->swapchain,NULL);
    w->swapchain=next.swapchain;w->count=next.count;w->extent=next.extent;
    w->format=next.format;w->mode=next.mode;
    memcpy(w->ready,next.ready,sizeof(w->ready));
    memcpy(w->images,next.images,sizeof(w->images));
    w->stale=false;++w->refreshes;
    return S_OK;
}
static HRESULT wsi_present(struct readback_chain *c)
{
    struct nt_wsi *w=c->wsi;
    int visibility=nt_runtime_vulkan_window_status(c->window,w->native);
    if(!visibility) return NT_DXGI_ERROR_INVALID_CALL;
    if(visibility==2) return CHAIN_OCCLUDED;
    if(w->stale) {
        HRESULT refreshed=wsi_refresh(c);
        if(refreshed!=S_OK) return refreshed;
    }
    /* Start the D3D12 ordering fence before acquisition. While WSI
     * waits for an image, the already queued D3D12 rendering can finish.
     * Always prove completion before reading the logical backbuffer. */
    HRESULT ordered=chain_begin_wait(c);
    if(FAILED(ordered)) return ordered;
    struct wsi_frame *f=&w->frames[c->current];
    uint64_t start=wsi_now();
    VkResult r=vkGetFenceStatus(w->device,f->fence);
    if(r==VK_NOT_READY) {++w->blocked_fences;r=vkWaitForFences(w->device,1,&f->fence,VK_TRUE,WSI_TIMEOUT);}
    if(r!=VK_SUCCESS) goto broken;
    uint32_t index=UINT32_MAX;
    r=vkAcquireNextImageKHR(w->device,w->swapchain,WSI_TIMEOUT,f->acquire,VK_NULL_HANDLE,&index);
    w->wait_ns+=wsi_now()-start;
    start=wsi_now();
    ordered=chain_finish_wait(c);
    w->render_wait_ns+=wsi_now()-start;
    if(FAILED(ordered)) goto broken;
    if(r==VK_ERROR_OUT_OF_DATE_KHR || r==VK_ERROR_SURFACE_LOST_KHR) {
        w->stale=true;w->surface_lost=r==VK_ERROR_SURFACE_LOST_KHR;return wsi_hr(r);
    }
    if(r==VK_TIMEOUT || r==VK_NOT_READY) return CHAIN_BUSY;
    if((r!=VK_SUCCESS && r!=VK_SUBOPTIMAL_KHR) || index>=w->count) goto broken;
    bool suboptimal=r==VK_SUBOPTIMAL_KHR;
    /* Image acquired: failures after this point quarantine the chain.
     * Each acquire semaphore belongs to a logical frame; each present
     * semaphore belongs to a WSI image and is reused only after reacquire. */
    /* Cache one executable command per logical buffer / WSI image pair.
     * Each pair is only reused after its logical fence has retired.
     * UNDEFINED discards the old WSI image; acquisition is still required. */
    bool exact=w->source_format==w->format && c->source_width==w->extent.width &&
        c->source_height==w->extent.height;
    VkCommandBuffer cmd=f->cached[index];
    if(!cmd) {
    VkCommandBufferAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=w->pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    if((r=vkAllocateCommandBuffers(w->device,&alloc,&cmd))!=VK_SUCCESS) goto broken;
    f->cached[index]=cmd;
    VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if((r=vkBeginCommandBuffer(cmd,&begin))!=VK_SUCCESS) goto broken;
    wsi_barrier(cmd,f->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
    wsi_barrier(cmd,w->images[index],VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
    const VkImageBlit blit={.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},
        .srcOffsets={{0,0,0},{(int32_t)c->source_width,(int32_t)c->source_height,1}},
        .dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},
        .dstOffsets={{0,0,0},{(int32_t)w->extent.width,(int32_t)w->extent.height,1}}};
    if(exact) {
        const VkImageCopy copy={.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},
            .dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},
            .extent={w->extent.width,w->extent.height,1}};
        vkCmdCopyImage(cmd,f->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            w->images[index],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
    } else vkCmdBlitImage(cmd,f->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        w->images[index],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,VK_FILTER_NEAREST);
    wsi_barrier(cmd,w->images[index],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        VK_ACCESS_TRANSFER_WRITE_BIT,0,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    if((r=vkEndCommandBuffer(cmd))!=VK_SUCCESS) goto broken;
    ++w->recorded;
    } else ++w->cache_hits;
    if((r=vkResetFences(w->device,1,&f->fence))!=VK_SUCCESS) goto broken;
    VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=1,.pWaitSemaphores=&f->acquire,
        .pWaitDstStageMask=&stage,.commandBufferCount=1,.pCommandBuffers=&cmd,
        .signalSemaphoreCount=1,.pSignalSemaphores=&w->ready[index]};
    VkPresentInfoKHR present={.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,.waitSemaphoreCount=1,
        .pWaitSemaphores=&w->ready[index],.swapchainCount=1,.pSwapchains=&w->swapchain,.pImageIndices=&index};
    VkQueue q=vkd3d_acquire_vk_queue(c->queue);
    if(!q) goto broken;
    start=wsi_now();
    r=vkQueueSubmit(q,1,&submit,f->fence);
    if(r==VK_SUCCESS) r=vkQueuePresentKHR(q,&present);
    vkd3d_release_vk_queue(c->queue);
    w->present_ns+=wsi_now()-start;
    if(r==VK_ERROR_OUT_OF_DATE_KHR || r==VK_ERROR_SURFACE_LOST_KHR) {
        w->stale=true;w->surface_lost=r==VK_ERROR_SURFACE_LOST_KHR;return wsi_hr(r);
    }
    if(r!=VK_SUCCESS && r!=VK_SUBOPTIMAL_KHR) goto broken;
    if(suboptimal || r==VK_SUBOPTIMAL_KHR) w->stale=true;
    uint32_t next=(c->current+1)%c->desc.count;
    /* Guest can start writing next logical buffer after Present returns.
     * Wait for its previous copy only, not for current presentation. */
    start=wsi_now();
    r=vkGetFenceStatus(w->device,w->frames[next].fence);
    if(r==VK_NOT_READY) {++w->blocked_fences;r=vkWaitForFences(w->device,1,&w->frames[next].fence,VK_TRUE,WSI_TIMEOUT);}
    if(r!=VK_SUCCESS) goto broken;
    w->wait_ns+=wsi_now()-start;
    c->current=next;++c->presents;++w->frames_done;
    w->gpu_bytes+=(uint64_t)c->source_width*c->source_height*4;
    if(exact) ++w->copy_frames;else ++w->blit_frames;
    return S_OK;
broken:
    c->broken=true;
    return CHAIN_REMOVED;
}
