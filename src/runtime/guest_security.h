/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_GUEST_SECURITY_H
#define NTNATIVE_GUEST_SECURITY_H
#include "compat.h"
#include <stdbool.h>
#include <stddef.h>
struct nt_guest_luid { uint32_t low; int32_t high; };
struct nt_guest_mapping { uint32_t read,write,execute,all; };
int32_t NT_MS_ABI nt_OpenProcessToken(uintptr_t,uint32_t,uintptr_t *);
int32_t NT_MS_ABI nt_GetTokenInformation(uintptr_t,uint32_t,void *,uint32_t,uint32_t *);
int32_t NT_MS_ABI nt_DuplicateToken(uintptr_t,uint32_t,uintptr_t *);
int32_t NT_MS_ABI nt_LookupPrivilegeValueW(const uint16_t *,const uint16_t *,struct nt_guest_luid *);
int32_t NT_MS_ABI nt_LookupPrivilegeValueA(const char *,const char *,struct nt_guest_luid *);
int32_t NT_MS_ABI nt_AccessCheck(const void *,uintptr_t,uint32_t,const struct nt_guest_mapping *,
                                void *,uint32_t *,uint32_t *,int32_t *);
int32_t NT_MS_ABI nt_ConvertStringSecurityDescriptorToSecurityDescriptorW(const uint16_t *,uint32_t,void **,uint32_t *);
bool nt_guest_token_close(uintptr_t);
bool nt_guest_token_get_flags(uintptr_t,uint32_t *);
size_t nt_guest_token_count(void);
#endif
