/* SPDX-License-Identifier: MIT */
/* Experimental Vulkan Win64 swapchain subset. Native WSI owns the images;
 * no CPU pixel copies. A host fence makes acquire/Present synchronous at
 * the WSI boundary; general queue submits remain asynchronous. Explicit
 * opt-in until full image/pipeline and synchronization contracts exist. */
enum { GUEST_SWAP_MAX=4,GUEST_SWAP_IMAGES=8 };
struct guest_swap_image {
    VkImage handle;
    VkImageLayout layout;
    bool acquired;
};
struct guest_swap {
    VkSwapchainKHR handle;
    VkDevice device;
    VkSurfaceKHR surface;
    VkQueue queue;
    uint32_t family,count;
    struct guest_swap_image images[GUEST_SWAP_IMAGES];
    bool stale,retired;
};
static struct guest_swap guest_swaps[GUEST_SWAP_MAX];
static bool guest_swap_enabled(void)
{
    const char *opt=getenv("NT_VULKAN_EXPERIMENTAL_SWAPCHAIN");
    return opt && !strcmp(opt,"1");
}
static bool guest_swap_supported(VkPhysicalDevice physical)
{
    if(!guest_swap_enabled()) return false;
    struct instance_record *p=physical_find(physical);
    if(!p || !p->win32) return false;
    uint32_t count=0;
    VkExtensionProperties props[256];
    if(vkEnumerateDeviceExtensionProperties(physical,NULL,&count,NULL)!=VK_SUCCESS ||
       !count || count>256 ||
       vkEnumerateDeviceExtensionProperties(physical,NULL,&count,props)!=VK_SUCCESS) return false;
    for(uint32_t i=0;i<count;i++) if(!strcmp(props[i].extensionName,VK_KHR_SWAPCHAIN_EXTENSION_NAME)) return true;
    return false;
}
static struct guest_swap *guest_swap_find(VkDevice device,VkSwapchainKHR swap)
{
    if(swap) for(size_t i=0;i<GUEST_SWAP_MAX;i++)
        if(guest_swaps[i].handle==swap && guest_swaps[i].device==device) return &guest_swaps[i];
    return NULL;
}
static bool guest_surface_has_swap(VkSurfaceKHR surface)
{
    for(size_t i=0;i<GUEST_SWAP_MAX;i++) if(guest_swaps[i].handle && guest_swaps[i].surface==surface) return true;
    return false;
}
static bool guest_surface_has_active_swap(VkSurfaceKHR surface)
{
    for(size_t i=0;i<GUEST_SWAP_MAX;i++) if(guest_swaps[i].handle &&
        !guest_swaps[i].retired && guest_swaps[i].surface==surface) return true;
    return false;
}
static bool guest_device_has_swap(VkDevice device)
{
    for(size_t i=0;i<GUEST_SWAP_MAX;i++) if(guest_swaps[i].handle && guest_swaps[i].device==device) return true;
    return false;
}
static struct guest_swap_image *guest_swap_image_find(VkDevice device,VkImage image,struct guest_swap **owner)
{
    if(image) for(size_t i=0;i<GUEST_SWAP_MAX;i++) {
        struct guest_swap *s=&guest_swaps[i];
        if(!s->handle || s->device!=device) continue;
        for(uint32_t j=0;j<s->count;j++) if(s->images[j].handle==image) {
            if(owner) *owner=s;
            return &s->images[j];
        }
    }
    return NULL;
}
static bool guest_swap_command_ref(struct transfer_state *t,struct guest_swap *s)
{
    for(size_t i=0;i<TRANSFER_COMMANDS;i++) if(t->commands[i].handle && t->commands[i].wsi_image)
        for(uint32_t j=0;j<s->count;j++)
            if(t->commands[i].wsi_image==s->images[j].handle) return true;
    return false;
}
static bool guest_wsi_submit_validate(struct device_record *d,VkQueue queue,struct guest_command *c)
{
    if(!c->wsi_image) return true;
    struct guest_swap *s=NULL;
    struct guest_swap_image *im=guest_swap_image_find(d->handle,c->wsi_image,&s);
    if(!im) {
        struct guest_image *regular=transfer_image(&transfer[d-devices],c->wsi_image);
        return regular && regular->memory && (!regular->queue || regular->queue==queue) &&
            (c->first_layout==VK_IMAGE_LAYOUT_UNDEFINED || c->first_layout==regular->layout);
    }
    return im->acquired && !s->stale && s->queue==queue &&
        (c->first_layout==VK_IMAGE_LAYOUT_UNDEFINED || c->first_layout==im->layout);
}
static void guest_wsi_submit_apply(struct device_record *d,VkQueue queue,struct guest_command *c)
{
    if(c->wsi_image) {
        struct guest_swap_image *im=guest_swap_image_find(d->handle,c->wsi_image,NULL);
        if(im) im->layout=c->layout;
        else {
            struct guest_image *regular=transfer_image(&transfer[d-devices],c->wsi_image);
            if(regular) {regular->layout=c->layout;regular->queue=queue;}
        }
    }
}
VkResult NT_MS_ABI nt_vkCreateSwapchainKHR(VkDevice device,const VkSwapchainCreateInfoKHR *info,
    const VkAllocationCallbacks *allocator,VkSwapchainKHR *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR ||
       info->pNext || info->flags || !info->minImageCount ||
       info->minImageCount>GUEST_SWAP_IMAGES || !info->imageExtent.width || !info->imageExtent.height ||
       info->imageExtent.width>4096 || info->imageExtent.height>4096 || info->imageArrayLayers!=1 ||
       info->imageUsage!=VK_IMAGE_USAGE_TRANSFER_DST_BIT || info->imageSharingMode!=VK_SHARING_MODE_EXCLUSIVE ||
       info->queueFamilyIndexCount || info->imageColorSpace!=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR ||
       (info->imageFormat!=VK_FORMAT_R8G8B8A8_UNORM && info->imageFormat!=VK_FORMAT_B8G8R8A8_UNORM) ||
       info->presentMode!=VK_PRESENT_MODE_FIFO_KHR)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct device_record *d=NULL;
    struct transfer_state *t=transfer_find(device,&d);
    VkResult r=VK_ERROR_EXTENSION_NOT_PRESENT;
    if(!t || !d->swapchain) goto done;
    struct guest_surface *surface=guest_surface_find(info->surface,d->parent);
    if(!surface) {r=VK_ERROR_SURFACE_LOST_KHR;goto done;}
    struct guest_swap *old=NULL;
    if(info->oldSwapchain) {
        old=guest_swap_find(device,info->oldSwapchain);
        if(!old || old->retired || old->surface!=info->surface || guest_swap_command_ref(t,old)) {
            r=VK_ERROR_INITIALIZATION_FAILED;goto done;
        }
        for(uint32_t i=0;i<old->count;i++) if(old->images[i].acquired && !old->stale) {
            r=VK_ERROR_INITIALIZATION_FAILED;goto done;
        }
    } else if(guest_surface_has_active_swap(info->surface)) {
        r=VK_ERROR_NATIVE_WINDOW_IN_USE_KHR;goto done;
    }
    struct guest_swap *slot=NULL;
    for(size_t i=0;i<GUEST_SWAP_MAX;i++) if(!guest_swaps[i].handle) {slot=&guest_swaps[i];break;}
    if(!slot) {r=VK_ERROR_TOO_MANY_OBJECTS;goto done;}
    /* A single admitted presentation queue, no ownership transfers. */
    struct queue_record *q=NULL;
    for(uint32_t i=0;i<d->count;i++) {
        VkBool32 supported=VK_FALSE;
        r=vkGetPhysicalDeviceSurfaceSupportKHR(d->physical,d->queues[i].family,info->surface,&supported);
        if(r==VK_SUCCESS && supported) {q=&d->queues[i];break;}
    }
    if(!q) {r=VK_ERROR_FEATURE_NOT_PRESENT;goto done;}
    VkSurfaceCapabilitiesKHR caps;
    r=vkGetPhysicalDeviceSurfaceCapabilitiesKHR(d->physical,info->surface,&caps);
    if(r!=VK_SUCCESS) goto done;
    if(!(caps.supportedUsageFlags&info->imageUsage) || info->minImageCount<caps.minImageCount ||
       (caps.maxImageCount && info->minImageCount>caps.maxImageCount) ||
       info->imageExtent.width<caps.minImageExtent.width || info->imageExtent.width>caps.maxImageExtent.width ||
       info->imageExtent.height<caps.minImageExtent.height || info->imageExtent.height>caps.maxImageExtent.height ||
       (caps.currentExtent.width!=UINT32_MAX && (info->imageExtent.width!=caps.currentExtent.width ||
                                                info->imageExtent.height!=caps.currentExtent.height)) ||
       !info->preTransform || (info->preTransform&(info->preTransform-1)) ||
       !(caps.supportedTransforms&info->preTransform) ||
       !info->compositeAlpha || (info->compositeAlpha&(info->compositeAlpha-1)) ||
       !(caps.supportedCompositeAlpha&info->compositeAlpha)) {r=VK_ERROR_INITIALIZATION_FAILED;goto done;}
    uint32_t n=0;
    VkSurfaceFormatKHR formats[128];
    r=vkGetPhysicalDeviceSurfaceFormatsKHR(d->physical,info->surface,&n,NULL);
    if(r!=VK_SUCCESS || !n || n>128) {r=VK_ERROR_FORMAT_NOT_SUPPORTED;goto done;}
    r=vkGetPhysicalDeviceSurfaceFormatsKHR(d->physical,info->surface,&n,formats);
    if(r!=VK_SUCCESS) goto done;
    bool format=false;
    for(uint32_t i=0;i<n;i++)
        if((formats[i].format==info->imageFormat || formats[i].format==VK_FORMAT_UNDEFINED) &&
           formats[i].colorSpace==info->imageColorSpace) format=true;
    if(!format) {r=VK_ERROR_FORMAT_NOT_SUPPORTED;goto done;}
    VkFormatProperties props;
    vkGetPhysicalDeviceFormatProperties(d->physical,info->imageFormat,&props);
    if(!(props.optimalTilingFeatures&VK_FORMAT_FEATURE_TRANSFER_DST_BIT)) {r=VK_ERROR_FORMAT_NOT_SUPPORTED;goto done;}
    VkSwapchainKHR native=VK_NULL_HANDLE;
    if(old) {
        if(old->queue!=q->handle) {r=VK_ERROR_INITIALIZATION_FAILED;goto done;}
        r=vkQueueWaitIdle(old->queue);
        if(r!=VK_SUCCESS || !transfer_reap(d)) {d->broken=true;r=VK_ERROR_DEVICE_LOST;goto done;}
        /* Vulkan retires oldSwapchain as soon as creation is attempted,
         * including failure; never let a retired chain acquire again. */
        old->retired=old->stale=true;
    }
    r=vkCreateSwapchainKHR(device,info,NULL,&native);
    if(r!=VK_SUCCESS) goto done;
    VkImage images[GUEST_SWAP_IMAGES];n=0;
    r=vkGetSwapchainImagesKHR(device,native,&n,NULL);
    if(r!=VK_SUCCESS || !n || n>GUEST_SWAP_IMAGES ||
       (uint64_t)n*info->imageExtent.width*info->imageExtent.height*4>TRANSFER_LIMIT) {
        vkDestroySwapchainKHR(device,native,NULL);r=VK_ERROR_TOO_MANY_OBJECTS;goto done;
    }
    r=vkGetSwapchainImagesKHR(device,native,&n,images);
    if(r!=VK_SUCCESS) {vkDestroySwapchainKHR(device,native,NULL);goto done;}
    *slot=(struct guest_swap){.handle=native,.device=device,.surface=info->surface,
        .queue=q->handle,.family=q->family,.count=n};
    for(uint32_t i=0;i<n;i++) slot->images[i].handle=images[i];
    *out=native;
