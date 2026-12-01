/* SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "graphics_linux.h"
#include "sync.h"
#include "winfile.h"
#include "nt_kernel_event.h"
#include <pthread.h>
#include "host_profile_policy.h"
#include <stdlib.h>
#include <stdio.h>

#include <vkd3d_utils.h>

/* Kernel events are private to the graphics host; the guest HANDLE table
 * and its WaitAll/APC semantics remain unchanged. A tagged token never
 * exposes a Linux fd to the guest. Four slots match DXGI chain admission. */
#define GPU_EVENT_TAG UINT64_C(0x4e54475300000000)
static struct {uintptr_t token;struct nt_kernel_event event;} gpu_events[4];
static uint32_t gpu_event_generation;
static pthread_mutex_t gpu_event_lock=PTHREAD_MUTEX_INITIALIZER;
static bool gpu_event_token(uintptr_t event)
{return (event&UINT64_C(0xffffffff00000000))==GPU_EVENT_TAG;}
uintptr_t nt_graphics_fence_create(void)
{
    const char *mode=getenv("NT_HOST_GPU_SYNC");
    if(!nt_host_gpu_sync_valid(mode)) return 0;
    if(!mode || !strcmp(mode,"nt-event")) return nt_CreateEventW(NULL,0,0,NULL);
    pthread_mutex_lock(&gpu_event_lock);
    uintptr_t token=0;
    const struct nt_kernel_event *peer=NULL;
    for(size_t i=0;i<sizeof(gpu_events)/sizeof(*gpu_events);i++) if(gpu_events[i].token) {
        peer=&gpu_events[i].event;break;
    }
    for(size_t i=0;i<sizeof(gpu_events)/sizeof(*gpu_events);i++) if(!gpu_events[i].token) {
        if(gpu_event_generation==UINT32_MAX || !nt_kernel_event_open_peer(&gpu_events[i].event,peer)) {
            fprintf(stderr,"NT-Graphics explicit NTSYNC unavailable: %s\n",strerror(errno));break;
        }
        token=GPU_EVENT_TAG|++gpu_event_generation;
        gpu_events[i].token=token;break;
    }
    pthread_mutex_unlock(&gpu_event_lock);
    return token;
}
bool nt_graphics_fence_wait(uintptr_t event,uint32_t milliseconds)
{
    if(!gpu_event_token(event)) return nt_WaitForSingleObject(event,milliseconds)==0;
    struct nt_kernel_event e={-1,-1};
    pthread_mutex_lock(&gpu_event_lock);
    for(size_t i=0;i<sizeof(gpu_events)/sizeof(*gpu_events);i++)
        if(gpu_events[i].token==event) {e=gpu_events[i].event;break;}
    pthread_mutex_unlock(&gpu_event_lock);
    /* Chain owner retains the token across wait and callback; the final
     * Release can close only after fence completion. */
    return e.device>=0 && nt_kernel_event_wait(&e,milliseconds);
}
void nt_graphics_fence_close(uintptr_t event)
{
    if(!event) return;
    if(!gpu_event_token(event)) {nt_CloseHandle(event);return;}
    pthread_mutex_lock(&gpu_event_lock);
    for(size_t i=0;i<sizeof(gpu_events)/sizeof(*gpu_events);i++)
        if(gpu_events[i].token==event) {
            nt_kernel_event_close(&gpu_events[i].event);
            gpu_events[i].token=0;break;
        }
    pthread_mutex_unlock(&gpu_event_lock);
}
static HRESULT signal_guest_event(HANDLE event)
{
    uintptr_t token=(uintptr_t)event;
    if(!gpu_event_token(token)) return nt_SetEvent(token)?S_OK:E_INVALIDARG;
    bool signaled=false;
    pthread_mutex_lock(&gpu_event_lock);
    for(size_t i=0;i<sizeof(gpu_events)/sizeof(*gpu_events);i++)
        if(gpu_events[i].token==token) {signaled=nt_kernel_event_signal(&gpu_events[i].event);break;}
    pthread_mutex_unlock(&gpu_event_lock);
    return signaled?S_OK:E_INVALIDARG;
}

