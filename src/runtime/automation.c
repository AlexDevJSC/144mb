/* SPDX-License-Identifier: MIT */
#include "automation.h"
#include <stdlib.h>
#include <pthread.h>
#include <limits.h>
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
    if(type&0x2000) return (type&~0x2fffu)==0 && (type&0xfffu)!=0;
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
    if(value->type&0x2000) {
        uint16_t element=0;
        if(value->value.pointer &&
           (nt_SafeArrayGetVartype(value->value.pointer,&element) || element!=(value->type&0xfff)))
            return HRESULT_CODE(0x80020008);
        int32_t result=nt_SafeArrayDestroy(value->value.pointer);
        if(result) return result;
    } else if(value->type==VT_BSTR) nt_SysFreeString(value->value.bstr);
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
    if(copy.type&0x2000) {
        uint16_t element=0;
        if(copy.value.pointer &&
           (nt_SafeArrayGetVartype(copy.value.pointer,&element) || element!=(copy.type&0xfff)))
            return HRESULT_CODE(0x80020008);
        struct nt_safe_array *array=NULL;
        int32_t hr=nt_SafeArrayCopy(copy.value.pointer,&array);
        if(hr) return hr;
        copy.value.pointer=array;
    } else if(copy.type==VT_BSTR && copy.value.bstr) {
        copy.value.bstr=bstr_allocate(source->value.bstr,nt_SysStringByteLen(source->value.bstr));
        if(!copy.value.bstr) return HRESULT_CODE(0x8007000e);
    }
    int32_t result=nt_VariantClear(destination);
    if(result) {
        if(copy.type&0x2000) (void)nt_SafeArrayDestroy(copy.value.pointer);
        else if(copy.type==VT_BSTR) nt_SysFreeString(copy.value.bstr);
        return result;
    }
    *destination=copy;
    return 0;
}


/* One-dimensional, owned arrays of native scalar values or BSTR. The
 * descriptor has the Windows AMD64 layout; a private record validates
 * ownership and dimensions before any destructive operation. */
struct array_record {
    struct array_record *next;
    struct nt_safe_array *array;
    void *data;
    uint16_t type,features;
    uint32_t bytes,count,locks;
    int32_t lower;
};
static struct array_record *arrays;
static pthread_mutex_t array_lock=PTHREAD_MUTEX_INITIALIZER;

static uint32_t array_element_bytes(uint16_t type)
{
    switch(type) {
    case 16:case 17:return 1;
    case 2:case 11:case 18:return 2;
    case 3:case 4:case 10:case 19:case 22:case 23:return 4;
    case 5:case 6:case 7:case 8:case 20:case 21:return 8;
    default:return 0;
    }
}

static struct array_record *array_find(struct nt_safe_array *a)
{
    for(struct array_record *r=arrays;r;r=r->next)
        if(r->array==a) {
            if(a->dimensions!=1 || a->features!=r->features ||
               a->element_bytes!=r->bytes || a->locks!=r->locks ||
               a->data!=r->data || a->bounds[0].elements!=r->count ||
               a->bounds[0].lower!=r->lower) return NULL;
            return r;
        }
    return NULL;
}

static struct array_record *array_new(uint16_t type,int32_t lower,uint32_t count,bool vector)
{
    uint32_t bytes=array_element_bytes(type);
    if(!bytes || count>BSTR_BYTES_MAX/bytes ||
       (int64_t)lower+count-1>INT32_MAX || (int64_t)lower+count-1<INT32_MIN)
        return NULL;
    struct array_record *r=calloc(1,sizeof(*r));
    if(!r) return NULL;
    r->array=calloc(1,sizeof(*r->array)+sizeof(struct nt_safe_bound));
    r->data=calloc(count?count:1,bytes);
    if(!r->array || !r->data) {free(r->array);free(r->data);free(r);return NULL;}
    r->type=type;r->bytes=bytes;r->lower=lower;r->count=count;
    r->features=(uint16_t)((type==VT_BSTR?0x100:0)|(vector?0x10:0));
    r->array->dimensions=1;
    r->array->features=r->features;
    r->array->element_bytes=bytes;
    r->array->data=r->data;
    r->array->bounds[0]=(struct nt_safe_bound){count,lower};
    r->next=arrays;arrays=r;
    return r;
}

