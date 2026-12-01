/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_AUTOMATION_H
#define NTNATIVE_AUTOMATION_H
#include "compat.h"
#include <stddef.h>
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

struct nt_safe_bound { uint32_t elements; int32_t lower; };
struct nt_safe_array {
    uint16_t dimensions,features;
    uint32_t element_bytes,locks;
    void *data;
    struct nt_safe_bound bounds[];
};
_Static_assert(offsetof(struct nt_safe_array,data)==16,"SAFEARRAY AMD64 data");
_Static_assert(offsetof(struct nt_safe_array,bounds)==24,"SAFEARRAY AMD64 bounds");
struct nt_safe_array *NT_MS_ABI nt_SafeArrayCreate(uint16_t type,uint32_t dimensions,const struct nt_safe_bound *bounds);
struct nt_safe_array *NT_MS_ABI nt_SafeArrayCreateVector(uint16_t type,int32_t lower,uint32_t elements);
int32_t NT_MS_ABI nt_SafeArrayDestroy(struct nt_safe_array *array);
int32_t NT_MS_ABI nt_SafeArrayCopy(struct nt_safe_array *array,struct nt_safe_array **out);
uint32_t NT_MS_ABI nt_SafeArrayGetDim(struct nt_safe_array *array);
uint32_t NT_MS_ABI nt_SafeArrayGetElemsize(struct nt_safe_array *array);
int32_t NT_MS_ABI nt_SafeArrayGetVartype(struct nt_safe_array *array,uint16_t *type);
int32_t NT_MS_ABI nt_SafeArrayGetLBound(struct nt_safe_array *array,uint32_t dimension,int32_t *out);
int32_t NT_MS_ABI nt_SafeArrayGetUBound(struct nt_safe_array *array,uint32_t dimension,int32_t *out);
int32_t NT_MS_ABI nt_SafeArrayLock(struct nt_safe_array *array);
int32_t NT_MS_ABI nt_SafeArrayUnlock(struct nt_safe_array *array);
int32_t NT_MS_ABI nt_SafeArrayAccessData(struct nt_safe_array *array,void **out);
int32_t NT_MS_ABI nt_SafeArrayUnaccessData(struct nt_safe_array *array);
int32_t NT_MS_ABI nt_SafeArrayGetElement(struct nt_safe_array *array,const int32_t *indices,void *out);
int32_t NT_MS_ABI nt_SafeArrayPutElement(struct nt_safe_array *array,const int32_t *indices,void *value);

#endif
