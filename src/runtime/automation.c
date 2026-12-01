/* SPDX-License-Identifier: MIT */
#include "automation.h"
#include <stdlib.h>
#include <string.h>

enum { BSTR_BYTES_MAX=16*1024*1024, VT_BSTR=8 };
#define HRESULT_CODE(x) ((int32_t)UINT32_C(x))

/* BSTR contains an exact byte length immediately before its data; embedded
 * NULs and odd-length binary strings are not scanned by length APIs.
 * Allocate with the native provider only. NULL has length zero. */
static uint16_t *bstr_allocate(const void *source,uint32_t bytes)
{
    if(bytes>BSTR_BYTES_MAX) return NULL;
    unsigned char *base=malloc((size_t)bytes+6);
    if(!base) return NULL;
    memcpy(base,&bytes,4);
    if(source) memcpy(base+4,source,bytes);
    else memset(base+4,0,bytes);
    base[4+bytes]=base[5+bytes]=0;
    return (uint16_t*)(base+4);
}

uint16_t *NT_MS_ABI nt_SysAllocStringLen(const uint16_t *text,uint32_t units)
{
    return units<=BSTR_BYTES_MAX/2?bstr_allocate(text,units*2):NULL;
}

uint16_t *NT_MS_ABI nt_SysAllocString(const uint16_t *text)
{
    if(!text) return NULL;
    size_t units=0;
    while(units<=BSTR_BYTES_MAX/2 && text[units]) ++units;
    return units<=BSTR_BYTES_MAX/2?nt_SysAllocStringLen(text,(uint32_t)units):NULL;
}

uint16_t *NT_MS_ABI nt_SysAllocStringByteLen(const char *text,uint32_t bytes)
{
    return bstr_allocate(text,bytes);
}

void NT_MS_ABI nt_SysFreeString(uint16_t *text)
{
    if(text) free((unsigned char*)text-4);
}

uint32_t NT_MS_ABI nt_SysStringByteLen(const uint16_t *text)
{
    uint32_t length=0;
    if(text) memcpy(&length,(const unsigned char*)text-4,4);
    return length;
}

uint32_t NT_MS_ABI nt_SysStringLen(const uint16_t *text)
{
    return nt_SysStringByteLen(text)/2;
}

int32_t NT_MS_ABI nt_SysReAllocStringLen(uint16_t **text,const uint16_t *source,uint32_t units)
{
    if(!text) return 0;
    uint16_t *replacement=nt_SysAllocStringLen(source,units);
    if(!replacement) return 0;
    nt_SysFreeString(*text);
    *text=replacement;
    return 1;
}

int32_t NT_MS_ABI nt_SysReAllocString(uint16_t **text,const uint16_t *source)
{
    if(!text) return 0;
    uint16_t *replacement=source?nt_SysAllocString(source):NULL;
    if(source && !replacement) return 0;
    nt_SysFreeString(*text);
    *text=replacement;
    return 1;
}

void NT_MS_ABI nt_VariantInit(struct nt_variant *value)
{
    if(value) memset(value,0,sizeof(*value));
}

/* The scalar/decimal and BSTR subset is genuinely copied and freed.
 * Do not release guest IUnknown vtables or pretend SAFEARRAY marshalling
 * is implemented. Unsupported valid types fail without modifying state. */
static bool variant_supported(uint16_t type)
{
    switch(type) {
    case 0:case 1:case 2:case 3:case 4:case 5:case 6:case 7:
    case 8:case 10:case 11:case 14:case 16:case 17:case 18:case 19:
    case 20:case 21:case 22:case 23:return true;
    default:return false;
    }
}

int32_t NT_MS_ABI nt_VariantClear(struct nt_variant *value)
{
    if(!value) return HRESULT_CODE(0x80070057);
    if(!variant_supported(value->type)) return HRESULT_CODE(0x80004001);
    if(value->type==VT_BSTR) nt_SysFreeString(value->value.bstr);
    nt_VariantInit(value);
    return 0;
}

int32_t NT_MS_ABI nt_VariantCopy(struct nt_variant *destination,const struct nt_variant *source)
{
    if(!source || !destination) return HRESULT_CODE(0x80070057);
    if(!variant_supported(source->type) || !variant_supported(destination->type))
        return HRESULT_CODE(0x80004001);
    if(destination==source) return 0;
    struct nt_variant copy=*source;
    if(copy.type==VT_BSTR && copy.value.bstr) {
        copy.value.bstr=bstr_allocate(source->value.bstr,nt_SysStringByteLen(source->value.bstr));
        if(!copy.value.bstr) return HRESULT_CODE(0x8007000e);
    }
    int32_t result=nt_VariantClear(destination);
    if(result) {
        if(copy.type==VT_BSTR) nt_SysFreeString(copy.value.bstr);
        return result;
    }
    *destination=copy;
    return 0;
}