static void array_delete(struct array_record *r)
{
    struct array_record **link=&arrays;
    while(*link!=r) link=&(*link)->next;
    *link=r->next;
    if(r->type==VT_BSTR) {
        uint16_t **strings=r->data;
        for(uint32_t i=0;i<r->count;++i) nt_SysFreeString(strings[i]);
    }
    free(r->data);free(r->array);free(r);
}

struct nt_safe_array *NT_MS_ABI nt_SafeArrayCreate(uint16_t type,uint32_t dims,const struct nt_safe_bound *bounds)
{
    if(dims!=1 || !bounds) return NULL;
    pthread_mutex_lock(&array_lock);
    struct array_record *r=array_new(type,bounds[0].lower,bounds[0].elements,false);
    struct nt_safe_array *out=r?r->array:NULL;
    pthread_mutex_unlock(&array_lock);
    return out;
}

struct nt_safe_array *NT_MS_ABI nt_SafeArrayCreateVector(uint16_t type,int32_t lower,uint32_t count)
{
    pthread_mutex_lock(&array_lock);
    struct array_record *r=array_new(type,lower,count,true);
    struct nt_safe_array *out=r?r->array:NULL;
    pthread_mutex_unlock(&array_lock);
    return out;
}

int32_t NT_MS_ABI nt_SafeArrayDestroy(struct nt_safe_array *a)
{
    if(!a) return 0;
    pthread_mutex_lock(&array_lock);
    struct array_record *r=array_find(a);
    int32_t hr=!r?HRESULT_CODE(0x80070057):r->locks?HRESULT_CODE(0x8002000d):0;
    if(!hr) array_delete(r);
    pthread_mutex_unlock(&array_lock);
    return hr;
}

int32_t NT_MS_ABI nt_SafeArrayCopy(struct nt_safe_array *a,struct nt_safe_array **out)
{
    if(!out) return HRESULT_CODE(0x80070057);
    *out=NULL;
    if(!a) return 0;
    pthread_mutex_lock(&array_lock);
    struct array_record *r=array_find(a);
    int32_t hr=r?0:HRESULT_CODE(0x80070057);
    struct array_record *copy=r?array_new(r->type,r->lower,r->count,(r->features&0x10)!=0):NULL;
    if(r && !copy) hr=HRESULT_CODE(0x8007000e);
    if(copy) {
        if(r->type==VT_BSTR) {
            uint16_t **src=r->data,**dst=copy->data;
            for(uint32_t i=0;i<r->count;++i)
                if(src[i] && !(dst[i]=bstr_allocate(src[i],nt_SysStringByteLen(src[i])))) {
                    hr=HRESULT_CODE(0x8007000e);break;
                }
        } else memcpy(copy->data,r->data,(size_t)r->bytes*r->count);
        if(hr) array_delete(copy);
        else *out=copy->array;
    }
    pthread_mutex_unlock(&array_lock);
    return hr;
}

