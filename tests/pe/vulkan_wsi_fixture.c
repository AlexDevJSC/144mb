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
    for(uint32_t family=0;family<family_count;family++) {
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
    vkDestroySurfaceKHR(instance,surface,NULL);
    if(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical[0],surface,&caps)!=VK_ERROR_SURFACE_LOST_KHR) return 16;
    surface=VK_NULL_HANDLE;
    if(vkCreateWin32SurfaceKHR(instance,&surface_info,NULL,&surface)!=VK_SUCCESS || !surface) return 17;
    vkDestroySurfaceKHR(instance,surface,NULL);
    vkDestroyInstance(instance,NULL);
    return DestroyWindow(hwnd)?0:18;
}
