/* SPDX-License-Identifier: MIT */
#include "vulkan_guest.h"
#include <stdbool.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>

enum { INSTANCE_MAX=4, PHYSICAL_MAX=32, DEVICE_MAX=8, QUEUE_MAX=16 };
struct instance_record { VkInstance handle; bool surface,win32; uint32_t count; VkPhysicalDevice physical[PHYSICAL_MAX]; };
struct queue_record { uint32_t family,index; VkQueue handle; };
struct device_record { VkDevice handle; VkInstance parent; VkPhysicalDevice physical; bool broken,swapchain; uint32_t count; struct queue_record queues[QUEUE_MAX]; };
static struct instance_record instances[INSTANCE_MAX];
static struct device_record devices[DEVICE_MAX];
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;

static struct instance_record *instance_find(VkInstance h) {
    if(h) for(unsigned i=0;i<INSTANCE_MAX;i++) if(instances[i].handle==h) return &instances[i];
    return NULL;
}
static struct instance_record *physical_find(VkPhysicalDevice h) {
    struct instance_record *found=NULL;
    if(h) for(unsigned i=0;i<INSTANCE_MAX;i++) for(unsigned j=0;j<instances[i].count;j++)
        if(instances[i].handle && instances[i].physical[j]==h) {
            if(found && found!=&instances[i]) return NULL;
            found=&instances[i];
        }
    return found;
}
static struct device_record *device_find(VkDevice h) {
    if(h) for(unsigned i=0;i<DEVICE_MAX;i++) if(devices[i].handle==h) return &devices[i];
    return NULL;
}
#include "vulkan_transfer.inc"
#include "vulkan_image_guest.inc"
#include "vulkan_compute_guest.inc"
#include "vulkan_wsi_guest.inc"
#include "vulkan_swap_guest.inc"

