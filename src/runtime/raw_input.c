/* SPDX-License-Identifier: MIT */
#include "raw_input.h"
#include "directinput_guest.h"

#include <string.h>

enum { MOUSE = 0, KEYBOARD = 1, WM_INPUT = 0xff, RAW_SLOTS = 512, REMOVE = 1, NO_LEGACY = 0x30,
       RID_INPUT = 0x10000003, RID_HEADER = 0x10000005 };
struct raw_header { uint32_t type, size; uintptr_t device, param; };
struct raw_mouse { uint16_t flags, padding, buttons, wheel; uint32_t raw; int32_t x, y; uint32_t extra; };
struct raw_keyboard { uint16_t scan, flags, reserved, key; uint32_t message, extra; };
struct raw_record {
    uintptr_t handle;
    struct raw_header header;
    union { struct raw_mouse mouse; struct raw_keyboard key; } data;
};
_Static_assert(sizeof(struct nt_raw_input_device) == 16, "RAWINPUTDEVICE layout");
_Static_assert(sizeof(struct raw_header) == 24, "RAWINPUTHEADER layout");
_Static_assert(sizeof(struct raw_mouse) == 24 && sizeof(struct raw_keyboard) == 16, "RAWINPUT payloads");

static struct raw_record packets[RAW_SLOTS];
static uintptr_t next_handle = 0x7b000001;
static struct { uintptr_t target; bool active, no_legacy; } registration[2];

int32_t NT_MS_ABI nt_RegisterRawInputDevices(const struct nt_raw_input_device *devices,
                                            uint32_t count, uint32_t size)
{
    if (!nt_runtime_desktop_active() || devices == NULL || count == 0 || count > 128 ||
        size != sizeof(*devices)) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const struct nt_raw_input_device *device = &devices[i];
        if (device->page != 1 || (device->usage != 2 && device->usage != 6) ||
            (device->flags != 0 && device->flags != REMOVE && device->flags != NO_LEGACY) ||
            (device->flags == REMOVE && device->window != 0) ||
            (device->window != 0 && !nt_runtime_window_valid(device->window))) {
            nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
            return 0;
        }
    }
    for (uint32_t i = 0; i < count; ++i) {
        const struct nt_raw_input_device *device = &devices[i];
        const size_t index = device->usage == 2 ? MOUSE : KEYBOARD;
        registration[index].target = device->window;
        registration[index].active = device->flags != REMOVE;
        registration[index].no_legacy = device->flags == NO_LEGACY;
    }
    return 1;
}

void nt_runtime_close_raw_input(void)
{
    memset(registration, 0, sizeof(registration));
    memset(packets, 0, sizeof(packets));
}

void nt_runtime_raw_window_closed(uintptr_t window)
{
    for (size_t i = 0; i < sizeof(registration) / sizeof(registration[0]); ++i) {
        if (registration[i].target == window) {
            registration[i].target = 0;
            registration[i].active = false;
        }
    }
}

static struct raw_record *prepare_packet(uintptr_t window, uint32_t type)
{
    if (!registration[type].active || (registration[type].target != 0 && registration[type].target != window) ||
        next_handle == UINTPTR_MAX)
        return NULL;
    const uintptr_t handle = next_handle;
    struct raw_record *packet = &packets[handle % RAW_SLOTS];
    if (!nt_runtime_post_window_message(window, WM_INPUT, 0, (intptr_t)handle))
        return NULL;
    ++next_handle;
    *packet = (struct raw_record){.handle = handle, .header = {
        type, (uint32_t)(sizeof(struct raw_header) +
                         (type == MOUSE ? sizeof(struct raw_mouse) : sizeof(struct raw_keyboard))),
        UINT32_C(0x7b100000) + type, 0
    }};
    return packet;
}

bool nt_runtime_raw_mouse(uintptr_t window, int32_t dx, int32_t dy, uint16_t flags, uint16_t wheel)
{
    struct raw_record *packet = prepare_packet(window, MOUSE);
    if (packet == NULL)
        return false;
    packet->data.mouse = (struct raw_mouse){.buttons = flags, .wheel = wheel, .x = dx, .y = dy};
    return registration[MOUSE].no_legacy;
}

bool nt_runtime_raw_key(uintptr_t window, uint16_t scan, uint16_t key, bool pressed)
{
    struct raw_record *packet = prepare_packet(window, KEYBOARD);
    if (packet == NULL)
        return false;
    unsigned mapped=nt_runtime_input_scan(scan);
    uint16_t flags=(uint16_t)((pressed?0u:1u) | ((mapped&0x80)?2u:0u));
    if(mapped==0xc5)flags=(uint16_t)((pressed?0u:1u)|4u);
    packet->data.key = (struct raw_keyboard){.scan = (uint16_t)(mapped&0x7f), .flags = flags, .key = key,
        .message = pressed ? NT_WM_KEYDOWN : NT_WM_KEYUP};
    return registration[KEYBOARD].no_legacy;
}

