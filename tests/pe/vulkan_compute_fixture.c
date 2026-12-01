/* SPDX-License-Identifier: MIT */
#include <vulkan_core.h>
#include <stdint.h>
#include "vulkan_compute_spv.h"
void *memset(void *destination,int value,size_t size)
{
    volatile unsigned char *p=destination;
    for(size_t i=0;i<size;i++) p[i]=(unsigned char)value;
    return destination;
}
int import_fixture_entry(void)
{
    PFN_vkCreateInstance create=(PFN_vkCreateInstance)vkGetInstanceProcAddr(NULL,"vkCreateInstance");
    VkInstanceCreateInfo ci={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    VkInstance instance=VK_NULL_HANDLE;
    if(!create || create(&ci,NULL,&instance)!=VK_SUCCESS) return 1;
#define GETI(name) PFN_##name name=(PFN_##name)vkGetInstanceProcAddr(instance,#name); if(!name) return 2
    GETI(vkEnumeratePhysicalDevices);GETI(vkGetPhysicalDeviceQueueFamilyProperties);
    GETI(vkGetPhysicalDeviceMemoryProperties);GETI(vkCreateDevice);GETI(vkGetDeviceProcAddr);GETI(vkDestroyInstance);
#undef GETI
    uint32_t count=0;
    VkPhysicalDevice physical[32];
    if(vkEnumeratePhysicalDevices(instance,&count,NULL)!=VK_SUCCESS || !count || count>32 ||
       vkEnumeratePhysicalDevices(instance,&count,physical)!=VK_SUCCESS) return 3;
    uint32_t n=0,family=0;
    static VkQueueFamilyProperties families[256];
    vkGetPhysicalDeviceQueueFamilyProperties(physical[0],&n,NULL);
    if(!n || n>256) return 4;
    vkGetPhysicalDeviceQueueFamilyProperties(physical[0],&n,families);
    while(family<n && (!families[family].queueCount || !(families[family].queueFlags&VK_QUEUE_COMPUTE_BIT))) family++;
    if(family==n) return 5;
    float priority=1.0f;
    VkDeviceQueueCreateInfo q={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=family,
        .queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&q};
    VkDevice device=VK_NULL_HANDLE;
    if(vkCreateDevice(physical[0],&di,NULL,&device)!=VK_SUCCESS) return 6;
#define GET(name) PFN_##name name=(PFN_##name)vkGetDeviceProcAddr(device,#name); if(!name) return 7
    GET(vkGetDeviceQueue);GET(vkDestroyDevice);
    GET(vkCreateBuffer);GET(vkDestroyBuffer);GET(vkGetBufferMemoryRequirements);
    GET(vkAllocateMemory);GET(vkFreeMemory);GET(vkBindBufferMemory);GET(vkMapMemory);GET(vkUnmapMemory);
    GET(vkCreateShaderModule);GET(vkDestroyShaderModule);GET(vkCreateDescriptorSetLayout);GET(vkDestroyDescriptorSetLayout);
    GET(vkCreateDescriptorPool);GET(vkDestroyDescriptorPool);GET(vkAllocateDescriptorSets);GET(vkUpdateDescriptorSets);
    GET(vkCreatePipelineLayout);GET(vkDestroyPipelineLayout);GET(vkCreateComputePipelines);GET(vkDestroyPipeline);
    GET(vkCreateCommandPool);GET(vkDestroyCommandPool);GET(vkAllocateCommandBuffers);GET(vkFreeCommandBuffers);
    GET(vkBeginCommandBuffer);GET(vkEndCommandBuffer);GET(vkCmdBindPipeline);GET(vkCmdBindDescriptorSets);GET(vkCmdDispatch);
    GET(vkCreateFence);GET(vkDestroyFence);GET(vkWaitForFences);GET(vkQueueSubmit);
#undef GET
    VkQueue queue=VK_NULL_HANDLE;vkGetDeviceQueue(device,family,0,&queue);
    VkBuffer buffer=VK_NULL_HANDLE;
    const VkBufferCreateInfo bi={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=256,
        .usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,.sharingMode=VK_SHARING_MODE_EXCLUSIVE};
    if(!queue || vkCreateBuffer(device,&bi,NULL,&buffer)!=VK_SUCCESS) return 8;
    VkMemoryRequirements req;
    VkPhysicalDeviceMemoryProperties props;
    vkGetBufferMemoryRequirements(device,buffer,&req);
    vkGetPhysicalDeviceMemoryProperties(physical[0],&props);
    VkMemoryPropertyFlags coherent=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t type=UINT32_MAX;
    for(uint32_t i=0;i<props.memoryTypeCount;i++) if((req.memoryTypeBits&(1u<<i)) &&
        (props.memoryTypes[i].propertyFlags&coherent)==coherent) {type=i;break;}
    if(type==UINT32_MAX) return 9;
    VkDeviceMemory memory=VK_NULL_HANDLE;
    const VkMemoryAllocateInfo mi={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=req.size,.memoryTypeIndex=type};
    if(vkAllocateMemory(device,&mi,NULL,&memory)!=VK_SUCCESS || vkBindBufferMemory(device,buffer,memory,0)!=VK_SUCCESS) return 10;
    VkDescriptorSetLayout set_layout=VK_NULL_HANDLE;
    const VkDescriptorSetLayoutBinding binding={.binding=0,.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .descriptorCount=1,.stageFlags=VK_SHADER_STAGE_COMPUTE_BIT};
    const VkDescriptorSetLayoutCreateInfo sli={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,.bindingCount=1,.pBindings=&binding};
    if(vkCreateDescriptorSetLayout(device,&sli,NULL,&set_layout)!=VK_SUCCESS) return 11;
    VkDescriptorPool pool=VK_NULL_HANDLE;
    const VkDescriptorPoolSize ps={VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1};
    const VkDescriptorPoolCreateInfo pi={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,.maxSets=1,.poolSizeCount=1,.pPoolSizes=&ps};
    if(vkCreateDescriptorPool(device,&pi,NULL,&pool)!=VK_SUCCESS) return 12;
    VkDescriptorSet set=VK_NULL_HANDLE;
    const VkDescriptorSetAllocateInfo ai={.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,.descriptorPool=pool,
        .descriptorSetCount=1,.pSetLayouts=&set_layout};
    if(vkAllocateDescriptorSets(device,&ai,&set)!=VK_SUCCESS) return 13;
    const VkDescriptorBufferInfo db={buffer,0,256};
    const VkWriteDescriptorSet write={.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,.dstSet=set,.descriptorCount=1,
        .descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,.pBufferInfo=&db};
    vkUpdateDescriptorSets(device,1,&write,0,NULL);
    VkPipelineLayout layout=VK_NULL_HANDLE;
    const VkPipelineLayoutCreateInfo li={.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,.setLayoutCount=1,.pSetLayouts=&set_layout};
    if(vkCreatePipelineLayout(device,&li,NULL,&layout)!=VK_SUCCESS) return 14;
    VkShaderModule shader=VK_NULL_HANDLE;
    const VkShaderModuleCreateInfo si={.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,.codeSize=sizeof(nt_compute_spv),.pCode=nt_compute_spv};
    if(vkCreateShaderModule(device,&si,NULL,&shader)!=VK_SUCCESS) return 15;
    VkPipeline pipeline=VK_NULL_HANDLE;
    const VkComputePipelineCreateInfo pci={.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage={.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_COMPUTE_BIT,
                .module=shader,.pName="main"},.layout=layout,.basePipelineIndex=-1};
    if(vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&pci,NULL,&pipeline)!=VK_SUCCESS || !pipeline) return 16;
    vkDestroyShaderModule(device,shader,NULL);
    VkCommandPool commands=VK_NULL_HANDLE;
    const VkCommandPoolCreateInfo cpi={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,.queueFamilyIndex=family};
    if(vkCreateCommandPool(device,&cpi,NULL,&commands)!=VK_SUCCESS) return 17;
    VkCommandBuffer cmd=VK_NULL_HANDLE;
    const VkCommandBufferAllocateInfo cai={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=commands,
        .level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=1};
    const VkCommandBufferBeginInfo begin={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    if(vkAllocateCommandBuffers(device,&cai,&cmd)!=VK_SUCCESS || vkBeginCommandBuffer(cmd,&begin)!=VK_SUCCESS) return 18;
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,NULL);
    vkCmdDispatch(cmd,64,1,1);
    if(vkEndCommandBuffer(cmd)!=VK_SUCCESS) return 19;
    VkFence fence=VK_NULL_HANDLE;
    const VkFenceCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    const VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&cmd};
    if(vkCreateFence(device,&fi,NULL,&fence)!=VK_SUCCESS || vkQueueSubmit(queue,1,&submit,fence)!=VK_SUCCESS ||
       vkWaitForFences(device,1,&fence,VK_TRUE,UINT64_C(10000000000))!=VK_SUCCESS) return 20;
    void *data=NULL;
    if(vkMapMemory(device,memory,0,256,0,&data)!=VK_SUCCESS || !data) return 21;
    volatile uint32_t *words=data;
    for(uint32_t i=0;i<64;i++) if(words[i]!=(i^UINT32_C(0x7ca91234))) return 22;
    vkUnmapMemory(device,memory);
    vkFreeCommandBuffers(device,commands,1,&cmd);vkDestroyCommandPool(device,commands,NULL);
    vkDestroyFence(device,fence,NULL);vkDestroyPipeline(device,pipeline,NULL);
    vkDestroyDescriptorPool(device,pool,NULL);vkDestroyPipelineLayout(device,layout,NULL);
    vkDestroyDescriptorSetLayout(device,set_layout,NULL);vkDestroyBuffer(device,buffer,NULL);vkFreeMemory(device,memory,NULL);
    vkDestroyDevice(device,NULL);vkDestroyInstance(instance,NULL);
    return 0;
}
