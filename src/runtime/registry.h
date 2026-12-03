/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_REGISTRY_H
#define NTNATIVE_REGISTRY_H
#include "compat.h"

int32_t NT_MS_ABI nt_RegOpenKeyExW(uintptr_t base, const uint16_t *subkey, uint32_t options,
                                   uint32_t access, uintptr_t *result);
int32_t NT_MS_ABI nt_RegQueryValueExW(uintptr_t key, const uint16_t *name, uint32_t *reserved,
                                      uint32_t *type, unsigned char *data, uint32_t *size);
int32_t NT_MS_ABI nt_RegCloseKey(uintptr_t key);
int32_t NT_MS_ABI nt_RegCreateKeyExW(uintptr_t base,const uint16_t *subkey,uint32_t reserved,
    uint16_t *class_name,uint32_t options,uint32_t access,const void *security,uintptr_t *result,uint32_t *disposition);
int32_t NT_MS_ABI nt_RegSetValueExW(uintptr_t handle,const uint16_t *name,uint32_t reserved,
    uint32_t type,const unsigned char *data,uint32_t size);
int32_t NT_MS_ABI nt_RegDeleteValueW(uintptr_t handle,const uint16_t *name);
int32_t NT_MS_ABI nt_RegDeleteKeyW(uintptr_t base,const uint16_t *subkey);
int32_t NT_MS_ABI nt_RegDeleteKeyA(uintptr_t base,const char *subkey);
int32_t NT_MS_ABI nt_RegEnumKeyExW(uintptr_t handle,uint32_t index,uint16_t *name,uint32_t *size,
    uint32_t *reserved,uint16_t *class_name,uint32_t *class_size,struct nt_file_time *last_write);
int32_t NT_MS_ABI nt_RegEnumValueW(uintptr_t handle,uint32_t index,uint16_t *name,uint32_t *name_size,
    uint32_t *reserved,uint32_t *type,unsigned char *data,uint32_t *size);
int32_t NT_MS_ABI nt_RegOpenKeyExA(uintptr_t base,const char *subkey,uint32_t options,
    uint32_t access,uintptr_t *result);
int32_t NT_MS_ABI nt_RegCreateKeyExA(uintptr_t base,const char *subkey,uint32_t reserved,
    char *class_name,uint32_t options,uint32_t access,const void *security,uintptr_t *result,uint32_t *disposition);
int32_t NT_MS_ABI nt_RegSetValueExA(uintptr_t handle,const char *name,uint32_t reserved,
    uint32_t type,const unsigned char *data,uint32_t size);
int32_t NT_MS_ABI nt_RegQueryValueExA(uintptr_t handle,const char *name,uint32_t *reserved,
    uint32_t *type,unsigned char *data,uint32_t *size);
int32_t NT_MS_ABI nt_RegDeleteValueA(uintptr_t handle,const char *name);
int32_t NT_MS_ABI nt_RegEnumKeyExA(uintptr_t handle,uint32_t index,char *name,uint32_t *size,
    uint32_t *reserved,char *class_name,uint32_t *class_size,struct nt_file_time *last_write);
int32_t NT_MS_ABI nt_RegEnumValueA(uintptr_t handle,uint32_t index,char *name,uint32_t *name_size,
    uint32_t *reserved,uint32_t *type,unsigned char *data,uint32_t *size);
int32_t NT_MS_ABI nt_RegFlushKey(uintptr_t handle);
int32_t NT_MS_ABI nt_RegGetValueW(uintptr_t,const uint16_t *,const uint16_t *,uint32_t,uint32_t *,void *,uint32_t *);
int32_t NT_MS_ABI nt_RegGetValueA(uintptr_t,const char *,const char *,uint32_t,uint32_t *,void *,uint32_t *);
int32_t NT_MS_ABI nt_RegSetKeyValueW(uintptr_t,const uint16_t *,const uint16_t *,uint32_t,const void *,uint32_t);
int32_t NT_MS_ABI nt_RegSetKeyValueA(uintptr_t,const char *,const char *,uint32_t,const void *,uint32_t);
int32_t NT_MS_ABI nt_RegDeleteKeyValueW(uintptr_t,const uint16_t *,const uint16_t *);
int32_t NT_MS_ABI nt_RegDeleteKeyValueA(uintptr_t,const char *,const char *);
#endif
