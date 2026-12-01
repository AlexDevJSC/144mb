/* SPDX-License-Identifier: MIT */
/* Win32 Vulkan surface extension over the existing HWND/SDL lease.
 * No host X11/Wayland handles are exposed to the PE. Surface creation
 * and destruction run on the desktop owner thread; queries use the
 * instance lock. Swapchain extension remains separately gated. */
#include "desktop.h"
#include <SDL.h>
#include <SDL_vulkan.h>

enum { GUEST_SURFACE_MAX=4,GUEST_WSI_EXT_MAX=8 };
#define GUEST_WIN32_SURFACE_NAME "VK_KHR_win32_surface"
struct guest_win32_surface_create {
    VkStructureType sType;
    const void *pNext;
    VkFlags flags;
    uintptr_t hinstance,hwnd;
};
_Static_assert(sizeof(struct guest_win32_surface_create)==40,"Win64 VkWin32SurfaceCreateInfoKHR");
_Static_assert(offsetof(struct guest_win32_surface_create,hwnd)==32,"Win64 HWND offset");
struct guest_surface {VkSurfaceKHR handle;VkInstance instance;uintptr_t hwnd;SDL_Window *native;};
static struct guest_surface guest_surfaces[GUEST_SURFACE_MAX];
static bool guest_surface_has_swap(VkSurfaceKHR surface);
struct guest_wsi_extensions {
    unsigned count;
    char storage[GUEST_WSI_EXT_MAX][VK_MAX_EXTENSION_NAME_SIZE];
    const char *names[GUEST_WSI_EXT_MAX];
};
static SDL_Window *guest_wsi_probe(void)
{
    if(!nt_runtime_desktop_active()) return NULL;
    const char *driver=SDL_GetCurrentVideoDriver();
    if(!driver || (strcmp(driver,"x11") && strcmp(driver,"wayland"))) return NULL;
    return SDL_CreateWindow("NT Vulkan surface probe",SDL_WINDOWPOS_UNDEFINED,SDL_WINDOWPOS_UNDEFINED,
                            16,16,SDL_WINDOW_VULKAN|SDL_WINDOW_HIDDEN);
}
static bool guest_wsi_extensions(struct guest_wsi_extensions *ext)
{
    *ext=(struct guest_wsi_extensions){0};
    SDL_Window *probe=guest_wsi_probe();
    if(!probe) return false;
    unsigned count=0;
    const char *names[GUEST_WSI_EXT_MAX];
    bool good=SDL_Vulkan_GetInstanceExtensions(probe,&count,NULL) && count && count<=GUEST_WSI_EXT_MAX &&
        SDL_Vulkan_GetInstanceExtensions(probe,&count,names);
    if(good) for(unsigned i=0;i<count;i++) {
        size_t length=strlen(names[i]);
        if(length>=VK_MAX_EXTENSION_NAME_SIZE) {good=false;break;}
        memcpy(ext->storage[i],names[i],length+1);
        ext->names[i]=ext->storage[i];
    }
    SDL_DestroyWindow(probe);
    if(good) ext->count=count;
    return good;
}
static struct guest_surface *guest_surface_find(VkSurfaceKHR handle,VkInstance instance)
{
    if(handle) for(size_t i=0;i<GUEST_SURFACE_MAX;i++)
        if(guest_surfaces[i].handle==handle && guest_surfaces[i].instance==instance) return &guest_surfaces[i];
    return NULL;
}
static bool guest_instance_has_surface(VkInstance instance)
{
    for(size_t i=0;i<GUEST_SURFACE_MAX;i++)
        if(guest_surfaces[i].handle && guest_surfaces[i].instance==instance) return true;
    return false;
}
static bool guest_queue_family_valid(VkPhysicalDevice physical,uint32_t family)
{
    uint32_t count=0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,NULL);
    return family<count;
}
VkResult NT_MS_ABI nt_vkCreateWin32SurfaceKHR(VkInstance instance,const void *description,
    const VkAllocationCallbacks *allocator,VkSurfaceKHR *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_NULL_HANDLE;
    const struct guest_win32_surface_create *info=description;
    if(!info || allocator || info->sType!=VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR ||
       info->pNext || info->flags || !info->hwnd || !nt_runtime_desktop_active())
        return VK_ERROR_INITIALIZATION_FAILED;
    pthread_mutex_lock(&lock);
    struct instance_record *parent=instance_find(instance);
    VkResult r=VK_ERROR_EXTENSION_NOT_PRESENT;
    if(parent && parent->win32) {
        struct guest_surface *slot=NULL;
        r=VK_ERROR_NATIVE_WINDOW_IN_USE_KHR;
        for(size_t i=0;i<GUEST_SURFACE_MAX;i++)
            if(!guest_surfaces[i].handle) {slot=&guest_surfaces[i];break;}
        if(slot) {
            SDL_Window *native=nt_runtime_vulkan_window_acquire(info->hwnd);
            if(native) {
                VkSurfaceKHR surface=VK_NULL_HANDLE;
                if(SDL_Vulkan_CreateSurface(native,instance,&surface) &&
                   nt_runtime_vulkan_window_commit(info->hwnd,native)) {
                    *slot=(struct guest_surface){surface,instance,info->hwnd,native};
                    *out=surface;r=VK_SUCCESS;
                } else {
                    if(surface) vkDestroySurfaceKHR(instance,surface,NULL);
                    nt_runtime_vulkan_window_release(info->hwnd,native);
                    r=VK_ERROR_INITIALIZATION_FAILED;
                }
            }
        } else r=VK_ERROR_TOO_MANY_OBJECTS;
    }
    pthread_mutex_unlock(&lock);return r;
}
void NT_MS_ABI nt_vkDestroySurfaceKHR(VkInstance instance,VkSurfaceKHR surface,const VkAllocationCallbacks *allocator)
{
    if(allocator || !nt_runtime_desktop_active()) return;
    pthread_mutex_lock(&lock);
    struct guest_surface *s=guest_surface_find(surface,instance);
    if(s && !guest_surface_has_swap(surface)) {
        vkDestroySurfaceKHR(instance,surface,NULL);
        nt_runtime_vulkan_window_release(s->hwnd,s->native);
        *s=(struct guest_surface){0};
    }
    pthread_mutex_unlock(&lock);
}
VkBool32 NT_MS_ABI nt_vkGetPhysicalDeviceWin32PresentationSupportKHR(VkPhysicalDevice physical,uint32_t family)
{
    if(!nt_runtime_desktop_active()) return VK_FALSE;
    pthread_mutex_lock(&lock);
    struct instance_record *parent=physical_find(physical);
    VkBool32 supported=VK_FALSE;
    if(parent && parent->win32 && guest_queue_family_valid(physical,family)) {
        SDL_Window *probe=guest_wsi_probe();
        if(probe) {
            VkSurfaceKHR surface=VK_NULL_HANDLE;
            if(SDL_Vulkan_CreateSurface(probe,parent->handle,&surface)) {
                if(vkGetPhysicalDeviceSurfaceSupportKHR(physical,family,surface,&supported)!=VK_SUCCESS)
                    supported=VK_FALSE;
                vkDestroySurfaceKHR(parent->handle,surface,NULL);
            }
            SDL_DestroyWindow(probe);
        }
    }
    pthread_mutex_unlock(&lock);return supported;
}
VkResult NT_MS_ABI nt_vkGetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice physical,uint32_t family,
    VkSurfaceKHR surface,VkBool32 *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=VK_FALSE;
    pthread_mutex_lock(&lock);
    struct instance_record *p=physical_find(physical);
    VkResult r=VK_ERROR_SURFACE_LOST_KHR;
    if(p && p->surface && guest_surface_find(surface,p->handle) && guest_queue_family_valid(physical,family))
        r=vkGetPhysicalDeviceSurfaceSupportKHR(physical,family,surface,out);
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice physical,VkSurfaceKHR surface,
    VkSurfaceCapabilitiesKHR *out)
{
    if(!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out=(VkSurfaceCapabilitiesKHR){0};
    pthread_mutex_lock(&lock);
    struct instance_record *p=physical_find(physical);
    VkResult r=p && p->surface && guest_surface_find(surface,p->handle)?
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical,surface,out):VK_ERROR_SURFACE_LOST_KHR;
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkGetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice physical,VkSurfaceKHR surface,
    uint32_t *count,VkSurfaceFormatKHR *out)
{
    if(!count) return VK_ERROR_INITIALIZATION_FAILED;
    pthread_mutex_lock(&lock);
    struct instance_record *p=physical_find(physical);
    VkResult r=VK_ERROR_SURFACE_LOST_KHR;
    if(p && p->surface && guest_surface_find(surface,p->handle))
        r=vkGetPhysicalDeviceSurfaceFormatsKHR(physical,surface,count,out);
    else *count=0;
    pthread_mutex_unlock(&lock);return r;
}
VkResult NT_MS_ABI nt_vkGetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice physical,VkSurfaceKHR surface,
    uint32_t *count,VkPresentModeKHR *out)
{
    if(!count) return VK_ERROR_INITIALIZATION_FAILED;
    pthread_mutex_lock(&lock);
    struct instance_record *p=physical_find(physical);
    VkResult r=VK_ERROR_SURFACE_LOST_KHR;
    if(p && p->surface && guest_surface_find(surface,p->handle))
        r=vkGetPhysicalDeviceSurfacePresentModesKHR(physical,surface,count,out);
    else *count=0;
    pthread_mutex_unlock(&lock);return r;
}
