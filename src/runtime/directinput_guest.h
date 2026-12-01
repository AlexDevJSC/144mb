/* SPDX-License-Identifier: MIT */
#ifndef NT_DIRECTINPUT_GUEST_H
#define NT_DIRECTINPUT_GUEST_H
#include "ntnative/runtime.h"
#include <stdbool.h>
#include <stdint.h>
int32_t NT_MS_ABI nt_DirectInput8Create(uintptr_t,uint32_t,const void *,void **,void *);
unsigned nt_runtime_input_scan(unsigned scan);
void nt_runtime_dinput_key(unsigned scan,bool down);
void nt_runtime_dinput_motion(int32_t x,int32_t y,int32_t z);
void nt_runtime_dinput_button(unsigned button,bool down);
void nt_runtime_dinput_clear(void);
void nt_runtime_dinput_pump(void);
void nt_runtime_close_dinput(void);
#endif
