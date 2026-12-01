/* SPDX-License-Identifier: MIT */
/* Vulkan transfer textures: bounded 2D RGBA/BGRA8 UNORM/sRGB, single level/layer,
 * GPU allocation and explicit layout. No implicit layout or memory
 * aliasing, no sharing across native queues or device ownership. */
static struct guest_image *transfer_image(struct transfer_state *s,VkImage image)
{
    if(s && image) for(size_t i=0;i<TRANSFER_IMAGES;i++)
        if(s->images[i].handle==image) return &s->images[i];
    return NULL;
}
static bool transfer_image_format(VkFormat format)
{
    /* All four are tightly packed 4-byte color texels. Driver handles
     * sRGB interpretation; transfer copies preserve encoded bytes. */
    return format==VK_FORMAT_R8G8B8A8_UNORM || format==VK_FORMAT_B8G8R8A8_UNORM ||
           format==VK_FORMAT_R8G8B8A8_SRGB || format==VK_FORMAT_B8G8R8A8_SRGB;
}
void NT_MS_ABI nt_vkGetPhysicalDeviceFormatProperties(VkPhysicalDevice physical,VkFormat format,VkFormatProperties *out)
{
    if(!out) return;
    *out=(VkFormatProperties){0};
    pthread_mutex_lock(&lock);
    if(physical_find(physical) && transfer_image_format(format)) {
        vkGetPhysicalDeviceFormatProperties(physical,format,out);
        /* Advertise only supported bridge operations, not the driver's
         * unrelated graphics/atomic/storage/attachment capabilities. */
        VkFormatFeatureFlags allowed=VK_FORMAT_FEATURE_TRANSFER_SRC_BIT|
            VK_FORMAT_FEATURE_TRANSFER_DST_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        out->optimalTilingFeatures&=allowed;out->linearTilingFeatures=0;out->bufferFeatures=0;
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkGetPhysicalDeviceImageFormatProperties(VkPhysicalDevice physical,VkFormat format,
    VkImageType type,VkImageTiling tiling,VkImageUsageFlags usage,VkImageCreateFlags flags,VkImageFormatProperties *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=(VkImageFormatProperties){0};
    const VkImageUsageFlags allowed=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    if(!transfer_image_format(format) || type!=VK_IMAGE_TYPE_2D || tiling!=VK_IMAGE_TILING_OPTIMAL ||
       flags || !usage || (usage&~allowed)) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    pthread_mutex_lock(&lock);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(physical_find(physical)) {
        r=vkGetPhysicalDeviceImageFormatProperties(physical,format,type,tiling,usage,flags,out);
        if(r==VK_SUCCESS) {
            if(out->maxExtent.width>4096) out->maxExtent.width=4096;
            if(out->maxExtent.height>4096) out->maxExtent.height=4096;
            out->maxExtent.depth=1;out->maxMipLevels=1;out->maxArrayLayers=1;
            out->sampleCounts&=VK_SAMPLE_COUNT_1_BIT;
            if(out->maxResourceSize>TRANSFER_LIMIT) out->maxResourceSize=TRANSFER_LIMIT;
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkCreateImage(VkDevice device,const VkImageCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkImage *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    const VkImageUsageFlags allowed=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO || info->pNext || info->flags ||
       info->imageType!=VK_IMAGE_TYPE_2D || !transfer_image_format(info->format) ||
       !info->extent.width || !info->extent.height || info->extent.width>4096 || info->extent.height>4096 ||
       info->extent.depth!=1 || info->mipLevels!=1 || info->arrayLayers!=1 ||
       info->samples!=VK_SAMPLE_COUNT_1_BIT || info->tiling!=VK_IMAGE_TILING_OPTIMAL ||
       !info->usage || (info->usage&~allowed) || info->sharingMode!=VK_SHARING_MODE_EXCLUSIVE ||
       info->queueFamilyIndexCount || info->initialLayout!=VK_IMAGE_LAYOUT_UNDEFINED)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct device_record *d=NULL;
    struct transfer_state *s=transfer_find(device,&d);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(s) {
        VkImageFormatProperties props;
        r=vkGetPhysicalDeviceImageFormatProperties(d->physical,info->format,info->imageType,info->tiling,
            info->usage,0,&props);
        if(r==VK_SUCCESS) {
            if(info->extent.width>props.maxExtent.width || info->extent.height>props.maxExtent.height ||
               !(props.sampleCounts&VK_SAMPLE_COUNT_1_BIT)) r=VK_ERROR_FORMAT_NOT_SUPPORTED;
            else {
                r=VK_ERROR_TOO_MANY_OBJECTS;
                for(size_t i=0;i<TRANSFER_IMAGES;i++) if(!s->images[i].handle) {
                    r=vkCreateImage(device,info,NULL,out);
                    if(r==VK_SUCCESS) s->images[i]=(struct guest_image){.handle=*out,.extent=info->extent,
                        .format=info->format,.usage=info->usage,.layout=VK_IMAGE_LAYOUT_UNDEFINED};
                    break;
                }
            }
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroyImage(VkDevice device,VkImage image,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    struct guest_image *im=transfer_image(s,image);
    if(im && !transfer_has_commands(s)) {
        bool viewed=false;
        for(size_t i=0;i<TRANSFER_VIEWS;i++) if(s->views[i].image==image) viewed=true;
        if(!viewed) {vkDestroyImage(device,image,NULL);*im=(struct guest_image){0};}
    }
    pthread_mutex_unlock(&lock);
}
void NT_MS_ABI nt_vkGetImageMemoryRequirements(VkDevice device,VkImage image,VkMemoryRequirements *out)
{
    if(!out) return;
    *out=(VkMemoryRequirements){0};
    pthread_mutex_lock(&lock);
    if(transfer_image(transfer_find(device,NULL),image)) vkGetImageMemoryRequirements(device,image,out);
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkBindImageMemory(VkDevice device,VkImage image,VkDeviceMemory memory,VkDeviceSize offset)
{
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    struct guest_image *im=transfer_image(s,image);
    struct guest_memory *m=transfer_memory(s,memory);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(im && m && !im->memory && !m->mapped && !transfer_has_commands(s) && !transfer_memory_bound(s,memory)) {
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device,image,&req);
        if(req.alignment && offset%req.alignment==0 && (req.memoryTypeBits&(1u<<m->type)) &&
           transfer_range(m->size,offset,req.size)) {
            r=vkBindImageMemory(device,image,memory,offset);
            if(r==VK_SUCCESS) im->memory=memory;
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkCreateImageView(VkDevice device,const VkImageViewCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkImageView *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO || info->pNext || info->flags ||
       info->viewType!=VK_IMAGE_VIEW_TYPE_2D || info->components.r || info->components.g ||
       info->components.b || info->components.a || info->subresourceRange.aspectMask!=VK_IMAGE_ASPECT_COLOR_BIT ||
       info->subresourceRange.baseMipLevel || info->subresourceRange.levelCount!=1 ||
       info->subresourceRange.baseArrayLayer || info->subresourceRange.layerCount!=1) return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    struct guest_image *im=transfer_image(s,info->image);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(im && im->memory && (im->usage&VK_IMAGE_USAGE_SAMPLED_BIT) && info->format==im->format) {
        r=VK_ERROR_TOO_MANY_OBJECTS;
        for(size_t i=0;i<TRANSFER_VIEWS;i++) if(!s->views[i].handle) {
            r=vkCreateImageView(device,info,NULL,out);
            if(r==VK_SUCCESS) s->views[i]=(struct guest_view){*out,im->handle};
            break;
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroyImageView(VkDevice device,VkImageView view,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    if(s && view && !transfer_has_commands(s)) for(size_t i=0;i<TRANSFER_VIEWS;i++) if(s->views[i].handle==view) {
        vkDestroyImageView(device,view,NULL);s->views[i]=(struct guest_view){0};break;
    }
    pthread_mutex_unlock(&lock);
}
void NT_MS_ABI nt_vkCmdCopyImageToBuffer(VkCommandBuffer command,VkImage image,VkImageLayout layout,
    VkBuffer buffer,uint32_t count,const VkBufferImageCopy *regions)
{
    pthread_mutex_lock(&lock);
    struct transfer_state *s=NULL;
    struct guest_command *c=transfer_command(command,&s);
    struct guest_image *im=transfer_image(s,image);
    struct guest_buffer *b=transfer_buffer(s,buffer);
    if(c && c->state==CMD_RECORDING) {
        if(im && im->memory && (im->usage&VK_IMAGE_USAGE_TRANSFER_SRC_BIT) &&
           b && b->memory && (b->usage&VK_BUFFER_USAGE_TRANSFER_DST_BIT) &&
           c->wsi_image==image && c->layout==layout && layout==VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL &&
           count==1 && regions && !(regions->bufferOffset&3) && !regions->bufferRowLength && !regions->bufferImageHeight &&
           regions->imageSubresource.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT && !regions->imageSubresource.mipLevel &&
           !regions->imageSubresource.baseArrayLayer && regions->imageSubresource.layerCount==1 &&
           !regions->imageOffset.x && !regions->imageOffset.y && !regions->imageOffset.z &&
           regions->imageExtent.width==im->extent.width && regions->imageExtent.height==im->extent.height &&
           regions->imageExtent.depth==1 && transfer_range(b->size,regions->bufferOffset,
               (uint64_t)im->extent.width*im->extent.height*4))
            vkCmdCopyImageToBuffer(command,image,layout,buffer,count,regions);
        else c->state=CMD_POISONED;
    }
    pthread_mutex_unlock(&lock);
}

/* Upload a tightly packed full image from a bound transfer-source buffer.
 * Shares the existing explicit image layout and queue ownership contract. */
void NT_MS_ABI nt_vkCmdCopyBufferToImage(VkCommandBuffer command,VkBuffer buffer,VkImage image,
    VkImageLayout layout,uint32_t count,const VkBufferImageCopy *regions)
{
    pthread_mutex_lock(&lock);
    struct transfer_state *s=NULL;
    struct guest_command *c=transfer_command(command,&s);
    struct guest_image *im=transfer_image(s,image);
    struct guest_buffer *b=transfer_buffer(s,buffer);
    if(c && c->state==CMD_RECORDING) {
        if(im && im->memory && (im->usage&VK_IMAGE_USAGE_TRANSFER_DST_BIT) &&
           b && b->memory && (b->usage&VK_BUFFER_USAGE_TRANSFER_SRC_BIT) &&
           c->wsi_image==image && c->layout==layout && layout==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
           count==1 && regions && !(regions->bufferOffset&3) && !regions->bufferRowLength && !regions->bufferImageHeight &&
           regions->imageSubresource.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT && !regions->imageSubresource.mipLevel &&
           !regions->imageSubresource.baseArrayLayer && regions->imageSubresource.layerCount==1 &&
           !regions->imageOffset.x && !regions->imageOffset.y && !regions->imageOffset.z &&
           regions->imageExtent.width==im->extent.width && regions->imageExtent.height==im->extent.height &&
           regions->imageExtent.depth==1 && transfer_range(b->size,regions->bufferOffset,
               (uint64_t)im->extent.width*im->extent.height*4))
            vkCmdCopyBufferToImage(command,buffer,image,layout,count,regions);
        else c->state=CMD_POISONED;
    }
    pthread_mutex_unlock(&lock);
}