HRESULT nt_vulkan_adapters_open(struct nt_vulkan_adapters *adapters)
{
    static const struct vkd3d_application_info application = {
        .type = VKD3D_STRUCTURE_TYPE_APPLICATION_INFO,
        .application_name = "nt-native-linux",
        .api_version = VKD3D_API_VERSION_1_2,
    };
    /* Enable available native WSI instance extensions before creating a
     * D3D12 device; no display socket or new privilege is opened here. */
    const char *names[]={"VK_KHR_surface","VK_KHR_xlib_surface","VK_KHR_xcb_surface","VK_KHR_wayland_surface"};
    const char *enabled[4];
    uint32_t enabled_count=0,extension_count=0;
    if(vkEnumerateInstanceExtensionProperties(NULL,&extension_count,NULL)==VK_SUCCESS &&
       extension_count && extension_count<=1024) {
        VkExtensionProperties *extensions=calloc(extension_count,sizeof(*extensions));
        if(!extensions) return E_OUTOFMEMORY;
        if(vkEnumerateInstanceExtensionProperties(NULL,&extension_count,extensions)==VK_SUCCESS)
            for(size_t n=0;n<sizeof(names)/sizeof(*names);n++)
                for(uint32_t i=0;i<extension_count;i++)
                    if(!strcmp(names[n],extensions[i].extensionName)) {
                        enabled[enabled_count++]=names[n];break;
                    }
        free(extensions);
    }
    const struct vkd3d_instance_create_info info = {
        .type = VKD3D_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .next = &application,
        .pfn_signal_event = signal_guest_event,
        .wchar_size = sizeof(uint16_t),
        .pfn_vkGetInstanceProcAddr = vkGetInstanceProcAddr,
        .instance_extensions=enabled,.instance_extension_count=enabled_count,
    };
    *adapters = (struct nt_vulkan_adapters){0};
    HRESULT hr = vkd3d_create_instance(&info, &adapters->instance);
    if (FAILED(hr))
        return hr;

    VkInstance vk = vkd3d_instance_get_vk_instance(adapters->instance);
    VkResult result = vkEnumeratePhysicalDevices(vk, &adapters->count, NULL);
    if (result == VK_SUCCESS && adapters->count) {
        adapters->devices = calloc(adapters->count, sizeof(*adapters->devices));
        if (!adapters->devices) {
            nt_vulkan_adapters_close(adapters);
            return E_OUTOFMEMORY;
        }
        result = vkEnumeratePhysicalDevices(vk, &adapters->count, adapters->devices);
    }
    if (result == VK_SUCCESS) {
        if(adapters->count) {
            adapters->luids=calloc(adapters->count,sizeof(*adapters->luids));
            if(!adapters->luids) {nt_vulkan_adapters_close(adapters);return E_OUTOFMEMORY;}
        }
        for(uint32_t i=0;i<adapters->count;++i) {
            VkPhysicalDeviceIDProperties id={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
            VkPhysicalDeviceProperties2 props={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,.pNext=&id};
            vkGetPhysicalDeviceProperties2(adapters->devices[i],&props);
            /* A Linux LUID is normally unavailable. A deterministic 64-bit
             * identity derived from deviceUUID is stable across independent
             * instances and enumeration order; reject collisions. */
            uint64_t value=UINT64_C(14695981039346656037);
            bool nonzero=false;
            for(size_t n=0;n<VK_UUID_SIZE;++n) {
                nonzero|=id.deviceUUID[n]!=0;
                value=(value^id.deviceUUID[n])*UINT64_C(1099511628211);
            }
            if(!nonzero || !value) {nt_vulkan_adapters_close(adapters);return NT_DXGI_ERROR_UNSUPPORTED;}
            LUID luid={.LowPart=(uint32_t)value,.HighPart=(int32_t)(value>>32)};
            for(uint32_t j=0;j<i;++j)
                if(adapters->luids[j].LowPart==luid.LowPart &&
                   adapters->luids[j].HighPart==luid.HighPart) {
                    nt_vulkan_adapters_close(adapters);return NT_DXGI_ERROR_UNSUPPORTED;
                }
            adapters->luids[i]=luid;
        }
        return S_OK;
    }

    nt_vulkan_adapters_close(adapters);
    if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY)
        return E_OUTOFMEMORY;
    return NT_DXGI_ERROR_NOT_CURRENTLY_AVAILABLE;
}

void nt_vulkan_adapters_close(struct nt_vulkan_adapters *adapters)
{
    free(adapters->devices);
    free(adapters->luids);
    if (adapters->instance)
        vkd3d_instance_decref(adapters->instance);
    *adapters=(struct nt_vulkan_adapters){0};
}

