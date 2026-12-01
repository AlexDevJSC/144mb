/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_AUTOMATION_H
#define NTNATIVE_AUTOMATION_H
#include "compat.h"
struct nt_variant {
    uint16_t type, reserved[3];
    union { uint64_t scalar; void *pointer; uint16_t *bstr; unsigned char bytes[16]; } value;
};
_Static_assert(sizeof(struct nt_variant)==24,"VARIANT AMD64 ABI");
uint16_t *NT_MS_ABI nt_SysAllocString(const uint16_t *text);
uint16_t *NT_MS_ABI nt_SysAllocStringLen(const uint16_t *text,uint32_t units);
uint16_t *NT_MS_ABI nt_SysAllocStringByteLen(const char *text,uint32_t bytes);
void NT_MS_ABI nt_SysFreeString(uint16_t *text);
uint32_t NT_MS_ABI nt_SysStringLen(const uint16_t *text);
uint32_t NT_MS_ABI nt_SysStringByteLen(const uint16_t *text);
int32_t NT_MS_ABI nt_SysReAllocString(uint16_t **text,const uint16_t *source);
int32_t NT_MS_ABI nt_SysReAllocStringLen(uint16_t **text,const uint16_t *source,uint32_t units);
void NT_MS_ABI nt_VariantInit(struct nt_variant *value);
int32_t NT_MS_ABI nt_VariantClear(struct nt_variant *value);
int32_t NT_MS_ABI nt_VariantCopy(struct nt_variant *destination,const struct nt_variant *source);
#endif