done:
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroySwapchainKHR(VkDevice device,VkSwapchainKHR swap,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct device_record *d=NULL;
    struct transfer_state *t=transfer_find(device,&d);
    struct guest_swap *s=guest_swap_find(device,swap);
    if(t && s && !guest_swap_command_ref(t,s)) {
        bool acquired=false;
        for(uint32_t i=0;i<s->count;i++) if(s->images[i].acquired) acquired=true;
        if(!acquired || s->stale) {
            VkResult r=vkQueueWaitIdle(s->queue);
            if(r==VK_SUCCESS && transfer_reap(d)) {
                vkDestroySwapchainKHR(device,swap,NULL);*s=(struct guest_swap){0};
            } else d->broken=true;
        }
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkGetSwapchainImagesKHR(VkDevice device,VkSwapchainKHR swap,uint32_t *count,VkImage *out)
{
    if(!count) return VK_ERROR_INITIALIZATION_FAILED;
    pthread_mutex_lock(&lock);
    struct guest_swap *s=guest_swap_find(device,swap);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(transfer_find(device,NULL) && s) {
        uint32_t n=out && *count<s->count?*count:s->count;
        if(out) for(uint32_t i=0;i<n;i++) out[i]=s->images[i].handle;
        *count=n;r=n<s->count?VK_INCOMPLETE:VK_SUCCESS;
    } else *count=0;
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkAcquireNextImageKHR(VkDevice device,VkSwapchainKHR swap,uint64_t timeout,
    VkSemaphore semaphore,VkFence fence,uint32_t *index)
{
    if(!index || (!semaphore && !fence)) return VK_ERROR_INITIALIZATION_FAILED;
    *index=UINT32_MAX;
    pthread_mutex_lock(&lock);
    struct device_record *d=NULL;
    struct transfer_state *t=transfer_find(device,&d);
    struct guest_swap *s=guest_swap_find(device,swap);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(!t || !s) goto done;
    if(s->stale) {r=VK_ERROR_OUT_OF_DATE_KHR;goto done;}
    int sem=transfer_semaphore_index(t,semaphore);
    if(semaphore && (sem<0 || t->semaphores[sem].state!=SEM_IDLE ||
       (transfer_semaphore_refs(t,false)&(1u<<sem)))) goto done;
    if(fence && (!transfer_fence(t,fence) || transfer_pending_fence(t,fence) ||
                 vkGetFenceStatus(device,fence)!=VK_NOT_READY)) goto done;
    bool temporary=!fence;
    if(temporary) {
        VkFenceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        r=vkCreateFence(device,&ci,NULL,&fence);
        if(r!=VK_SUCCESS) goto done;
    }
    uint32_t n=UINT32_MAX;
    r=vkAcquireNextImageKHR(device,swap,timeout>TRANSFER_WAIT?TRANSFER_WAIT:timeout,semaphore,fence,&n);
    if(r==VK_SUCCESS || r==VK_SUBOPTIMAL_KHR) {
        if(n>=s->count || s->images[n].acquired ||
           vkWaitForFences(device,1,&fence,VK_TRUE,TRANSFER_WAIT)!=VK_SUCCESS) {
            /* Unproven WSI ownership. Quarantine device including fence. */
            d->broken=true;r=VK_ERROR_DEVICE_LOST;goto done;
        }
        s->images[n].acquired=true;*index=n;
        if(semaphore) t->semaphores[sem].state=SEM_SIGNAL_SUBMITTED;
    } else if(r==VK_ERROR_OUT_OF_DATE_KHR || r==VK_ERROR_SURFACE_LOST_KHR) s->stale=true;
    else if(r==VK_ERROR_DEVICE_LOST) {d->broken=true;goto done;}
    if(temporary) vkDestroyFence(device,fence,NULL);
done:
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkCmdPipelineBarrier(VkCommandBuffer command,VkPipelineStageFlags src,VkPipelineStageFlags dst,
    VkDependencyFlags flags,uint32_t memory_count,const VkMemoryBarrier *memory,uint32_t buffer_count,
    const VkBufferMemoryBarrier *buffers,uint32_t image_count,const VkImageMemoryBarrier *images)
{
    (void)memory;(void)buffers;
    pthread_mutex_lock(&lock);
    struct transfer_state *t=NULL;
    struct guest_command *c=transfer_command(command,&t);
    if(!c || c->state!=CMD_RECORDING) goto done;
    const VkPipelineStageFlags stages=VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT|VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT|
        VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    const VkAccessFlags accesses=VK_ACCESS_TRANSFER_WRITE_BIT|VK_ACCESS_TRANSFER_READ_BIT|
        VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    if(flags || memory_count || buffer_count || image_count!=1 || !images ||
       !src || !dst || ((src|dst)&~stages)) goto poison;
    const VkImageMemoryBarrier *bar=images;
    struct guest_swap *s=NULL;
    struct guest_swap_image *im=guest_swap_image_find(devices[t-transfer].handle,bar->image,&s);
    const VkImageSubresourceRange *range=&bar->subresourceRange;
    struct guest_image *regular=transfer_image(t,bar->image);
    if((!im && (!regular || !regular->memory)) ||
       (im && (!im->acquired || s->stale || s->family!=c->family)) ||
       bar->sType!=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER || bar->pNext ||
       bar->srcQueueFamilyIndex!=VK_QUEUE_FAMILY_IGNORED || bar->dstQueueFamilyIndex!=VK_QUEUE_FAMILY_IGNORED ||
       ((bar->srcAccessMask|bar->dstAccessMask)&~accesses) ||
       (bar->srcAccessMask && !(src&(VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_ALL_COMMANDS_BIT))) ||
       (bar->dstAccessMask && !(dst&(VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_ALL_COMMANDS_BIT))) ||
       range->aspectMask!=VK_IMAGE_ASPECT_COLOR_BIT || range->baseMipLevel || range->levelCount!=1 ||
       range->baseArrayLayer || range->layerCount!=1 ||
       (bar->newLayout!=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
        (!im || bar->newLayout!=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) &&
        (!regular || bar->newLayout!=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL)) ||
       (regular && bar->newLayout==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && !(regular->usage&VK_IMAGE_USAGE_TRANSFER_DST_BIT)) ||
       (regular && bar->newLayout==VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL && !(regular->usage&VK_IMAGE_USAGE_TRANSFER_SRC_BIT)))
        goto poison;
    if(c->wsi_image) {
        if(c->wsi_image!=bar->image || c->layout!=bar->oldLayout) goto poison;
    } else {
        if(bar->oldLayout!=VK_IMAGE_LAYOUT_UNDEFINED && bar->oldLayout!=(im?im->layout:regular->layout)) goto poison;
        c->wsi_image=bar->image;c->first_layout=bar->oldLayout;
    }
    c->layout=bar->newLayout;
    vkCmdPipelineBarrier(command,src,dst,flags,0,NULL,0,NULL,1,bar);
    goto done;
poison:
    c->state=CMD_POISONED;
done:
    pthread_mutex_unlock(&lock);
}
void NT_MS_ABI nt_vkCmdClearColorImage(VkCommandBuffer command,VkImage image,VkImageLayout layout,
    const VkClearColorValue *color,uint32_t count,const VkImageSubresourceRange *ranges)
{
    pthread_mutex_lock(&lock);
    struct guest_command *c=transfer_command(command,NULL);
    if(c && c->state==CMD_RECORDING) {
        if(c->wsi_image==image && image && c->layout==layout && layout==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
           color && count==1 && ranges && ranges->aspectMask==VK_IMAGE_ASPECT_COLOR_BIT &&
           !ranges->baseMipLevel && ranges->levelCount==1 && !ranges->baseArrayLayer && ranges->layerCount==1)
            vkCmdClearColorImage(command,image,layout,color,count,ranges);
        else c->state=CMD_POISONED;
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkQueuePresentKHR(VkQueue queue,const VkPresentInfoKHR *info)
{
    if(!info || info->sType!=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR || info->pNext ||
       info->swapchainCount!=1 || !info->pSwapchains || !info->pImageIndices ||
       info->waitSemaphoreCount>TRANSFER_SEMAPHORES || (info->waitSemaphoreCount && !info->pWaitSemaphores))
        return VK_ERROR_FEATURE_NOT_PRESENT;
    if(info->pResults) *info->pResults=VK_ERROR_INITIALIZATION_FAILED;
    pthread_mutex_lock(&lock);
    struct guest_swap *s=NULL;
    for(size_t i=0;i<GUEST_SWAP_MAX;i++) if(guest_swaps[i].handle==info->pSwapchains[0] &&
        guest_swaps[i].queue==queue && queue) {s=&guest_swaps[i];break;}
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(!s) goto done;
    struct device_record *d=NULL;
    struct transfer_state *t=transfer_find(s->device,&d);
    uint32_t n=info->pImageIndices[0];
    if(!t || n>=s->count || !s->images[n].acquired || s->images[n].layout!=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) goto done;
    if(s->stale) {r=VK_ERROR_OUT_OF_DATE_KHR;goto done;}
    uint32_t mask=0;VkPipelineStageFlags stages[TRANSFER_SEMAPHORES];
    for(uint32_t i=0;i<info->waitSemaphoreCount;i++) {
        int sem=transfer_semaphore_index(t,info->pWaitSemaphores[i]);
        if(sem<0 || t->semaphores[sem].state!=SEM_SIGNAL_SUBMITTED || (mask&(1u<<sem))) goto done;
        mask|=1u<<sem;stages[i]=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    }
    /* Retire all rendering and the guest's semaphore waits with one
     * fence. The WSI engine does not retain guest semaphore references. */
    VkFence fence=VK_NULL_HANDLE;
    VkFenceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    r=vkCreateFence(s->device,&ci,NULL,&fence);
    if(r!=VK_SUCCESS) goto done;
    const VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount=info->waitSemaphoreCount,.pWaitSemaphores=info->pWaitSemaphores,.pWaitDstStageMask=stages};
    r=vkQueueSubmit(queue,1,&submit,fence);
    if(r==VK_SUCCESS) {
        r=vkWaitForFences(s->device,1,&fence,VK_TRUE,TRANSFER_WAIT);
        if(r!=VK_SUCCESS) {d->broken=true;r=VK_ERROR_DEVICE_LOST;goto done;}
    }
    if(r==VK_ERROR_DEVICE_LOST) {d->broken=true;goto done;}
    vkDestroyFence(s->device,fence,NULL);
    if(r!=VK_SUCCESS) goto done;
    if(!transfer_reap(d)) {r=VK_ERROR_DEVICE_LOST;goto done;}
    for(size_t i=0;i<TRANSFER_SEMAPHORES;i++) if(mask&(1u<<i)) t->semaphores[i].state=SEM_IDLE;
    VkPresentInfoKHR native=*info;native.waitSemaphoreCount=0;native.pWaitSemaphores=NULL;native.pResults=NULL;
    r=vkQueuePresentKHR(queue,&native);
    if(r==VK_SUCCESS || r==VK_SUBOPTIMAL_KHR) s->images[n].acquired=false;
    else if(r==VK_ERROR_OUT_OF_DATE_KHR || r==VK_ERROR_SURFACE_LOST_KHR) s->stale=true;
    else d->broken=true;
done:
    if(info->pResults) *info->pResults=r;
    pthread_mutex_unlock(&lock);return r;
}
