/* SPDX-License-Identifier: MIT */
#ifndef NT_XAUDIO_GUEST_H
#define NT_XAUDIO_GUEST_H
#include "ntnative/runtime.h"
#include <stdint.h>
int32_t NT_MS_ABI nt_XAudio28Create(void **,uint32_t,uint32_t);
int32_t NT_MS_ABI nt_XAudio29Create(void **,uint32_t,uint32_t);
int32_t NT_MS_ABI nt_XAudio28CreateWithVersionInfo(void **,uint32_t,uint32_t,uint32_t);
int32_t NT_MS_ABI nt_XAudio29CreateWithVersionInfo(void **,uint32_t,uint32_t,uint32_t);
int32_t NT_MS_ABI nt_CreateAudioVolumeMeter(void **out);
int32_t NT_MS_ABI nt_CreateAudioReverb(void **out);
void nt_runtime_close_xaudio(void);
#endif