VkResult NT_MS_ABI nt_vkEnumerateInstanceVersion(uint32_t *version) {
    if(!version) return VK_ERROR_INITIALIZATION_FAILED;
    *version=VK_API_VERSION_1_0; return VK_SUCCESS;
}
VkResult NT_MS_ABI nt_vkEnumerateInstanceExtensionProperties(const char *layer,uint32_t *count,VkExtensionProperties *props) {
    if(!count) return VK_ERROR_INITIALIZATION_FAILED;
    if(layer) {*count=0;return VK_ERROR_LAYER_NOT_PRESENT;}
    struct guest_wsi_extensions native;
    if(!guest_wsi_extensions(&native)) {*count=0;return VK_SUCCESS;}
    const VkExtensionProperties available[]={
        {VK_KHR_SURFACE_EXTENSION_NAME,VK_KHR_SURFACE_SPEC_VERSION},
        {GUEST_WIN32_SURFACE_NAME,6}
    };
    uint32_t n=props && *count<2?*count:2;
    if(props) memcpy(props,available,n*sizeof(*props));
    *count=n;return n<2?VK_INCOMPLETE:VK_SUCCESS;
}
VkResult NT_MS_ABI nt_vkEnumerateInstanceLayerProperties(uint32_t *count,VkLayerProperties *props) {
    (void)props; if(!count) return VK_ERROR_INITIALIZATION_FAILED;
    *count=0; return VK_SUCCESS;
}
VkResult NT_MS_ABI nt_vkCreateInstance(const VkInstanceCreateInfo *info,const VkAllocationCallbacks *allocator,VkInstance *out) {
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO || info->pNext || info->flags)
        return VK_ERROR_INITIALIZATION_FAILED;
    if(info->enabledLayerCount) return VK_ERROR_LAYER_NOT_PRESENT;
    bool surface=false,win32=false;
    if(info->enabledExtensionCount>2 || (info->enabledExtensionCount && !info->ppEnabledExtensionNames))
        return VK_ERROR_EXTENSION_NOT_PRESENT;
    for(uint32_t i=0;i<info->enabledExtensionCount;i++) {
        const char *name=info->ppEnabledExtensionNames[i];
        if(!name) return VK_ERROR_EXTENSION_NOT_PRESENT;
        if(!strcmp(name,VK_KHR_SURFACE_EXTENSION_NAME) && !surface) surface=true;
        else if(!strcmp(name,GUEST_WIN32_SURFACE_NAME) && !win32) win32=true;
        else return VK_ERROR_EXTENSION_NOT_PRESENT;
    }
    if(win32 && !surface) return VK_ERROR_EXTENSION_NOT_PRESENT;
    struct guest_wsi_extensions native;
    const char *surface_only[]={VK_KHR_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo translated=*info;
    if(surface) {
        if(!guest_wsi_extensions(&native)) return VK_ERROR_EXTENSION_NOT_PRESENT;
        translated.enabledExtensionCount=win32?native.count:1;
        translated.ppEnabledExtensionNames=win32?native.names:surface_only;
    }
    if(info->pApplicationInfo && (info->pApplicationInfo->sType!=VK_STRUCTURE_TYPE_APPLICATION_INFO ||
       info->pApplicationInfo->pNext || info->pApplicationInfo->apiVersion>VK_API_VERSION_1_0))
        return VK_ERROR_INCOMPATIBLE_DRIVER;
    pthread_mutex_lock(&lock);
    struct instance_record *slot=NULL;
    for(unsigned i=0;i<INSTANCE_MAX;i++) if(!instances[i].handle) { slot=&instances[i]; break; }
    VkResult result=VK_ERROR_TOO_MANY_OBJECTS;
    if(slot) {
        result=vkCreateInstance(&translated,NULL,&slot->handle);
        if(result==VK_SUCCESS) {
            result=vkEnumeratePhysicalDevices(slot->handle,&slot->count,NULL);
            if(result==VK_SUCCESS && slot->count<=PHYSICAL_MAX)
                result=vkEnumeratePhysicalDevices(slot->handle,&slot->count,slot->physical);
            else if(result==VK_SUCCESS) result=VK_ERROR_TOO_MANY_OBJECTS;
            if(result!=VK_SUCCESS) { vkDestroyInstance(slot->handle,NULL); memset(slot,0,sizeof(*slot)); }
            else {slot->surface=surface;slot->win32=win32;*out=slot->handle;}
        } else memset(slot,0,sizeof(*slot));
    }
    pthread_mutex_unlock(&lock); return result;
}
void NT_MS_ABI nt_vkDestroyInstance(VkInstance instance,const VkAllocationCallbacks *allocator) {
    if(allocator) return;
    pthread_mutex_lock(&lock); struct instance_record *slot=instance_find(instance);
    if(slot && !guest_instance_has_surface(instance)) {
        for(unsigned i=0;i<DEVICE_MAX;i++) if(devices[i].handle && devices[i].parent==instance) {
            pthread_mutex_unlock(&lock); return;
        }
        vkDestroyInstance(instance,NULL); memset(slot,0,sizeof(*slot));
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkEnumeratePhysicalDevices(VkInstance instance,uint32_t *count,VkPhysicalDevice *out) {
    if(!count) return VK_ERROR_INITIALIZATION_FAILED;
    pthread_mutex_lock(&lock); struct instance_record *slot=instance_find(instance);
    VkResult result=VK_ERROR_INITIALIZATION_FAILED;
    if(slot) {
        uint32_t n=out && *count<slot->count?*count:slot->count;
        if(out) memcpy(out,slot->physical,n*sizeof(*out));
        *count=n; result=n<slot->count?VK_INCOMPLETE:VK_SUCCESS;
    } else *count=0;
    pthread_mutex_unlock(&lock); return result;
}
#define PHYSICAL_QUERY(name,type) \
void NT_MS_ABI nt_##name(VkPhysicalDevice physical,type *out) { \
    if(!out) return; \
    pthread_mutex_lock(&lock); \
    if(physical_find(physical)) name(physical,out); else memset(out,0,sizeof(*out)); \
    pthread_mutex_unlock(&lock); \
}

PHYSICAL_QUERY(vkGetPhysicalDeviceMemoryProperties,VkPhysicalDeviceMemoryProperties)
#undef PHYSICAL_QUERY
void NT_MS_ABI nt_vkGetPhysicalDeviceProperties(VkPhysicalDevice physical,VkPhysicalDeviceProperties *out)
{
    if(!out) return;
    memset(out,0,sizeof(*out));
    pthread_mutex_lock(&lock);
    if(physical_find(physical)) {
        vkGetPhysicalDeviceProperties(physical,out);
        /* Device hardware may support 1.3; bridge ABI does not. */
        if(out->apiVersion>VK_API_VERSION_1_0) out->apiVersion=VK_API_VERSION_1_0;
    }
    pthread_mutex_unlock(&lock);
}
void NT_MS_ABI nt_vkGetPhysicalDeviceFeatures(VkPhysicalDevice physical,VkPhysicalDeviceFeatures *out)
{
    if(!out) return;
    memset(out,0,sizeof(*out));
    pthread_mutex_lock(&lock);
    if(physical_find(physical)) {
        VkPhysicalDeviceFeatures host;
        vkGetPhysicalDeviceFeatures(physical,&host);
        out->robustBufferAccess=host.robustBufferAccess;
    }
    pthread_mutex_unlock(&lock);
}
void NT_MS_ABI nt_vkGetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice physical,uint32_t *count,VkQueueFamilyProperties *out) {
    if(!count) return;
    pthread_mutex_lock(&lock);
    if(physical_find(physical)) vkGetPhysicalDeviceQueueFamilyProperties(physical,count,out); else *count=0;
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkEnumerateDeviceExtensionProperties(VkPhysicalDevice physical,const char *layer,uint32_t *count,VkExtensionProperties *props) {
    if(!count) return VK_ERROR_INITIALIZATION_FAILED;
    pthread_mutex_lock(&lock);
    bool valid=physical_find(physical)!=NULL,swap=valid && guest_swap_supported(physical);
    pthread_mutex_unlock(&lock);
    if(!valid || layer) {*count=0;return valid?VK_ERROR_LAYER_NOT_PRESENT:VK_ERROR_INITIALIZATION_FAILED;}
    if(!swap) {*count=0;return VK_SUCCESS;}
    if(props && !*count) return VK_INCOMPLETE;
    if(props) *props=(VkExtensionProperties){VK_KHR_SWAPCHAIN_EXTENSION_NAME,1};
    *count=1;return VK_SUCCESS;
}
VkResult NT_MS_ABI nt_vkCreateDevice(VkPhysicalDevice physical,const VkDeviceCreateInfo *info,const VkAllocationCallbacks *allocator,VkDevice *out) {
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO || info->pNext || info->flags ||
       !info->queueCreateInfoCount || info->queueCreateInfoCount>QUEUE_MAX || !info->pQueueCreateInfos)
        return VK_ERROR_INITIALIZATION_FAILED;
    if(info->enabledLayerCount) return VK_ERROR_LAYER_NOT_PRESENT;
    if(info->enabledExtensionCount>1 || (info->enabledExtensionCount && (!info->ppEnabledExtensionNames ||
       !info->ppEnabledExtensionNames[0] || strcmp(info->ppEnabledExtensionNames[0],VK_KHR_SWAPCHAIN_EXTENSION_NAME))))
        return VK_ERROR_EXTENSION_NOT_PRESENT;
    pthread_mutex_lock(&lock);
    struct instance_record *parent=physical_find(physical);
    struct device_record *slot=NULL;
    VkResult result=VK_ERROR_INITIALIZATION_FAILED;
    if(!parent) goto done;
    if(info->pEnabledFeatures) {
        VkPhysicalDeviceFeatures requested=*info->pEnabledFeatures,empty={0};
        requested.robustBufferAccess=0;
        if(memcmp(&requested,&empty,sizeof(empty))!=0 || info->pEnabledFeatures->robustBufferAccess>VK_TRUE) {
            result=VK_ERROR_FEATURE_NOT_PRESENT;goto done;
        }
    }
    bool swap=info->enabledExtensionCount!=0;
    if(swap && !guest_swap_supported(physical)) {result=VK_ERROR_EXTENSION_NOT_PRESENT;goto done;}
    uint32_t families=0,total=0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&families,NULL);
    if(!families || families>256) goto done;
    VkQueueFamilyProperties properties[256];
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&families,properties);
    for(uint32_t i=0;i<info->queueCreateInfoCount;i++) {
        const VkDeviceQueueCreateInfo *q=&info->pQueueCreateInfos[i];
        if(q->sType!=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO || q->pNext || q->flags ||
           q->queueFamilyIndex>=families || !q->queueCount || q->queueCount>QUEUE_MAX-total ||
           q->queueCount>properties[q->queueFamilyIndex].queueCount || !q->pQueuePriorities) goto done;
        for(uint32_t j=0;j<i;j++) if(info->pQueueCreateInfos[j].queueFamilyIndex==q->queueFamilyIndex) goto done;
        for(uint32_t j=0;j<q->queueCount;j++) if(!(q->pQueuePriorities[j]>=0 && q->pQueuePriorities[j]<=1)) goto done;
        total+=q->queueCount;
    }
    for(unsigned i=0;i<DEVICE_MAX;i++) if(!devices[i].handle) { slot=&devices[i]; break; }
    if(!slot) { result=VK_ERROR_TOO_MANY_OBJECTS; goto done; }
    result=vkCreateDevice(physical,info,NULL,&slot->handle);
    if(result!=VK_SUCCESS) { memset(slot,0,sizeof(*slot)); goto done; }
    slot->parent=parent->handle;slot->physical=physical;slot->swapchain=swap;
    for(uint32_t i=0;i<info->queueCreateInfoCount;i++) {
        const VkDeviceQueueCreateInfo *q=&info->pQueueCreateInfos[i];
        for(uint32_t j=0;j<q->queueCount;j++) {
            struct queue_record *entry=&slot->queues[slot->count++];
            entry->family=q->queueFamilyIndex; entry->index=j;
            vkGetDeviceQueue(slot->handle,entry->family,j,&entry->handle);
            if(!entry->handle) {
                vkDestroyDevice(slot->handle,NULL); memset(slot,0,sizeof(*slot));
                result=VK_ERROR_INITIALIZATION_FAILED; goto done;
            }
        }
    }
    *out=slot->handle;
