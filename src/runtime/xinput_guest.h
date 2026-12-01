/* SPDX-License-Identifier: MIT */
#ifndef NT_XINPUT_GUEST_H
#define NT_XINPUT_GUEST_H
#include "ntnative/runtime.h"
#include <stdint.h>
struct nt_xinput_pad {uint16_t buttons;uint8_t lt,rt;int16_t lx,ly,rx,ry;};
struct nt_xinput_state {uint32_t packet;struct nt_xinput_pad pad;};
struct nt_xinput_vibration {uint16_t left,right;};
struct nt_xinput_caps {uint8_t type,subtype;uint16_t flags;struct nt_xinput_pad pad;struct nt_xinput_vibration vibration;};
uint32_t NT_MS_ABI nt_XInputGetState(uint32_t,struct nt_xinput_state *);
uint32_t NT_MS_ABI nt_XInputSetState(uint32_t,const struct nt_xinput_vibration *);
uint32_t NT_MS_ABI nt_XInputGetCapabilities(uint32_t,uint32_t,struct nt_xinput_caps *);
struct nt_xinput_battery {uint8_t type,level;};
struct nt_xinput_keystroke {uint16_t key,unicode,flags;uint8_t user,hid;};
uint32_t NT_MS_ABI nt_XInputGetBatteryInformation(uint32_t,uint8_t,struct nt_xinput_battery *);
uint32_t NT_MS_ABI nt_XInputGetKeystroke(uint32_t,uint32_t,struct nt_xinput_keystroke *);
uint32_t NT_MS_ABI nt_XInputGetStateEx(uint32_t,struct nt_xinput_state *);
void NT_MS_ABI nt_XInputEnable(int32_t);
void nt_runtime_close_xinput(void);
#endif