uint32_t NT_MS_ABI nt_SafeArrayGetDim(struct nt_safe_array *a)
{
    pthread_mutex_lock(&array_lock);
    uint32_t result=array_find(a)?1:0;
    pthread_mutex_unlock(&array_lock);
    return result;
}
uint32_t NT_MS_ABI nt_SafeArrayGetElemsize(struct nt_safe_array *a)
{
    pthread_mutex_lock(&array_lock);
    struct array_record *r=array_find(a);
    uint32_t result=r?r->bytes:0;
    pthread_mutex_unlock(&array_lock);
    return result;
}
int32_t NT_MS_ABI nt_SafeArrayGetVartype(struct nt_safe_array *a,uint16_t *type)
{
    pthread_mutex_lock(&array_lock);
    struct array_record *r=array_find(a);
    int32_t hr=r && type?0:HRESULT_CODE(0x80070057);
    if(!hr) *type=r->type;
    pthread_mutex_unlock(&array_lock);
    return hr;
}
static int32_t array_bound(struct nt_safe_array *a,uint32_t dim,int32_t *out,bool upper)
{
    if(!out) return HRESULT_CODE(0x80070057);
    pthread_mutex_lock(&array_lock);
    struct array_record *r=array_find(a);
    int32_t hr=!r?HRESULT_CODE(0x80070057):dim!=1?HRESULT_CODE(0x8002000b):0;
    if(!hr) *out=upper?(int32_t)((int64_t)r->lower+r->count-1):r->lower;
    pthread_mutex_unlock(&array_lock);
    return hr;
}
int32_t NT_MS_ABI nt_SafeArrayGetLBound(struct nt_safe_array *a,uint32_t dim,int32_t *out)
{return array_bound(a,dim,out,false);}
int32_t NT_MS_ABI nt_SafeArrayGetUBound(struct nt_safe_array *a,uint32_t dim,int32_t *out)
{return array_bound(a,dim,out,true);}

static int32_t array_lock_change(struct nt_safe_array *a,bool lock,void **out)
{
    pthread_mutex_lock(&array_lock);
    struct array_record *r=array_find(a);
    int32_t hr=!r?HRESULT_CODE(0x80070057):
        (lock?r->locks==UINT32_MAX:r->locks==0)?HRESULT_CODE(0x8000ffff):0;
    if(!hr) {
        if(lock) ++r->locks; else --r->locks;
        a->locks=r->locks;
        if(out) *out=r->data;
    }
    pthread_mutex_unlock(&array_lock);
    return hr;
}
int32_t NT_MS_ABI nt_SafeArrayLock(struct nt_safe_array *a){return array_lock_change(a,true,NULL);}
int32_t NT_MS_ABI nt_SafeArrayUnlock(struct nt_safe_array *a){return array_lock_change(a,false,NULL);}
int32_t NT_MS_ABI nt_SafeArrayAccessData(struct nt_safe_array *a,void **out)
{
    if(!out) return HRESULT_CODE(0x80070057);
    *out=NULL;
    return array_lock_change(a,true,out);
}
int32_t NT_MS_ABI nt_SafeArrayUnaccessData(struct nt_safe_array *a){return nt_SafeArrayUnlock(a);}

static int32_t array_element(struct nt_safe_array *a,const int32_t *indices,void *value,bool put)
{
    if(!indices) return HRESULT_CODE(0x80070057);
    pthread_mutex_lock(&array_lock);
    struct array_record *r=array_find(a);
    int32_t hr=r?0:HRESULT_CODE(0x80070057);
    if(r) {
        int64_t index=(int64_t)*indices-r->lower;
        if(index<0 || index>=r->count) hr=HRESULT_CODE(0x8002000b);
        else if(!value && (!put || r->type!=VT_BSTR)) hr=HRESULT_CODE(0x80070057);
        else {
            unsigned char *element=(unsigned char*)r->data+(size_t)index*r->bytes;
            if(r->type==VT_BSTR) {
                uint16_t *src=put?value:*(uint16_t**)element;
                uint16_t *copy=src?bstr_allocate(src,nt_SysStringByteLen(src)):NULL;
                if(src && !copy) hr=HRESULT_CODE(0x8007000e);
                else if(put) {
                    nt_SysFreeString(*(uint16_t**)element);
                    *(uint16_t**)element=copy;
                } else *(uint16_t**)value=copy;
            } else if(put) memcpy(element,value,r->bytes);
            else memcpy(value,element,r->bytes);
        }
    }
    pthread_mutex_unlock(&array_lock);
    return hr;
}
int32_t NT_MS_ABI nt_SafeArrayGetElement(struct nt_safe_array *a,const int32_t *indices,void *out)
{return array_element(a,indices,out,false);}
int32_t NT_MS_ABI nt_SafeArrayPutElement(struct nt_safe_array *a,const int32_t *indices,void *value)
{return array_element(a,indices,value,true);}
