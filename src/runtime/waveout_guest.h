/* SPDX-License-Identifier: MIT */
#ifndef NT_WAVEOUT_GUEST_H
#define NT_WAVEOUT_GUEST_H
#include "ntnative/runtime.h"
#include <stdint.h>
struct nt_wave_header {char *data;uint32_t length,recorded;uintptr_t user;uint32_t flags,loops;uintptr_t next,reserved;};
uint32_t NT_MS_ABI nt_waveOutGetNumDevs(void);
uint32_t NT_MS_ABI nt_waveOutOpen(uintptr_t *,uint32_t,const void *,uintptr_t,uintptr_t,uint32_t);
uint32_t NT_MS_ABI nt_waveOutPrepareHeader(uintptr_t,struct nt_wave_header *,uint32_t);
uint32_t NT_MS_ABI nt_waveOutUnprepareHeader(uintptr_t,struct nt_wave_header *,uint32_t);
uint32_t NT_MS_ABI nt_waveOutWrite(uintptr_t,struct nt_wave_header *,uint32_t);
uint32_t NT_MS_ABI nt_waveOutPause(uintptr_t);
uint32_t NT_MS_ABI nt_waveOutRestart(uintptr_t);
uint32_t NT_MS_ABI nt_waveOutReset(uintptr_t);
uint32_t NT_MS_ABI nt_waveOutClose(uintptr_t);
uint32_t NT_MS_ABI nt_waveOutGetPosition(uintptr_t,void *,uint32_t);
void nt_runtime_close_waveout(void);
#endif
