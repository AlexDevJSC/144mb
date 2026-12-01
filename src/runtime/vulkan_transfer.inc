/* SPDX-License-Identifier: MIT */
/* Vulkan 1.0 transfer subset, Win64 guest -> native ELF Vulkan. Included
 * in vulkan_guest.c under its single ownership mutex. No allocator
 * callbacks or arbitrary handles. Bounded asynchronous queue submission,
 * conservative binary-semaphore dependency graph and fence-owned lifetime. */
enum { TRANSFER_BUFFERS=32,TRANSFER_MEMORY=32,TRANSFER_POOLS=4,TRANSFER_COMMANDS=16,TRANSFER_FENCES=16,
       TRANSFER_REGIONS=32,TRANSFER_PENDING=16,TRANSFER_SEMAPHORES=16,TRANSFER_IMAGES=16,TRANSFER_VIEWS=32 };
#define TRANSFER_LIMIT (UINT64_C(256)*1024*1024)
#define TRANSFER_WAIT UINT64_C(10000000000)
struct guest_buffer {VkBuffer handle; VkDeviceSize size; VkBufferUsageFlags usage; VkDeviceMemory memory;};
struct guest_memory {VkDeviceMemory handle; VkDeviceSize size; uint32_t type; bool mapped;};
struct guest_pool {VkCommandPool handle; uint32_t family; VkCommandPoolCreateFlags flags;};
enum guest_cmd_state {CMD_FREE,CMD_INITIAL,CMD_RECORDING,CMD_EXECUTABLE,CMD_PENDING,CMD_POISONED};
struct guest_command {VkCommandBuffer handle; VkCommandPool pool; uint32_t family; enum guest_cmd_state state; VkCommandBufferUsageFlags usage;VkImage wsi_image;VkImageLayout first_layout,layout;VkPipeline compute_pipeline;VkDescriptorSet compute_set;VkPipelineLayout compute_layout;};
static void guest_compute_cleanup(struct device_record *d);
static bool guest_compute_buffer_ref(struct device_record *d,VkBuffer buffer);
static bool guest_wsi_submit_validate(struct device_record *d,VkQueue queue,struct guest_command *c);
static void guest_wsi_submit_apply(struct device_record *d,VkQueue queue,struct guest_command *c);
enum semaphore_state {SEM_IDLE,SEM_SIGNAL_SUBMITTED,SEM_WAIT_SUBMITTED};
struct guest_semaphore {VkSemaphore handle; enum semaphore_state state;};
struct guest_submission {VkFence fence; bool temporary; uint32_t commands,waits,signals;};
struct guest_image {
    VkImage handle;VkExtent3D extent;VkFormat format;VkImageUsageFlags usage;
    VkDeviceMemory memory;VkImageLayout layout;VkQueue queue;
};
struct guest_view {VkImageView handle;VkImage image;};
struct transfer_state {
    struct guest_buffer buffers[TRANSFER_BUFFERS];
    struct guest_image images[TRANSFER_IMAGES];
    struct guest_view views[TRANSFER_VIEWS];
    struct guest_memory memory[TRANSFER_MEMORY];
    struct guest_pool pools[TRANSFER_POOLS];
    struct guest_command commands[TRANSFER_COMMANDS];
    VkFence fences[TRANSFER_FENCES];
    struct guest_semaphore semaphores[TRANSFER_SEMAPHORES];
    struct guest_submission pending[TRANSFER_PENDING];
    uint32_t waiters;
    VkDeviceSize bytes;
};
static struct transfer_state transfer[DEVICE_MAX];
_Static_assert(TRANSFER_COMMANDS<=32 && TRANSFER_SEMAPHORES<=32,"pending mask width");
static bool transfer_reap(struct device_record *d)
{
    struct transfer_state *s=&transfer[d-devices];
    if(d->broken) return false;
    for(size_t i=0;i<TRANSFER_PENDING;i++) {
        struct guest_submission *p=&s->pending[i];
        if(!p->fence) continue;
        VkResult result=vkGetFenceStatus(d->handle,p->fence);
        if(result==VK_NOT_READY) continue;
        if(result!=VK_SUCCESS) {d->broken=true;return false;}
        for(size_t j=0;j<TRANSFER_COMMANDS;j++) if(p->commands&(1u<<j))
            s->commands[j].state=(s->commands[j].usage&VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT)?
                CMD_POISONED:CMD_EXECUTABLE;
        /* A wait can retire before the CPU observes its signal submission.
         * Do not permit a new signal while any old batch references it. */
        for(size_t j=0;j<TRANSFER_SEMAPHORES;j++) if(p->waits&(1u<<j))
            s->semaphores[j].state=SEM_IDLE;
        if(p->temporary) vkDestroyFence(d->handle,p->fence,NULL);
        *p=(struct guest_submission){0};
    }
    return true;
}
static bool transfer_pending_fence(struct transfer_state *s,VkFence f)
{
    for(size_t i=0;i<TRANSFER_PENDING;i++) if(s->pending[i].fence==f && f) return true;
    return false;
}
static bool transfer_pending_any(struct transfer_state *s)
{
    for(size_t i=0;i<TRANSFER_PENDING;i++) if(s->pending[i].fence) return true;
    return false;
}
static uint32_t transfer_semaphore_refs(struct transfer_state *s,bool waits_only)
{
    uint32_t mask=0;
    for(size_t i=0;i<TRANSFER_PENDING;i++) if(s->pending[i].fence)
        mask|=s->pending[i].waits|(waits_only?0:s->pending[i].signals);
    return mask;
}
static int transfer_semaphore_index(struct transfer_state *s,VkSemaphore h)
{
    if(s && h) for(size_t i=0;i<TRANSFER_SEMAPHORES;i++) if(s->semaphores[i].handle==h) return (int)i;
    return -1;
}
static struct transfer_state *transfer_find(VkDevice device,struct device_record **record)
{
    struct device_record *d=device_find(device);
    if(!d || !transfer_reap(d)) return NULL;
    if(record) *record=d;
    return &transfer[d-devices];
}
static struct guest_buffer *transfer_buffer(struct transfer_state *s,VkBuffer h) {
    if(s && h) for(size_t i=0;i<TRANSFER_BUFFERS;i++) if(s->buffers[i].handle==h) return &s->buffers[i];
    return NULL;
}
static struct guest_memory *transfer_memory(struct transfer_state *s,VkDeviceMemory h) {
    if(s && h) for(size_t i=0;i<TRANSFER_MEMORY;i++) if(s->memory[i].handle==h) return &s->memory[i];
    return NULL;
}
static struct guest_pool *transfer_pool(struct transfer_state *s,VkCommandPool h) {
    if(s && h) for(size_t i=0;i<TRANSFER_POOLS;i++) if(s->pools[i].handle==h) return &s->pools[i];
    return NULL;
}
static struct guest_command *transfer_command(VkCommandBuffer h,struct transfer_state **state) {
    if(h) for(size_t i=0;i<DEVICE_MAX;i++) if(devices[i].handle && transfer_reap(&devices[i]))
        for(size_t j=0;j<TRANSFER_COMMANDS;j++) if(transfer[i].commands[j].handle==h) {
            if(state) *state=&transfer[i];
            return &transfer[i].commands[j];
        }
    return NULL;
}
static bool transfer_fence(struct transfer_state *s,VkFence h) {
    if(s && h) for(size_t i=0;i<TRANSFER_FENCES;i++) if(s->fences[i]==h) return true;
    return false;
}
static bool transfer_has_commands(struct transfer_state *s) {
    for(size_t i=0;i<TRANSFER_COMMANDS;i++)
        if(s->commands[i].handle && s->commands[i].state!=CMD_INITIAL) return true;
    return false;
}
static bool transfer_range(VkDeviceSize limit,VkDeviceSize offset,VkDeviceSize size) {
    return offset<=limit && size<=limit-offset && size;
}
static bool transfer_memory_bound(struct transfer_state *s,VkDeviceMemory memory)
{
    for(size_t i=0;i<TRANSFER_BUFFERS;i++) if(s->buffers[i].memory==memory) return true;
    for(size_t i=0;i<TRANSFER_IMAGES;i++) if(s->images[i].memory==memory) return true;
    return false;
}
static void transfer_cleanup(struct device_record *d)
{
    struct transfer_state *s=&transfer[d-devices];
    for(size_t i=0;i<TRANSFER_POOLS;i++) if(s->pools[i].handle) vkDestroyCommandPool(d->handle,s->pools[i].handle,NULL);
    guest_compute_cleanup(d);
    for(size_t i=0;i<TRANSFER_BUFFERS;i++) if(s->buffers[i].handle) vkDestroyBuffer(d->handle,s->buffers[i].handle,NULL);
    for(size_t i=0;i<TRANSFER_VIEWS;i++) if(s->views[i].handle) vkDestroyImageView(d->handle,s->views[i].handle,NULL);
    for(size_t i=0;i<TRANSFER_IMAGES;i++) if(s->images[i].handle) vkDestroyImage(d->handle,s->images[i].handle,NULL);
    for(size_t i=0;i<TRANSFER_MEMORY;i++) if(s->memory[i].handle) {
        if(s->memory[i].mapped) vkUnmapMemory(d->handle,s->memory[i].handle);
        vkFreeMemory(d->handle,s->memory[i].handle,NULL);
    }
    for(size_t i=0;i<TRANSFER_PENDING;i++) if(s->pending[i].fence && s->pending[i].temporary)
        vkDestroyFence(d->handle,s->pending[i].fence,NULL);
    for(size_t i=0;i<TRANSFER_SEMAPHORES;i++) if(s->semaphores[i].handle)
        vkDestroySemaphore(d->handle,s->semaphores[i].handle,NULL);
    for(size_t i=0;i<TRANSFER_FENCES;i++) if(s->fences[i]) vkDestroyFence(d->handle,s->fences[i],NULL);
    memset(s,0,sizeof(*s));
}
VkResult NT_MS_ABI nt_vkCreateBuffer(VkDevice device,const VkBufferCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkBuffer *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO || info->pNext ||
       info->flags || !info->size || info->size>TRANSFER_LIMIT || !info->usage ||
       (info->usage&~(VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) ||
       info->sharingMode!=VK_SHARING_MODE_EXCLUSIVE || info->queueFamilyIndexCount)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    VkResult r=s?VK_ERROR_TOO_MANY_OBJECTS:VK_ERROR_INITIALIZATION_FAILED;
    if(s) for(size_t i=0;i<TRANSFER_BUFFERS;i++) if(!s->buffers[i].handle) {
        r=vkCreateBuffer(device,info,NULL,out);
        if(r==VK_SUCCESS) s->buffers[i]=(struct guest_buffer){*out,info->size,info->usage,VK_NULL_HANDLE};
        break;
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroyBuffer(VkDevice device,VkBuffer buffer,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    struct guest_buffer *b=transfer_buffer(s,buffer);
    if(b && !transfer_has_commands(s) && !guest_compute_buffer_ref(&devices[s-transfer],buffer)) {vkDestroyBuffer(device,buffer,NULL);*b=(struct guest_buffer){0};}
    pthread_mutex_unlock(&lock);
}
void NT_MS_ABI nt_vkGetBufferMemoryRequirements(VkDevice device,VkBuffer buffer,VkMemoryRequirements *out)
{
    if(!out) return;
    *out=(VkMemoryRequirements){0};
    pthread_mutex_lock(&lock);
    if(transfer_buffer(transfer_find(device,NULL),buffer)) vkGetBufferMemoryRequirements(device,buffer,out);
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkAllocateMemory(VkDevice device,const VkMemoryAllocateInfo *info,
    const VkAllocationCallbacks *allocator,VkDeviceMemory *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO || info->pNext ||
       !info->allocationSize || info->allocationSize>TRANSFER_LIMIT) return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct device_record *d=NULL;
    struct transfer_state *s=transfer_find(device,&d);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(s) {
        VkPhysicalDeviceMemoryProperties props;
        vkGetPhysicalDeviceMemoryProperties(d->physical,&props);
        if(info->memoryTypeIndex<props.memoryTypeCount && info->allocationSize<=TRANSFER_LIMIT-s->bytes) {
            r=VK_ERROR_TOO_MANY_OBJECTS;
            for(size_t i=0;i<TRANSFER_MEMORY;i++) if(!s->memory[i].handle) {
                r=vkAllocateMemory(device,info,NULL,out);
                if(r==VK_SUCCESS) {
                    s->memory[i]=(struct guest_memory){*out,info->allocationSize,info->memoryTypeIndex,false};
                    s->bytes+=info->allocationSize;
                }
                break;
            }
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkFreeMemory(VkDevice device,VkDeviceMemory memory,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    struct guest_memory *m=transfer_memory(s,memory);
    if(m && !m->mapped) {
        bool bound=transfer_memory_bound(s,memory);
        if(!bound) {vkFreeMemory(device,memory,NULL);s->bytes-=m->size;*m=(struct guest_memory){0};}
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkBindBufferMemory(VkDevice device,VkBuffer buffer,VkDeviceMemory memory,VkDeviceSize offset)
{
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    struct guest_buffer *b=transfer_buffer(s,buffer);
    struct guest_memory *m=transfer_memory(s,memory);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(b && m && !b->memory && !transfer_has_commands(s)) {
        bool bound=transfer_memory_bound(s,memory);
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device,buffer,&req);
        if(!bound && req.alignment && offset%req.alignment==0 && (req.memoryTypeBits&(1u<<m->type)) &&
           transfer_range(m->size,offset,req.size)) {
            r=vkBindBufferMemory(device,buffer,memory,offset);
            if(r==VK_SUCCESS) b->memory=memory;
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkMapMemory(VkDevice device,VkDeviceMemory memory,VkDeviceSize offset,VkDeviceSize size,
    VkMemoryMapFlags flags,void **out)
{
    if(!out) return VK_ERROR_MEMORY_MAP_FAILED;
    *out=NULL;
    if(flags) return VK_ERROR_MEMORY_MAP_FAILED;
    pthread_mutex_lock(&lock);
    struct device_record *d=NULL;
    struct transfer_state *s=transfer_find(device,&d);
    struct guest_memory *m=transfer_memory(s,memory);
    VkResult r=VK_ERROR_MEMORY_MAP_FAILED;
    if(m && !m->mapped && !transfer_pending_any(s) && offset<m->size) {
        VkPhysicalDeviceMemoryProperties props;
        vkGetPhysicalDeviceMemoryProperties(d->physical,&props);
        VkMemoryPropertyFlags required=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        if(size==VK_WHOLE_SIZE) size=m->size-offset;
        if((props.memoryTypes[m->type].propertyFlags&required)==required && transfer_range(m->size,offset,size)) {
            r=vkMapMemory(device,memory,offset,size,0,out);
            if(r==VK_SUCCESS) m->mapped=true;
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkUnmapMemory(VkDevice device,VkDeviceMemory memory)
{
    pthread_mutex_lock(&lock);
    struct guest_memory *m=transfer_memory(transfer_find(device,NULL),memory);
    if(m && m->mapped) {vkUnmapMemory(device,memory);m->mapped=false;}
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkCreateCommandPool(VkDevice device,const VkCommandPoolCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkCommandPool *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO || info->pNext ||
       (info->flags&~(VK_COMMAND_POOL_CREATE_TRANSIENT_BIT|VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT)))
        return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct device_record *d=NULL;
    struct transfer_state *s=transfer_find(device,&d);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(s) {
        bool owned=false;
        for(uint32_t i=0;i<d->count;i++) if(d->queues[i].family==info->queueFamilyIndex) owned=true;
        if(owned) {
            uint32_t count=0;
            VkQueueFamilyProperties props[256];
            vkGetPhysicalDeviceQueueFamilyProperties(d->physical,&count,NULL);
            if(count<=256 && info->queueFamilyIndex<count) {
                vkGetPhysicalDeviceQueueFamilyProperties(d->physical,&count,props);
                VkQueueFlags supported=VK_QUEUE_GRAPHICS_BIT|VK_QUEUE_COMPUTE_BIT|VK_QUEUE_TRANSFER_BIT;
                if(props[info->queueFamilyIndex].queueFlags&supported) {
                    r=VK_ERROR_TOO_MANY_OBJECTS;
                    for(size_t i=0;i<TRANSFER_POOLS;i++) if(!s->pools[i].handle) {
                        r=vkCreateCommandPool(device,info,NULL,out);
                        if(r==VK_SUCCESS) s->pools[i]=(struct guest_pool){*out,info->queueFamilyIndex,info->flags};
                        break;
                    }
                }
            }
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroyCommandPool(VkDevice device,VkCommandPool pool,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    struct guest_pool *p=transfer_pool(s,pool);
    bool pending=false;
    if(p) for(size_t i=0;i<TRANSFER_COMMANDS;i++)
        if(s->commands[i].pool==pool && s->commands[i].state==CMD_PENDING) pending=true;
    if(p && !pending) {
        vkDestroyCommandPool(device,pool,NULL);
        for(size_t i=0;i<TRANSFER_COMMANDS;i++) if(s->commands[i].pool==pool) s->commands[i]=(struct guest_command){0};
        *p=(struct guest_pool){0};
    }
    pthread_mutex_unlock(&lock);
}
/* Reset a whole pool only when all its buffers are retired. Preserve
 * handles and family, discard all recorded resource/layout references. */
VkResult NT_MS_ABI nt_vkResetCommandPool(VkDevice device,VkCommandPool pool,VkCommandPoolResetFlags flags)
{
    if(flags&~VK_COMMAND_POOL_RESET_RELEASE_RESOURCES_BIT) return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    struct guest_pool *p=transfer_pool(s,pool);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(p) {
        bool pending=false;
        for(size_t i=0;i<TRANSFER_COMMANDS;i++)
            if(s->commands[i].pool==pool && s->commands[i].state==CMD_PENDING) pending=true;
        if(!pending) {
            r=vkResetCommandPool(device,pool,flags);
            if(r==VK_SUCCESS) for(size_t i=0;i<TRANSFER_COMMANDS;i++) {
                struct guest_command *c=&s->commands[i];
                if(c->pool==pool)
                    *c=(struct guest_command){.handle=c->handle,.pool=pool,.family=p->family,.state=CMD_INITIAL};
            }
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkAllocateCommandBuffers(VkDevice device,const VkCommandBufferAllocateInfo *info,VkCommandBuffer *out)
{
    if(!out || !info || !info->commandBufferCount || info->commandBufferCount>TRANSFER_COMMANDS)
        return VK_ERROR_INITIALIZATION_FAILED;
    memset(out,0,info->commandBufferCount*sizeof(*out));
    if(info->sType!=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO || info->pNext ||
       info->level!=VK_COMMAND_BUFFER_LEVEL_PRIMARY) return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    struct guest_pool *p=transfer_pool(s,info->commandPool);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(p) {
        size_t free_count=0,slots[TRANSFER_COMMANDS];
        for(size_t i=0;i<TRANSFER_COMMANDS;i++) if(!s->commands[i].handle) slots[free_count++]=i;
        r=VK_ERROR_TOO_MANY_OBJECTS;
        if(free_count>=info->commandBufferCount) {
            r=vkAllocateCommandBuffers(device,info,out);
            if(r==VK_SUCCESS) for(uint32_t i=0;i<info->commandBufferCount;i++)
                s->commands[slots[i]]=(struct guest_command){.handle=out[i],.pool=p->handle,.family=p->family,.state=CMD_INITIAL};
            else memset(out,0,info->commandBufferCount*sizeof(*out));
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkFreeCommandBuffers(VkDevice device,VkCommandPool pool,uint32_t count,const VkCommandBuffer *commands)
{
    if(!count || count>TRANSFER_COMMANDS || !commands) return;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    if(transfer_pool(s,pool)) {
        struct guest_command *records[TRANSFER_COMMANDS];
        bool valid=true;
        for(uint32_t i=0;i<count;i++) {
            struct transfer_state *owner=NULL;
            records[i]=transfer_command(commands[i],&owner);
            if(!records[i] || owner!=s || records[i]->pool!=pool || records[i]->state==CMD_PENDING) {valid=false;break;}
            for(uint32_t j=0;j<i;j++) if(records[i]==records[j]) valid=false;
        }
        if(valid) {
            vkFreeCommandBuffers(device,pool,count,commands);
            for(uint32_t i=0;i<count;i++) *records[i]=(struct guest_command){0};
        }
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkBeginCommandBuffer(VkCommandBuffer command,const VkCommandBufferBeginInfo *info)
{
    if(!info || info->sType!=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO || info->pNext || info->pInheritanceInfo ||
       (info->flags&~VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT)) return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct guest_command *c=transfer_command(command,NULL);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(c && c->state==CMD_INITIAL) {
        r=vkBeginCommandBuffer(command,info);
        if(r==VK_SUCCESS) {c->state=CMD_RECORDING;c->usage=info->flags;c->wsi_image=VK_NULL_HANDLE;c->compute_pipeline=VK_NULL_HANDLE;c->compute_set=VK_NULL_HANDLE;c->compute_layout=VK_NULL_HANDLE;}
    }
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkEndCommandBuffer(VkCommandBuffer command)
{
    pthread_mutex_lock(&lock);
    struct guest_command *c=transfer_command(command,NULL);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(c && c->state==CMD_RECORDING) {
        r=vkEndCommandBuffer(command);
        c->state=r==VK_SUCCESS?CMD_EXECUTABLE:CMD_POISONED;
    }
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkResetCommandBuffer(VkCommandBuffer command,VkCommandBufferResetFlags flags)
{
    if(flags&~VK_COMMAND_BUFFER_RESET_RELEASE_RESOURCES_BIT) return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=NULL;
    struct guest_command *c=transfer_command(command,&s);
    struct guest_pool *p=c?transfer_pool(s,c->pool):NULL;
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(p && c->state!=CMD_PENDING && (p->flags&VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT)) {
        r=vkResetCommandBuffer(command,flags);
        if(r==VK_SUCCESS) {c->state=CMD_INITIAL;c->wsi_image=VK_NULL_HANDLE;c->compute_pipeline=VK_NULL_HANDLE;c->compute_set=VK_NULL_HANDLE;c->compute_layout=VK_NULL_HANDLE;}
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkCmdFillBuffer(VkCommandBuffer command,VkBuffer buffer,VkDeviceSize offset,VkDeviceSize size,uint32_t data)
{
    pthread_mutex_lock(&lock);
    struct transfer_state *s=NULL;
    struct guest_command *c=transfer_command(command,&s);
    struct guest_buffer *b=transfer_buffer(s,buffer);
    if(c && c->state==CMD_RECORDING) {
        if(b && size==VK_WHOLE_SIZE && offset<b->size) size=(b->size-offset)&~UINT64_C(3);
        if(b && b->memory && (b->usage&VK_BUFFER_USAGE_TRANSFER_DST_BIT) &&
           !(offset&3) && !(size&3) && transfer_range(b->size,offset,size))
            vkCmdFillBuffer(command,buffer,offset,size,data);
        else c->state=CMD_POISONED;
    }
    pthread_mutex_unlock(&lock);
}
void NT_MS_ABI nt_vkCmdCopyBuffer(VkCommandBuffer command,VkBuffer src,VkBuffer dst,uint32_t count,const VkBufferCopy *regions)
{
    pthread_mutex_lock(&lock);
    struct transfer_state *s=NULL;
    struct guest_command *c=transfer_command(command,&s);
    struct guest_buffer *a=transfer_buffer(s,src),*b=transfer_buffer(s,dst);
    if(c && c->state==CMD_RECORDING) {
        bool valid=a && b && a!=b && a->memory && b->memory &&
            (a->usage&VK_BUFFER_USAGE_TRANSFER_SRC_BIT) && (b->usage&VK_BUFFER_USAGE_TRANSFER_DST_BIT) &&
            count && count<=TRANSFER_REGIONS && regions;
        if(valid) for(uint32_t i=0;i<count;i++)
            if(!transfer_range(a->size,regions[i].srcOffset,regions[i].size) ||
               !transfer_range(b->size,regions[i].dstOffset,regions[i].size)) valid=false;
        if(valid) vkCmdCopyBuffer(command,src,dst,count,regions);
        else c->state=CMD_POISONED;
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkCreateFence(VkDevice device,const VkFenceCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkFence *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO || info->pNext ||
       (info->flags&~VK_FENCE_CREATE_SIGNALED_BIT)) return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    VkResult r=s?VK_ERROR_TOO_MANY_OBJECTS:VK_ERROR_INITIALIZATION_FAILED;
    if(s) for(size_t i=0;i<TRANSFER_FENCES;i++) if(!s->fences[i]) {
        r=vkCreateFence(device,info,NULL,out);
        if(r==VK_SUCCESS) s->fences[i]=*out;
        break;
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroyFence(VkDevice device,VkFence fence,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    if(s && fence && !s->waiters && !transfer_pending_fence(s,fence)) for(size_t i=0;i<TRANSFER_FENCES;i++) if(s->fences[i]==fence) {
        vkDestroyFence(device,fence,NULL);s->fences[i]=VK_NULL_HANDLE;break;
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkGetFenceStatus(VkDevice device,VkFence fence)
{
    pthread_mutex_lock(&lock);
    VkResult r=transfer_fence(transfer_find(device,NULL),fence)?vkGetFenceStatus(device,fence):VK_ERROR_INITIALIZATION_FAILED;
    pthread_mutex_unlock(&lock);return r;
}
static bool transfer_fences(struct transfer_state *s,uint32_t count,const VkFence *fences) {
    if(!count || count>TRANSFER_FENCES || !fences) return false;
    for(uint32_t i=0;i<count;i++) {
        if(!transfer_fence(s,fences[i])) return false;
        for(uint32_t j=0;j<i;j++) if(fences[j]==fences[i]) return false;
    }
    return true;
}
VkResult NT_MS_ABI nt_vkResetFences(VkDevice device,uint32_t count,const VkFence *fences)
{
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(s && !s->waiters && transfer_fences(s,count,fences)) {
        bool pending=false;
        for(uint32_t i=0;i<count;i++) if(transfer_pending_fence(s,fences[i])) pending=true;
        if(!pending) r=vkResetFences(device,count,fences);
    }
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkWaitForFences(VkDevice device,uint32_t count,const VkFence *fences,VkBool32 all,uint64_t timeout)
{
    pthread_mutex_lock(&lock);
    struct device_record *d=NULL;
    struct transfer_state *s=transfer_find(device,&d);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(s && s->waiters<32 && transfer_fences(s,count,fences) && (all==VK_TRUE || all==VK_FALSE)) {
        VkFence pinned[TRANSFER_FENCES];
        memcpy(pinned,fences,count*sizeof(*pinned));
        ++s->waiters;
        /* Keep the device/fences alive, but let other guest threads submit
         * work or poll while this thread blocks in the Vulkan driver. */
        pthread_mutex_unlock(&lock);
        r=vkWaitForFences(device,count,pinned,all,timeout>TRANSFER_WAIT?TRANSFER_WAIT:timeout);
        pthread_mutex_lock(&lock);
        --s->waiters;
        if(r==VK_ERROR_DEVICE_LOST) d->broken=true;
        else if(!transfer_reap(d)) r=VK_ERROR_DEVICE_LOST;
    }
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkCreateSemaphore(VkDevice device,const VkSemaphoreCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkSemaphore *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO ||
       info->pNext || info->flags) return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    VkResult r=s?VK_ERROR_TOO_MANY_OBJECTS:VK_ERROR_INITIALIZATION_FAILED;
    if(s) for(size_t i=0;i<TRANSFER_SEMAPHORES;i++) if(!s->semaphores[i].handle) {
        r=vkCreateSemaphore(device,info,NULL,out);
        if(r==VK_SUCCESS) s->semaphores[i]=(struct guest_semaphore){*out,SEM_IDLE};
        break;
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroySemaphore(VkDevice device,VkSemaphore semaphore,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct transfer_state *s=transfer_find(device,NULL);
    int index=transfer_semaphore_index(s,semaphore);
    if(index>=0 && !(transfer_semaphore_refs(s,false)&(1u<<index))) {
        vkDestroySemaphore(device,semaphore,NULL);
        s->semaphores[index]=(struct guest_semaphore){0};
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkQueueSubmit(VkQueue queue,uint32_t count,const VkSubmitInfo *info,VkFence fence)
{
    if(!queue || count!=1 || !info || info->sType!=VK_STRUCTURE_TYPE_SUBMIT_INFO || info->pNext ||
       info->waitSemaphoreCount>TRANSFER_SEMAPHORES || info->signalSemaphoreCount>TRANSFER_SEMAPHORES ||
       (info->waitSemaphoreCount && (!info->pWaitSemaphores || !info->pWaitDstStageMask)) ||
       (info->signalSemaphoreCount && !info->pSignalSemaphores) ||
       info->commandBufferCount>TRANSFER_COMMANDS || (info->commandBufferCount && !info->pCommandBuffers))
        return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct device_record *d=NULL;uint32_t family=0;
    for(size_t i=0;i<DEVICE_MAX;i++) if(devices[i].handle && !devices[i].broken)
        for(uint32_t j=0;j<devices[i].count;j++) if(devices[i].queues[j].handle==queue) {
            d=&devices[i];family=d->queues[j].family;break;
        }
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(!d || !transfer_reap(d)) goto done;
    struct transfer_state *s=&transfer[d-devices];
    struct guest_submission *slot=NULL;
    for(size_t i=0;i<TRANSFER_PENDING;i++) if(!s->pending[i].fence) {slot=&s->pending[i];break;}
    if(!slot) {r=VK_ERROR_TOO_MANY_OBJECTS;goto done;}
    uint32_t commands=0,waits=0,signals=0;
    for(uint32_t i=0;i<info->commandBufferCount;i++) {
        struct transfer_state *owner=NULL;
        struct guest_command *c=transfer_command(info->pCommandBuffers[i],&owner);
        if(!c || owner!=s || c->family!=family || c->state!=CMD_EXECUTABLE || !guest_wsi_submit_validate(d,queue,c)) goto done;
        if(c->wsi_image) for(size_t j=0;j<TRANSFER_COMMANDS;j++)
            if((commands&(1u<<j)) && s->commands[j].wsi_image==c->wsi_image) goto done;
        uint32_t bit=1u<<(c-s->commands);
        if(commands&bit) goto done;
        commands|=bit;
    }
    const VkPipelineStageFlags allowed=VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT|
        VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    for(uint32_t i=0;i<info->waitSemaphoreCount;i++) {
        int n=transfer_semaphore_index(s,info->pWaitSemaphores[i]);
        if(n<0 || s->semaphores[n].state!=SEM_SIGNAL_SUBMITTED || (waits&(1u<<n)) ||
           !info->pWaitDstStageMask[i] || (info->pWaitDstStageMask[i]&~allowed)) goto done;
        waits|=1u<<n;
    }
    uint32_t refs=transfer_semaphore_refs(s,false);
    for(uint32_t i=0;i<info->signalSemaphoreCount;i++) {
        int n=transfer_semaphore_index(s,info->pSignalSemaphores[i]);
        if(n<0 || s->semaphores[n].state!=SEM_IDLE || ((waits|signals|refs)&(1u<<n))) goto done;
        signals|=1u<<n;
    }
    bool temporary=!fence;
    if(fence && (!transfer_fence(s,fence) || transfer_pending_fence(s,fence) ||
                 vkGetFenceStatus(d->handle,fence)!=VK_NOT_READY)) goto done;
    if(temporary) {
        VkFenceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        r=vkCreateFence(d->handle,&ci,NULL,&fence);
        if(r!=VK_SUCCESS) goto done;
    }
    r=vkQueueSubmit(queue,1,info,fence);
    if(r==VK_SUCCESS) {
        *slot=(struct guest_submission){fence,temporary,commands,waits,signals};
        for(size_t i=0;i<TRANSFER_COMMANDS;i++) if(commands&(1u<<i)) {
            guest_wsi_submit_apply(d,queue,&s->commands[i]);s->commands[i].state=CMD_PENDING;
        }
        for(size_t i=0;i<TRANSFER_SEMAPHORES;i++) {
            if(waits&(1u<<i)) s->semaphores[i].state=SEM_WAIT_SUBMITTED;
            if(signals&(1u<<i)) s->semaphores[i].state=SEM_SIGNAL_SUBMITTED;
        }
    } else {
        if(r==VK_ERROR_DEVICE_LOST) {
            d->broken=true;
            *slot=(struct guest_submission){fence,temporary,commands,waits,signals};
        } else if(temporary) vkDestroyFence(d->handle,fence,NULL);
    }
done:
    pthread_mutex_unlock(&lock);return r;
}