uint32_t NT_MS_ABI nt_GetRawInputData(uintptr_t handle, uint32_t command, void *data, uint32_t *size,
                                     uint32_t header_size)
{
    if (!nt_runtime_desktop_active() || size == NULL || header_size != sizeof(struct raw_header) ||
        (command != RID_INPUT && command != RID_HEADER)) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return UINT32_MAX;
    }
    const struct raw_record *packet = &packets[handle % RAW_SLOTS];
    if (handle == 0 || packet->handle != handle) {
        nt_SetLastError(NT_ERROR_INVALID_HANDLE);
        return UINT32_MAX;
    }
    const uint32_t needed = command == RID_HEADER ? sizeof(struct raw_header) : packet->header.size;
    if (data == NULL) {
        *size = needed;
        return 0;
    }
    if (*size < needed) {
        *size = needed;
        nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
        return UINT32_MAX;
    }
    memcpy(data, &packet->header, sizeof(packet->header));
    if (command == RID_INPUT)
        memcpy((char *)data + sizeof(packet->header), &packet->data, needed - sizeof(packet->header));
    *size = needed;
    return needed;
}

/* Raw Input's logical system mouse/keyboard devices are the same handles
 * emitted in WM_INPUT. These are not physical HID paths; generic HID
 * descriptors/reports cannot be reconstructed from SDL keyboard events. */
struct raw_device_list {uintptr_t handle;uint32_t type;};
_Static_assert(sizeof(struct raw_device_list)==16,"RAWINPUTDEVICELIST");
uint32_t NT_MS_ABI nt_GetRawInputDeviceList(void *out,uint32_t *count,uint32_t size)
{
    if(!count||size!=sizeof(struct raw_device_list)){nt_SetLastError(NT_ERROR_INVALID_PARAMETER);return UINT32_MAX;}
    if(!nt_runtime_desktop_active()){nt_SetLastError(NT_ERROR_NOT_SUPPORTED);return UINT32_MAX;}
    if(!out){*count=2;return 0;}
    if(*count<2){*count=2;nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);return UINT32_MAX;}
    const struct raw_device_list list[2]={{0x7b100000,MOUSE},{0x7b100001,KEYBOARD}};
    memcpy(out,list,sizeof(list));*count=2;return 2;
}
uint32_t NT_MS_ABI nt_GetRegisteredRawInputDevices(struct nt_raw_input_device *out,uint32_t *count,uint32_t size)
{
    if(!count||size!=sizeof(*out)){nt_SetLastError(NT_ERROR_INVALID_PARAMETER);return UINT32_MAX;}
    if(!nt_runtime_desktop_active()){nt_SetLastError(NT_ERROR_NOT_SUPPORTED);return UINT32_MAX;}
    uint32_t needed=(unsigned)registration[MOUSE].active+(unsigned)registration[KEYBOARD].active;
    if(!out){*count=needed;return 0;}
    if(*count<needed){*count=needed;nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);return UINT32_MAX;}
    unsigned n=0;
    for(unsigned i=0;i<2;i++)if(registration[i].active)out[n++]=(struct nt_raw_input_device){
        1,i==MOUSE?2:6,registration[i].no_legacy?NO_LEGACY:0,registration[i].target};
    *count=n;return n;
}
struct raw_device_info {uint32_t size,type;uint32_t fields[6];};
_Static_assert(sizeof(struct raw_device_info)==32,"RID_DEVICE_INFO");
static uint32_t raw_info(uintptr_t handle,uint32_t cmd,void *out,uint32_t *size,bool wide)
{
    if(!size||!nt_runtime_desktop_active()){nt_SetLastError(NT_ERROR_INVALID_PARAMETER);return UINT32_MAX;}
    if(handle!=0x7b100000&&handle!=0x7b100001){nt_SetLastError(NT_ERROR_INVALID_HANDLE);return UINT32_MAX;}
    unsigned type=(unsigned)(handle-0x7b100000);
    if(cmd==0x20000007u){ /* RIDI_DEVICENAME, character count */
        const char *name=type==MOUSE?"NTNative:SDL:SystemMouse":"NTNative:SDL:SystemKeyboard";
        uint32_t n=(uint32_t)strlen(name)+1;
        if(!out){*size=n;return 0;}
        if(*size<n){*size=n;nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);return UINT32_MAX;}
        if(wide){uint16_t w[64];for(unsigned i=0;i<n;i++)w[i]=(uint8_t)name[i];memcpy(out,w,n*2u);}
        else memcpy(out,name,n);
        *size=n;return n-1;
    }
    if(cmd==0x2000000bu){ /* RIDI_DEVICEINFO */
        const uint32_t n=sizeof(struct raw_device_info);
        if(!out){*size=n;return 0;}
        if(*size<n){*size=n;nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);return UINT32_MAX;}
        uint32_t cb;memcpy(&cb,out,4);
        if(cb!=n){nt_SetLastError(NT_ERROR_INVALID_PARAMETER);return UINT32_MAX;}
        struct raw_device_info info={.size=n,.type=type};
        if(type==MOUSE){info.fields[1]=5;info.fields[3]=1;}
        else {info.fields[0]=4;info.fields[3]=12;info.fields[4]=3;info.fields[5]=101;}
        memcpy(out,&info,n);*size=n;return n;
    }
    nt_SetLastError(NT_ERROR_NOT_SUPPORTED);return UINT32_MAX;
}
uint32_t NT_MS_ABI nt_GetRawInputDeviceInfoA(uintptr_t h,uint32_t cmd,void *out,uint32_t *size)
{return raw_info(h,cmd,out,size,false);}
uint32_t NT_MS_ABI nt_GetRawInputDeviceInfoW(uintptr_t h,uint32_t cmd,void *out,uint32_t *size)
{return raw_info(h,cmd,out,size,true);}