LUID nt_vulkan_adapter_luid(const struct nt_vulkan_adapters *adapters,uint32_t index)
{
    return adapters && index<adapters->count && adapters->luids ?
           adapters->luids[index] : (LUID){0};
}

static uint32_t default_adapter(const struct nt_vulkan_adapters *adapters)
{
    const char *preference = getenv("NT_HOST_GPU_PREFERENCE");
    if (!nt_host_gpu_valid(preference))
        return UINT32_MAX;
    const bool automatic = preference == NULL || strcmp(preference, "auto") == 0;
    for (uint32_t i = 0; i < adapters->count; ++i) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(adapters->devices[i], &props);
        const bool cpu = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
        if ((automatic && !cpu) || (!automatic && nt_host_gpu_match(preference, props.vendorID, cpu) == 1))
            return i;
    }
    return automatic ? 0 : UINT32_MAX;
}

int32_t NT_MS_ABI nt_D3D12CreateDevice(void *adapter, uint32_t minimum_level,
                                      const void *iid, void **device)
{
    if (device)
        *device = NULL;
    if (!iid || (minimum_level != D3D_FEATURE_LEVEL_11_0 &&
                 minimum_level != D3D_FEATURE_LEVEL_11_1 &&
                 minimum_level != D3D_FEATURE_LEVEL_12_0 &&
                 minimum_level != D3D_FEATURE_LEVEL_12_1 && minimum_level != 0xc200))
        return E_INVALIDARG;

    struct nt_vulkan_adapters available = {0};
    struct vkd3d_device_create_info info = {
        .type = VKD3D_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .minimum_feature_level = minimum_level,
    };
    if (adapter) {
        if (!nt_dxgi_adapter_info(adapter, &info.instance, &info.vk_physical_device, &info.adapter_luid))
            return E_INVALIDARG;
        info.parent = adapter;
    } else {
        HRESULT hr = nt_vulkan_adapters_open(&available);
        if (FAILED(hr))
            return hr;
        if (!available.count) {
            nt_vulkan_adapters_close(&available);
            return NT_DXGI_ERROR_UNSUPPORTED;
        }
        uint32_t index = default_adapter(&available);
        if (index >= available.count) {
            nt_vulkan_adapters_close(&available);
            return NT_DXGI_ERROR_UNSUPPORTED;
        }
        info.instance = available.instance;
        info.vk_physical_device = available.devices[index];
        info.adapter_luid = nt_vulkan_adapter_luid(&available,index);
    }

    /* Request swapchain optionally: offscreen/compute adapters remain
     * usable; a direct chain will refuse devices without actual WSI. */
    const char *wsi_extensions[]={VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    const struct vkd3d_optional_device_extensions_info optional={
        .type=VKD3D_STRUCTURE_TYPE_OPTIONAL_DEVICE_EXTENSIONS_INFO,
        .extensions=wsi_extensions,.extension_count=1};
    info.next=&optional;
    void *probe = NULL;
    HRESULT hr = vkd3d_create_device(&info, iid, device ? device : &probe);
    nt_vulkan_adapters_close(&available);
    if (SUCCEEDED(hr) && !device) {
        IUnknown_Release((IUnknown *)probe);
        return S_FALSE;
    }
    return hr;
}

int32_t NT_MS_ABI nt_D3D12SerializeRootSignature(const void *desc, uint32_t version,
                                                void **blob, void **errors)
{
    if (blob)
        *blob = NULL;
    if (errors)
        *errors = NULL;
    if (!desc || !blob)
        return E_INVALIDARG;
    ID3DBlob *signature = NULL, *messages = NULL;
    HRESULT hr = D3D12SerializeRootSignature(desc, version, &signature, errors ? &messages : NULL);
    *blob = signature;
    if (errors)
        *errors = messages;
    return hr;
}

int32_t NT_MS_ABI nt_D3D12SerializeVersionedRootSignature(const void *desc, void **blob, void **errors)
{
    if (blob)
        *blob = NULL;
    if (errors)
        *errors = NULL;
    if (!desc || !blob)
        return E_INVALIDARG;
    ID3DBlob *signature = NULL, *messages = NULL;
    HRESULT hr = D3D12SerializeVersionedRootSignature(desc, &signature, errors ? &messages : NULL);
    *blob = signature;
    if (errors)
        *errors = messages;
    return hr;
}