done:
    pthread_mutex_unlock(&lock); return result;
}
void NT_MS_ABI nt_vkDestroyDevice(VkDevice device,const VkAllocationCallbacks *allocator) {
    if(allocator) return;
    pthread_mutex_lock(&lock); struct device_record *slot=device_find(device);
    if(slot && !slot->broken && !transfer[slot-devices].waiters && !guest_device_has_swap(device)) {
        if(vkDeviceWaitIdle(device)==VK_SUCCESS) {
            transfer_cleanup(slot);vkDestroyDevice(device,NULL); memset(slot,0,sizeof(*slot));
        } else slot->broken=true;
    }
    pthread_mutex_unlock(&lock);
}
void NT_MS_ABI nt_vkGetDeviceQueue(VkDevice device,uint32_t family,uint32_t index,VkQueue *out) {
    if(!out) return;
    *out=VK_NULL_HANDLE;
    pthread_mutex_lock(&lock); struct device_record *slot=device_find(device);
    if(slot && !slot->broken) for(unsigned i=0;i<slot->count;i++) if(slot->queues[i].family==family && slot->queues[i].index==index) {
        *out=slot->queues[i].handle; break;
    }
    pthread_mutex_unlock(&lock);
}
VkResult NT_MS_ABI nt_vkQueueWaitIdle(VkQueue queue) {
    pthread_mutex_lock(&lock); VkResult result=VK_ERROR_INITIALIZATION_FAILED;
    if(queue) for(unsigned i=0;i<DEVICE_MAX;i++) if(!devices[i].broken) for(unsigned j=0;j<devices[i].count;j++)
        if(devices[i].queues[j].handle==queue) { result=vkQueueWaitIdle(queue); if(result==VK_SUCCESS && !transfer_reap(&devices[i])) result=VK_ERROR_DEVICE_LOST; if(result==VK_ERROR_DEVICE_LOST) devices[i].broken=true; goto done; }
done:
    pthread_mutex_unlock(&lock); return result;
}
VkResult NT_MS_ABI nt_vkDeviceWaitIdle(VkDevice device) {
    pthread_mutex_lock(&lock); struct device_record *d=device_find(device); VkResult result=d && !d->broken?vkDeviceWaitIdle(device):VK_ERROR_INITIALIZATION_FAILED;
    if(d && result==VK_SUCCESS && !transfer_reap(d)) result=VK_ERROR_DEVICE_LOST;
    if(d && result==VK_ERROR_DEVICE_LOST) d->broken=true;
    pthread_mutex_unlock(&lock); return result;
}
static const char *const global_names[]={"vkGetInstanceProcAddr","vkCreateInstance","vkEnumerateInstanceVersion","vkEnumerateInstanceExtensionProperties","vkEnumerateInstanceLayerProperties",NULL};
static const char *const instance_names[]={"vkDestroyInstance","vkEnumeratePhysicalDevices","vkGetPhysicalDeviceProperties","vkGetPhysicalDeviceFeatures","vkGetPhysicalDeviceMemoryProperties","vkGetPhysicalDeviceQueueFamilyProperties","vkEnumerateDeviceExtensionProperties","vkCreateDevice","vkGetPhysicalDeviceFormatProperties","vkGetPhysicalDeviceImageFormatProperties",NULL};
static const char *const surface_names[]={"vkDestroySurfaceKHR","vkGetPhysicalDeviceSurfaceSupportKHR","vkGetPhysicalDeviceSurfaceCapabilitiesKHR","vkGetPhysicalDeviceSurfaceFormatsKHR","vkGetPhysicalDeviceSurfacePresentModesKHR",NULL};
static const char *const win32_names[]={"vkCreateWin32SurfaceKHR","vkGetPhysicalDeviceWin32PresentationSupportKHR",NULL};
static const char *const swap_names[]={"vkCreateSwapchainKHR","vkDestroySwapchainKHR","vkGetSwapchainImagesKHR","vkAcquireNextImageKHR","vkQueuePresentKHR",NULL};
static const char *const device_names[]={"vkGetDeviceProcAddr","vkDestroyDevice","vkGetDeviceQueue","vkQueueWaitIdle","vkDeviceWaitIdle","vkCreateBuffer","vkDestroyBuffer","vkGetBufferMemoryRequirements","vkAllocateMemory","vkFreeMemory","vkBindBufferMemory","vkMapMemory","vkUnmapMemory","vkCreateCommandPool","vkDestroyCommandPool","vkResetCommandPool","vkAllocateCommandBuffers","vkFreeCommandBuffers","vkBeginCommandBuffer","vkEndCommandBuffer","vkResetCommandBuffer","vkCmdFillBuffer","vkCmdCopyBuffer","vkCreateFence","vkDestroyFence","vkGetFenceStatus","vkResetFences","vkWaitForFences","vkQueueSubmit","vkCreateSemaphore","vkDestroySemaphore","vkCmdPipelineBarrier","vkCmdClearColorImage","vkCreateImage","vkDestroyImage","vkGetImageMemoryRequirements","vkBindImageMemory","vkCreateImageView","vkDestroyImageView","vkCmdCopyImageToBuffer","vkCmdCopyBufferToImage","vkCreateShaderModule","vkDestroyShaderModule","vkCreateDescriptorSetLayout","vkDestroyDescriptorSetLayout","vkCreateDescriptorPool","vkDestroyDescriptorPool","vkAllocateDescriptorSets","vkUpdateDescriptorSets","vkCreatePipelineLayout","vkDestroyPipelineLayout","vkCreateComputePipelines","vkDestroyPipeline","vkCmdBindPipeline","vkCmdBindDescriptorSets","vkCmdDispatch",NULL};
static bool named(const char *name,const char *const *list) {
    if(!name) return false;
    for(;*list;list++) if(!strcmp(name,*list)) return true;
    return false;
}
nt_guest_proc NT_MS_ABI nt_vkGetInstanceProcAddr(VkInstance instance,const char *name) {
    pthread_mutex_lock(&lock);
    struct instance_record *p=instance_find(instance);
    bool valid=p!=NULL,surface=p && p->surface,win32=p && p->win32;
    pthread_mutex_unlock(&lock);
    if((!instance && named(name,global_names)) || (valid &&
       (named(name,global_names)||named(name,instance_names)||named(name,device_names)||
        (surface && named(name,surface_names))||(win32 && named(name,win32_names))||
        (win32 && guest_swap_enabled() && named(name,swap_names)))))
        return nt_runtime_resolve("vulkan-1.dll",name);
    return NULL;
}
nt_guest_proc NT_MS_ABI nt_vkGetDeviceProcAddr(VkDevice device,const char *name) {
    pthread_mutex_lock(&lock); struct device_record *d=device_find(device);
    bool valid=d!=NULL,swap=d && d->swapchain;pthread_mutex_unlock(&lock);
    return valid && (named(name,device_names)||(swap && named(name,swap_names)))?nt_runtime_resolve("vulkan-1.dll",name):NULL;
}
