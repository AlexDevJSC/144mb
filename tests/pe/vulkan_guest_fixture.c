/* SPDX-License-Identifier: MIT */
#include <vulkan_core.h>
#include <stdint.h>
void *memset(void *destination,int value,size_t size) {
    volatile unsigned char *p=destination;
    for(size_t i=0;i<size;i++) p[i]=(unsigned char)value;
    return destination;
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
    PFN_vkCreateDevice create_device=(PFN_vkCreateDevice)vkGetInstanceProcAddr(instance,"vkCreateDevice");
    PFN_vkGetDeviceProcAddr gdpa=(PFN_vkGetDeviceProcAddr)vkGetInstanceProcAddr(instance,"vkGetDeviceProcAddr");
    PFN_vkDestroyInstance destroy_instance=(PFN_vkDestroyInstance)vkGetInstanceProcAddr(instance,"vkDestroyInstance");
    if(!enumerate || !families || !create_device || !gdpa || !destroy_instance) return 4;
    uint32_t count=0;
    if(enumerate(instance,&count,NULL)!=VK_SUCCESS || !count || count>32) return 5;
    VkPhysicalDevice physical[32];
    if(enumerate(instance,&count,physical)!=VK_SUCCESS) return 6;
    uint32_t n=0;
    families(physical[0],&n,NULL);
    if(!n || n>256) return 7;
    VkQueueFamilyProperties properties[256]; families(physical[0],&n,properties);
    uint32_t family=0;
    while(family<n && !properties[family].queueCount) family++;
    if(family==n) return 8;
    float priority=1.0f;
    VkDeviceQueueCreateInfo q={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=family,.queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo d={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&q};
    VkDevice device=VK_NULL_HANDLE;
    if(create_device(physical[0],&d,NULL,&device)!=VK_SUCCESS || !device) return 9;
    PFN_vkGetDeviceQueue get_queue=(PFN_vkGetDeviceQueue)gdpa(device,"vkGetDeviceQueue");
    PFN_vkQueueWaitIdle wait_queue=(PFN_vkQueueWaitIdle)gdpa(device,"vkQueueWaitIdle");
    PFN_vkDeviceWaitIdle wait_device=(PFN_vkDeviceWaitIdle)gdpa(device,"vkDeviceWaitIdle");
    PFN_vkDestroyDevice destroy_device=(PFN_vkDestroyDevice)gdpa(device,"vkDestroyDevice");
    if(!get_queue || !wait_queue || !wait_device || !destroy_device || gdpa(device,"vkQueueSubmit")) return 10;
    VkQueue queue=VK_NULL_HANDLE;
    get_queue(device,family,0,&queue);
    if(!queue || wait_queue(queue)!=VK_SUCCESS || wait_device(device)!=VK_SUCCESS) return 11;
    destroy_device(device,NULL); destroy_instance(instance,NULL);
    return 0;
}
