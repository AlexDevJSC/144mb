/* SPDX-License-Identifier: MIT */
/* First real shader dispatch contract: one storage-buffer descriptor,
 * one set layout, one compute pipeline. No graphics, specialization,
 * push constants, caches or external allocator callbacks. Lifetimes are
 * conservatively pinned until all recording/executable batches reset. */
enum { COMPUTE_MAX=8,COMPUTE_SHADER_MAX=1024*1024 };
struct compute_pool {VkDescriptorPool handle;uint32_t max;};
struct compute_set {VkDescriptorSet handle;VkDescriptorPool pool;VkDescriptorSetLayout layout;VkBuffer buffer;};
struct compute_layout {VkPipelineLayout handle;VkDescriptorSetLayout set_layout;};
struct compute_pipeline {VkPipeline handle;VkPipelineLayout layout;};
struct compute_state {
    VkShaderModule shaders[COMPUTE_MAX];
    VkDescriptorSetLayout set_layouts[COMPUTE_MAX];
    struct compute_pool pools[COMPUTE_MAX];
    struct compute_set sets[COMPUTE_MAX];
    struct compute_layout layouts[COMPUTE_MAX];
    struct compute_pipeline pipelines[COMPUTE_MAX];
};
static struct compute_state compute[DEVICE_MAX];
static struct compute_state *compute_find(VkDevice device,struct transfer_state **t)
{
    struct device_record *d=NULL;
    struct transfer_state *s=transfer_find(device,&d);
    if(!s) return NULL;
    if(t) *t=s;
    return &compute[d-devices];
}
static bool compute_shader(struct compute_state *s,VkShaderModule shader)
{
    if(s && shader) for(size_t i=0;i<COMPUTE_MAX;i++) if(s->shaders[i]==shader) return true;
    return false;
}
static bool compute_set_layout(struct compute_state *s,VkDescriptorSetLayout layout)
{
    if(s && layout) for(size_t i=0;i<COMPUTE_MAX;i++) if(s->set_layouts[i]==layout) return true;
    return false;
}
static struct compute_pool *compute_pool_find(struct compute_state *s,VkDescriptorPool pool)
{
    if(s && pool) for(size_t i=0;i<COMPUTE_MAX;i++) if(s->pools[i].handle==pool) return &s->pools[i];
    return NULL;
}
static struct compute_set *compute_set_find(struct compute_state *s,VkDescriptorSet set)
{
    if(s && set) for(size_t i=0;i<COMPUTE_MAX;i++) if(s->sets[i].handle==set) return &s->sets[i];
    return NULL;
}
static struct compute_layout *compute_layout_find(struct compute_state *s,VkPipelineLayout layout)
{
    if(s && layout) for(size_t i=0;i<COMPUTE_MAX;i++) if(s->layouts[i].handle==layout) return &s->layouts[i];
    return NULL;
}
static struct compute_pipeline *compute_pipeline_find(struct compute_state *s,VkPipeline pipeline)
{
    if(s && pipeline) for(size_t i=0;i<COMPUTE_MAX;i++) if(s->pipelines[i].handle==pipeline) return &s->pipelines[i];
    return NULL;
}
static bool guest_compute_buffer_ref(struct device_record *d,VkBuffer buffer)
{
    struct compute_state *s=&compute[d-devices];
    for(size_t i=0;i<COMPUTE_MAX;i++) if(s->sets[i].handle && s->sets[i].buffer==buffer) return true;
    return false;
}
static void guest_compute_cleanup(struct device_record *d)
{
    struct compute_state *s=&compute[d-devices];
    VkDevice device=d->handle;
    for(size_t i=0;i<COMPUTE_MAX;i++) if(s->pipelines[i].handle) vkDestroyPipeline(device,s->pipelines[i].handle,NULL);
    for(size_t i=0;i<COMPUTE_MAX;i++) if(s->pools[i].handle) vkDestroyDescriptorPool(device,s->pools[i].handle,NULL);
    for(size_t i=0;i<COMPUTE_MAX;i++) if(s->layouts[i].handle) vkDestroyPipelineLayout(device,s->layouts[i].handle,NULL);
    for(size_t i=0;i<COMPUTE_MAX;i++) if(s->set_layouts[i]) vkDestroyDescriptorSetLayout(device,s->set_layouts[i],NULL);
    for(size_t i=0;i<COMPUTE_MAX;i++) if(s->shaders[i]) vkDestroyShaderModule(device,s->shaders[i],NULL);
    memset(s,0,sizeof(*s));
}
VkResult NT_MS_ABI nt_vkCreateShaderModule(VkDevice device,const VkShaderModuleCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkShaderModule *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || info->pNext ||
       info->flags || !info->pCode || info->codeSize<20 || info->codeSize>COMPUTE_SHADER_MAX ||
       (info->codeSize&3) || ((uintptr_t)info->pCode&3) || info->pCode[0]!=0x07230203 ||
       info->pCode[1]!=0x00010000 || !info->pCode[3] || info->pCode[3]>65536 || info->pCode[4])
        return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct compute_state *s=compute_find(device,NULL);
    VkResult r=s?VK_ERROR_TOO_MANY_OBJECTS:VK_ERROR_INITIALIZATION_FAILED;
    if(s) for(size_t i=0;i<COMPUTE_MAX;i++) if(!s->shaders[i]) {
        r=vkCreateShaderModule(device,info,NULL,out);
        if(r==VK_SUCCESS) s->shaders[i]=*out;
        break;
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroyShaderModule(VkDevice device,VkShaderModule shader,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct compute_state *s=compute_find(device,NULL);
    if(s && shader) for(size_t i=0;i<COMPUTE_MAX;i++) if(s->shaders[i]==shader) {
        vkDestroyShaderModule(device,shader,NULL);s->shaders[i]=VK_NULL_HANDLE;break;
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkCreateDescriptorSetLayout(VkDevice device,const VkDescriptorSetLayoutCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkDescriptorSetLayout *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO ||
       info->pNext || info->flags || info->bindingCount!=1 || !info->pBindings) return VK_ERROR_FEATURE_NOT_PRESENT;
    const VkDescriptorSetLayoutBinding *b=info->pBindings;
    if(b->binding || b->descriptorType!=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER || b->descriptorCount!=1 ||
       b->stageFlags!=VK_SHADER_STAGE_COMPUTE_BIT || b->pImmutableSamplers) return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct compute_state *s=compute_find(device,NULL);
    VkResult r=s?VK_ERROR_TOO_MANY_OBJECTS:VK_ERROR_INITIALIZATION_FAILED;
    if(s) for(size_t i=0;i<COMPUTE_MAX;i++) if(!s->set_layouts[i]) {
        r=vkCreateDescriptorSetLayout(device,info,NULL,out);
        if(r==VK_SUCCESS) s->set_layouts[i]=*out;
        break;
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroyDescriptorSetLayout(VkDevice device,VkDescriptorSetLayout layout,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct compute_state *s=compute_find(device,NULL);
    if(compute_set_layout(s,layout)) {
        bool used=false;
        for(size_t i=0;i<COMPUTE_MAX;i++)
            if((s->sets[i].handle && s->sets[i].layout==layout) ||
               (s->layouts[i].handle && s->layouts[i].set_layout==layout)) used=true;
        if(!used) for(size_t i=0;i<COMPUTE_MAX;i++) if(s->set_layouts[i]==layout) {
            vkDestroyDescriptorSetLayout(device,layout,NULL);s->set_layouts[i]=VK_NULL_HANDLE;break;
        }
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkCreateDescriptorPool(VkDevice device,const VkDescriptorPoolCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkDescriptorPool *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO ||
       info->pNext || info->flags || !info->maxSets || info->maxSets>COMPUTE_MAX ||
       info->poolSizeCount!=1 || !info->pPoolSizes || info->pPoolSizes->type!=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ||
       info->pPoolSizes->descriptorCount!=info->maxSets) return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct compute_state *s=compute_find(device,NULL);
    VkResult r=s?VK_ERROR_TOO_MANY_OBJECTS:VK_ERROR_INITIALIZATION_FAILED;
    if(s) for(size_t i=0;i<COMPUTE_MAX;i++) if(!s->pools[i].handle) {
        r=vkCreateDescriptorPool(device,info,NULL,out);
        if(r==VK_SUCCESS) s->pools[i]=(struct compute_pool){*out,info->maxSets};
        break;
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroyDescriptorPool(VkDevice device,VkDescriptorPool pool,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct transfer_state *t=NULL;
    struct compute_state *s=compute_find(device,&t);
    struct compute_pool *p=compute_pool_find(s,pool);
    if(p && !transfer_has_commands(t)) {
        vkDestroyDescriptorPool(device,pool,NULL);
        for(size_t i=0;i<COMPUTE_MAX;i++) if(s->sets[i].pool==pool) s->sets[i]=(struct compute_set){0};
        *p=(struct compute_pool){0};
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkAllocateDescriptorSets(VkDevice device,const VkDescriptorSetAllocateInfo *info,VkDescriptorSet *out)
{
    if(!out || !info || info->descriptorSetCount!=1) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(info->sType!=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO || info->pNext || !info->pSetLayouts)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct compute_state *s=compute_find(device,NULL);
    struct compute_pool *p=compute_pool_find(s,info->descriptorPool);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(p && compute_set_layout(s,info->pSetLayouts[0])) {
        uint32_t used=0;
        for(size_t i=0;i<COMPUTE_MAX;i++) if(s->sets[i].pool==p->handle) ++used;
        r=VK_ERROR_TOO_MANY_OBJECTS;
        if(used<p->max) for(size_t i=0;i<COMPUTE_MAX;i++) if(!s->sets[i].handle) {
            r=vkAllocateDescriptorSets(device,info,out);
            if(r==VK_SUCCESS) s->sets[i]=(struct compute_set){*out,p->handle,info->pSetLayouts[0],VK_NULL_HANDLE};
            break;
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkUpdateDescriptorSets(VkDevice device,uint32_t writes,const VkWriteDescriptorSet *info,
    uint32_t copies,const VkCopyDescriptorSet *copy)
{
    (void)copy;
    pthread_mutex_lock(&lock);
    struct transfer_state *t=NULL;
    struct compute_state *s=compute_find(device,&t);
    if(s && writes==1 && info && !copies && !transfer_has_commands(t)) {
        struct compute_set *set=compute_set_find(s,info->dstSet);
        if(set) {
            /* Invalid update cannot masquerade as a valid descriptor. */
            set->buffer=VK_NULL_HANDLE;
            if(info->sType==VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET && !info->pNext && !info->dstBinding &&
               !info->dstArrayElement && info->descriptorCount==1 && info->descriptorType==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER &&
               info->pBufferInfo) {
                const VkDescriptorBufferInfo *b=info->pBufferInfo;
                struct guest_buffer *record=transfer_buffer(t,b->buffer);
                struct device_record *d=&devices[t-transfer];
                VkPhysicalDeviceProperties props;
                vkGetPhysicalDeviceProperties(d->physical,&props);
                if(record && record->memory && (record->usage&VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) &&
                   b->offset<record->size && props.limits.minStorageBufferOffsetAlignment &&
                   b->offset%props.limits.minStorageBufferOffsetAlignment==0) {
                    VkDeviceSize range=b->range==VK_WHOLE_SIZE?record->size-b->offset:b->range;
                    if(transfer_range(record->size,b->offset,range) && range<=props.limits.maxStorageBufferRange) {
                        vkUpdateDescriptorSets(device,1,info,0,NULL);set->buffer=b->buffer;
                    }
                }
            }
        }
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkCreatePipelineLayout(VkDevice device,const VkPipelineLayoutCreateInfo *info,
    const VkAllocationCallbacks *allocator,VkPipelineLayout *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO ||
       info->pNext || info->flags || info->setLayoutCount!=1 || !info->pSetLayouts || info->pushConstantRangeCount)
        return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct compute_state *s=compute_find(device,NULL);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(compute_set_layout(s,info->pSetLayouts[0])) {
        r=VK_ERROR_TOO_MANY_OBJECTS;
        for(size_t i=0;i<COMPUTE_MAX;i++) if(!s->layouts[i].handle) {
            r=vkCreatePipelineLayout(device,info,NULL,out);
            if(r==VK_SUCCESS) s->layouts[i]=(struct compute_layout){*out,info->pSetLayouts[0]};
            break;
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroyPipelineLayout(VkDevice device,VkPipelineLayout layout,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct transfer_state *t=NULL;
    struct compute_state *s=compute_find(device,&t);
    struct compute_layout *l=compute_layout_find(s,layout);
    if(l && !transfer_has_commands(t)) {
        bool used=false;
        for(size_t i=0;i<COMPUTE_MAX;i++) if(s->pipelines[i].handle && s->pipelines[i].layout==layout) used=true;
        if(!used) {vkDestroyPipelineLayout(device,layout,NULL);*l=(struct compute_layout){0};}
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkCreateComputePipelines(VkDevice device,VkPipelineCache cache,uint32_t count,
    const VkComputePipelineCreateInfo *info,const VkAllocationCallbacks *allocator,VkPipeline *out)
{
    if(!out || count!=1) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || cache || allocator || info->sType!=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO ||
       info->pNext || info->flags || info->basePipelineHandle || info->basePipelineIndex!=-1 ||
       info->stage.sType!=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO || info->stage.pNext ||
       info->stage.flags || info->stage.stage!=VK_SHADER_STAGE_COMPUTE_BIT || !info->stage.pName ||
       strcmp(info->stage.pName,"main") || info->stage.pSpecializationInfo) return VK_ERROR_FEATURE_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct compute_state *s=compute_find(device,NULL);
    VkResult r=VK_ERROR_INITIALIZATION_FAILED;
    if(compute_shader(s,info->stage.module) && compute_layout_find(s,info->layout)) {
        r=VK_ERROR_TOO_MANY_OBJECTS;
        for(size_t i=0;i<COMPUTE_MAX;i++) if(!s->pipelines[i].handle) {
            r=vkCreateComputePipelines(device,VK_NULL_HANDLE,1,info,NULL,out);
            if(r==VK_SUCCESS) s->pipelines[i]=(struct compute_pipeline){*out,info->layout};
            else if(*out) {vkDestroyPipeline(device,*out,NULL);*out=VK_NULL_HANDLE;}
            break;
        }
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroyPipeline(VkDevice device,VkPipeline pipeline,const VkAllocationCallbacks *allocator)
{
    if(allocator) return;
    pthread_mutex_lock(&lock);
    struct transfer_state *t=NULL;
    struct compute_state *s=compute_find(device,&t);
    struct compute_pipeline *p=compute_pipeline_find(s,pipeline);
    if(p && !transfer_has_commands(t)) {vkDestroyPipeline(device,pipeline,NULL);*p=(struct compute_pipeline){0};}
    pthread_mutex_unlock(&lock);
}
static bool compute_family(struct device_record *d,uint32_t family)
{
    uint32_t count=0;VkQueueFamilyProperties props[256];
    vkGetPhysicalDeviceQueueFamilyProperties(d->physical,&count,NULL);
    if(!count || count>256 || family>=count) return false;
    vkGetPhysicalDeviceQueueFamilyProperties(d->physical,&count,props);
    return family<count && (props[family].queueFlags&VK_QUEUE_COMPUTE_BIT);
}
void NT_MS_ABI nt_vkCmdBindPipeline(VkCommandBuffer command,VkPipelineBindPoint point,VkPipeline pipeline)
{
    pthread_mutex_lock(&lock);
    struct transfer_state *t=NULL;struct guest_command *c=transfer_command(command,&t);
    if(c && c->state==CMD_RECORDING) {
        struct compute_pipeline *p=compute_pipeline_find(&compute[t-transfer],pipeline);
        if(point==VK_PIPELINE_BIND_POINT_COMPUTE && p && compute_family(&devices[t-transfer],c->family)) {
            c->compute_pipeline=pipeline;vkCmdBindPipeline(command,point,pipeline);
        } else c->state=CMD_POISONED;
    }
    pthread_mutex_unlock(&lock);
}
void NT_MS_ABI nt_vkCmdBindDescriptorSets(VkCommandBuffer command,VkPipelineBindPoint point,VkPipelineLayout layout,
    uint32_t first,uint32_t count,const VkDescriptorSet *sets,uint32_t offsets,const uint32_t *dynamic)
{
    (void)dynamic;
    pthread_mutex_lock(&lock);
    struct transfer_state *t=NULL;struct guest_command *c=transfer_command(command,&t);
    if(c && c->state==CMD_RECORDING) {
        struct compute_state *s=&compute[t-transfer];
        struct compute_layout *l=compute_layout_find(s,layout);
        struct compute_set *set=count==1 && sets?compute_set_find(s,sets[0]):NULL;
        if(point==VK_PIPELINE_BIND_POINT_COMPUTE && !first && !offsets && l && set &&
           set->layout==l->set_layout && set->buffer && compute_family(&devices[t-transfer],c->family)) {
            c->compute_set=set->handle;c->compute_layout=layout;
            vkCmdBindDescriptorSets(command,point,layout,0,1,sets,0,NULL);
        } else c->state=CMD_POISONED;
    }
    pthread_mutex_unlock(&lock);
}
void NT_MS_ABI nt_vkCmdDispatch(VkCommandBuffer command,uint32_t x,uint32_t y,uint32_t z)
{
    pthread_mutex_lock(&lock);
    struct transfer_state *t=NULL;struct guest_command *c=transfer_command(command,&t);
    if(c && c->state==CMD_RECORDING) {
        struct compute_state *s=&compute[t-transfer];
        struct compute_pipeline *p=compute_pipeline_find(s,c->compute_pipeline);
        struct compute_set *set=compute_set_find(s,c->compute_set);
        if(p && set && set->buffer && p->layout==c->compute_layout && x && x<=64 && y==1 && z==1)
            vkCmdDispatch(command,x,y,z);
        else c->state=CMD_POISONED;
    }
    pthread_mutex_unlock(&lock);
}
