/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "registry.h"
#include "winbase.h"
#include "winfile.h"
#include "fs4_remote.h"
#include <strings.h>
#include <sys/random.h>
#include <sys/file.h>

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { MAX_KEYS = 128, MAX_VALUE = 64 * 1024, REG_NONE = 0, REG_SZ = 1, REG_EXPAND_SZ = 2, REG_BINARY = 3, REG_DWORD = 4, REG_DWORD_BIG_ENDIAN = 5, REG_MULTI_SZ = 7, REG_QWORD = 11 };
struct key { uintptr_t handle; char *path; uint32_t access; };
static struct key keys[MAX_KEYS];
static uintptr_t next_handle = 0x7a000001;
static pthread_mutex_t registry_lock = PTHREAD_MUTEX_INITIALIZER;
/* Canonical multi-string: UTF-16LE, no empty interior element, two final
 * NUL units (including the empty list). Validate surrogate pairs too. */
static bool registry_multi_valid(const unsigned char *data,uint32_t bytes)
{
    if(!data || bytes<4 || bytes%2) return false;
    size_t units=bytes/2;
    uint16_t last=1;
    for(size_t i=0;i<units;++i) {
        uint16_t ch;
        memcpy(&ch,data+i*2,2);
        if(!ch && !last && i!=units-1) return false;
        if(ch>=0xd800 && ch<=0xdbff) {
            uint16_t next;
            if(++i>=units) return false;
            memcpy(&next,data+i*2,2);
            if(next<0xdc00 || next>0xdfff) return false;
            ch=next;
        } else if(ch>=0xdc00 && ch<=0xdfff) return false;
        last=ch;
    }
    return data[bytes-1]==0 && data[bytes-2]==0 &&
           data[bytes-3]==0 && data[bytes-4]==0 &&
           (units==2 || data[0] || data[1]);
}
static const char *registry_suffix(uint32_t type);
static bool registry_subpath(const char *s);
static bool registry_leaf(const uint16_t *name,char leaf[512]);
static int32_t registry_guard(const char *key,int operation,int *fd);
static int32_t registry_find_type(const char *key,const char *leaf,uint32_t *kind);

static const char *predefined(uintptr_t handle)
{
    if (handle == UINT32_C(0x80000001) || handle == (uintptr_t)(int32_t)UINT32_C(0x80000001))
        return "C:\\Registry\\HKCU";
    if (handle == UINT32_C(0x80000002) || handle == (uintptr_t)(int32_t)UINT32_C(0x80000002))
        return "C:\\Registry\\HKLM";
    return NULL;
}

static struct key *find_key(uintptr_t handle)
{
    for (size_t i = 0; i < MAX_KEYS; ++i) {
        if (keys[i].handle == handle)
            return &keys[i];
    }
    return NULL;
}

static int32_t copy_key(uintptr_t handle, uint32_t access, char path[PATH_MAX])
{
    const char *root = predefined(handle);
    if (root != NULL) {
        if ((access & 6u) && strcmp(root,"C:\\Registry\\HKLM")==0)
            return NT_ERROR_ACCESS_DENIED;
        strcpy(path, root);
        return NT_ERROR_SUCCESS;
    }
    pthread_mutex_lock(&registry_lock);
    const struct key *key = handle != 0 ? find_key(handle) : NULL;
    int32_t status = key == NULL ? NT_ERROR_INVALID_HANDLE :
                     (access & ~key->access) != 0 ? NT_ERROR_ACCESS_DENIED : NT_ERROR_SUCCESS;
    if (status == NT_ERROR_SUCCESS)
        strcpy(path, key->path);
    pthread_mutex_unlock(&registry_lock);
    return status;
}

int32_t NT_MS_ABI nt_RegOpenKeyExW(uintptr_t base, const uint16_t *subkey, uint32_t options,
                                   uint32_t access, uintptr_t *result)
{
    if (result == NULL || options != 0)
        return NT_ERROR_INVALID_PARAMETER;
    if (nt_fs4_remote_mode()) return NT_ERROR_NOT_SUPPORTED;
    /* HKCU read/write subset; HKLM is read-only. WOW64 view flags are not separate. */
    const uint32_t allowed = 0x2031f;
    if ((access & ~allowed) != 0 || (access & 0x300) == 0x300)
        return NT_ERROR_ACCESS_DENIED;
    const uint32_t effective = access & ~0x300u;
    char path[PATH_MAX], canonical[PATH_MAX];
    const int32_t status = copy_key(base, effective, path);
    if (status != NT_ERROR_SUCCESS)
        return status;
    if (subkey != NULL && *subkey != 0) {
        const size_t prefix = strlen(path);
        if (prefix >= sizeof(path) - 2)
            return NT_ERROR_INVALID_NAME;
        path[prefix] = '\\';
        if (nt_runtime_wide_length(subkey, PATH_MAX) == PATH_MAX ||
            nt_WideCharToMultiByte(65001, 0x80, subkey, -1, path + prefix + 1,
                                   (int32_t)(PATH_MAX - prefix - 1), NULL, NULL) == 0)
            return NT_ERROR_INVALID_PARAMETER;
        if (!registry_subpath(path+prefix+1)) return NT_ERROR_INVALID_NAME;
    } else if (predefined(base) != NULL) {
        *result = base;
        return NT_ERROR_SUCCESS;
    }
    /* Serialize local directory admission with RegDeleteKey. Do not
     * publish a path-only handle after the deletion has committed. */
    pthread_mutex_lock(&registry_lock);
    const int directory = nt_runtime_open_guest_directory(path, canonical, sizeof(canonical));
    if (directory < 0) {
        const int error=errno;
        pthread_mutex_unlock(&registry_lock);
        return error == ENOENT || error == ENOTDIR ? NT_ERROR_FILE_NOT_FOUND : NT_ERROR_ACCESS_DENIED;
    }
    close(directory);
    char *name = strdup(canonical);
    if (name == NULL) {
        pthread_mutex_unlock(&registry_lock);
        return NT_ERROR_NOT_ENOUGH_MEMORY;
    }
    struct key *entry = find_key(0);
    const bool ok = entry != NULL && next_handle != UINTPTR_MAX;
    if (ok) {
        *entry = (struct key){next_handle++, name, effective};
        *result = entry->handle;
    }
    pthread_mutex_unlock(&registry_lock);
    if (!ok)
        free(name);
    return ok ? NT_ERROR_SUCCESS : NT_ERROR_NOT_ENOUGH_MEMORY;
}

int32_t NT_MS_ABI nt_RegCloseKey(uintptr_t handle)
{
    if (predefined(handle) != NULL)
        return NT_ERROR_SUCCESS;
    pthread_mutex_lock(&registry_lock);
    struct key *entry = handle != 0 ? find_key(handle) : NULL;
    if (entry != NULL) {
        free(entry->path);
        *entry = (struct key){0};
    }
    pthread_mutex_unlock(&registry_lock);
    return entry != NULL ? NT_ERROR_SUCCESS : NT_ERROR_INVALID_HANDLE;
}

static int read_value(const char *path, unsigned char content[MAX_VALUE + 1], uint32_t *length)
{
    uint16_t wide[PATH_MAX];
    if (!nt_MultiByteToWideChar(65001,8,path,-1,wide,PATH_MAX))
        return NT_ERROR_INVALID_NAME;
    uintptr_t handle=nt_CreateFileW(wide,0x80000000u,7,NULL,3,0x80,0);
    if(handle==UINTPTR_MAX) return (int)nt_GetLastError();
    uint32_t total=0; int error=0;
    while(total<MAX_VALUE+1) {
        uint32_t got=0;
        if(!nt_ReadFile(handle,content+total,MAX_VALUE+1-total,&got,NULL)) {
            error=(int)nt_GetLastError(); break;
        }
        if(!got) break;
        total+=got;
    }
    if(!nt_CloseHandle(handle) && !error) error=(int)nt_GetLastError();
    if(total>MAX_VALUE) return NT_ERROR_NOT_SUPPORTED;
    content[total]=0; *length=total;
    return error;
}

static int32_t registry_query_value(uintptr_t handle, const uint16_t *name, uint32_t *reserved,
                                      uint32_t *type, unsigned char *data, uint32_t *size)
{
    if (reserved != NULL || (data != NULL && size == NULL))
        return NT_ERROR_INVALID_PARAMETER;
    char path[PATH_MAX], leaf[512] = "";
    const int32_t status = copy_key(handle, 1, path);
    if (status != NT_ERROR_SUCCESS)
        return status;
    if (!registry_leaf(name,leaf)) return NT_ERROR_INVALID_NAME;
    uint32_t length=0,kind=0;
    int32_t error=registry_find_type(path,leaf,&kind);
    if(error) return error;
    if(kind==UINT32_MAX) return NT_ERROR_FILE_NOT_FOUND;
    const char *suffix=registry_suffix(kind);
    char filename[PATH_MAX];
    int written=snprintf(filename,sizeof(filename),"%s\\%s%s",path,leaf,suffix);
    if(written<0 || (size_t)written>=sizeof(filename)) return NT_ERROR_INVALID_NAME;
    unsigned char *content=malloc(MAX_VALUE+1);
    if(!content) return NT_ERROR_NOT_ENOUGH_MEMORY;
    error=read_value(filename,content,&length);
    if(error) {free(content);return error;}
    uint16_t *wide = NULL;
    uint32_t number;
    const void *bytes = content;
    if (kind == REG_SZ || kind == REG_EXPAND_SZ) {
        const int32_t units = nt_MultiByteToWideChar(65001, 8, (const char *)content, (int32_t)length + 1, NULL, 0);
        if (units <= 0 || memchr(content, '\0', length) != NULL) {
            free(content);
            return 13; /* ERROR_INVALID_DATA */
        }
        length = (uint32_t)units * sizeof(*wide);
        wide = malloc(length);
        if (wide == NULL) {
            free(content);
            return NT_ERROR_NOT_ENOUGH_MEMORY;
        }
        nt_MultiByteToWideChar(65001, 8, (const char *)content, -1, wide, units);
        bytes = wide;
    } else if (kind == REG_DWORD) {
        const char *start = (const char *)content + strspn((const char *)content, " \t");
        char *end;
        errno = 0;
        const unsigned long value = strtoul(start, &end, 0);
        if (*start == '-' || start == end || errno != 0 || value > UINT32_MAX ||
            end[strspn(end, " \t\r\n")] != 0 || memchr(content, '\0', length) != NULL) {
            free(content);
            return 13;
        }
        number = (uint32_t)value;
        length = sizeof(number);
        bytes = &number;
    }
    if ((kind==REG_DWORD_BIG_ENDIAN && length!=4) ||
        (kind==REG_MULTI_SZ && !registry_multi_valid(content,length))) { free(wide); free(content); return 13; }
    if (kind == REG_QWORD && length != 8) { free(wide); free(content); return 13; }
    const bool fits = data == NULL || *size >= length;
    if (size != NULL)
        *size = length;
    if (type != NULL)
        *type = kind;
    if (data != NULL && fits)
        memcpy(data, bytes, length);
    free(wide);
    free(content);
    return fits ? NT_ERROR_SUCCESS : 234; /* ERROR_MORE_DATA */
}

#include "registry_mutation.inc"

int32_t NT_MS_ABI nt_RegQueryValueExW(uintptr_t handle,const uint16_t *name,uint32_t *reserved,
    uint32_t *type,unsigned char *data,uint32_t *size)
{
    if(reserved || (data && !size)) return NT_ERROR_INVALID_PARAMETER;
    if(nt_fs4_remote_mode()) return NT_ERROR_NOT_SUPPORTED;
    char path[PATH_MAX]; int guard=-1;
    int32_t status=copy_key(handle,1,path);
    if(status) return status;
    status=registry_guard(path,LOCK_SH,&guard);
    if(status) return status;
    status=registry_query_value(handle,name,reserved,type,data,size);
    close(guard);
    return status;
}

/* M5-04: ANSI entry points over the same Unicode key/handle authority.
 * The current ACP is supplied by the existing NLS runtime; never Linux
 * locale. No additional persistence backend or elevated access. */
static bool registry_ansi_name(const char *s, uint16_t *wide, size_t capacity)
{
    if (!s) { wide[0]=0; return true; }
    size_t n=strnlen(s,capacity);
    return n<capacity && nt_MultiByteToWideChar(0,0,s,(int32_t)n+1,wide,(int32_t)capacity)>0;
}

int32_t NT_MS_ABI nt_RegOpenKeyExA(uintptr_t base,const char *subkey,uint32_t options,
                                   uint32_t access,uintptr_t *result)
{
    uint16_t wide[PATH_MAX];
    if(!registry_ansi_name(subkey,wide,PATH_MAX)) return NT_ERROR_INVALID_NAME;
    return nt_RegOpenKeyExW(base,subkey?wide:NULL,options,access,result);
}

int32_t NT_MS_ABI nt_RegCreateKeyExA(uintptr_t base,const char *subkey,uint32_t reserved,
    char *class_name,uint32_t options,uint32_t access,const void *security,
    uintptr_t *result,uint32_t *disposition)
{
    if(class_name && *class_name) return NT_ERROR_INVALID_PARAMETER;
    uint16_t wide[PATH_MAX];
    if(!registry_ansi_name(subkey,wide,PATH_MAX)) return NT_ERROR_INVALID_NAME;
    return nt_RegCreateKeyExW(base,subkey?wide:NULL,reserved,NULL,options,access,security,result,disposition);
}

int32_t NT_MS_ABI nt_RegSetValueExA(uintptr_t handle,const char *name,uint32_t reserved,
                                    uint32_t type,const unsigned char *data,uint32_t size)
{
    uint16_t wide[512];
    if(!registry_ansi_name(name,wide,512)) return NT_ERROR_INVALID_NAME;
    if(type!=REG_SZ && type!=REG_EXPAND_SZ && type!=REG_MULTI_SZ) return nt_RegSetValueExW(handle,name?wide:NULL,reserved,type,data,size);
    if(reserved || !data || !size || size>MAX_VALUE/2 ||
       (type!=REG_SZ && data[size-1]) ||
       (type!=REG_MULTI_SZ && memchr(data,0,size-1))) return NT_ERROR_INVALID_PARAMETER;
    uint16_t *converted=malloc((size_t)size*sizeof(*converted));
    if(!converted) return NT_ERROR_NOT_ENOUGH_MEMORY;
    int32_t units=nt_MultiByteToWideChar(0,0,(const char*)data,(int32_t)size,converted,(int32_t)size);
    int32_t status=units>0 ? nt_RegSetValueExW(handle,name?wide:NULL,0,type,
                   (const unsigned char*)converted,(uint32_t)units*2) : NT_ERROR_INVALID_PARAMETER;
    free(converted);
    return status;
}

static int32_t registry_query_ansi(uintptr_t handle,const uint16_t *name,
                                  uint32_t *type,unsigned char *data,uint32_t *size)
{
    if(data && !size) return NT_ERROR_INVALID_PARAMETER;
    /* The legacy hive admits at most MAX_VALUE UTF-8 bytes; a Unicode
     * query can expand to twice that size plus a UTF-16 terminator.
     * Read once under the same W guard; never combine two value versions. */
    uint32_t length=2u*(MAX_VALUE+1u), kind=0;
    unsigned char *value=malloc(length);
    if(!value) return NT_ERROR_NOT_ENOUGH_MEMORY;
    int32_t status=nt_RegQueryValueExW(handle,name,NULL,&kind,value,&length);
    if(status) {free(value);return status;}
    char *ansi=NULL;
    const unsigned char *bytes=value;
    if(kind==REG_SZ || kind==REG_EXPAND_SZ || kind==REG_MULTI_SZ) {
        int32_t n=nt_WideCharToMultiByte(0,0,(const uint16_t*)value,(int32_t)(length/2),NULL,0,NULL,NULL);
        if(n<=0) {free(value);return 13;}
        ansi=malloc((size_t)n);
        if(!ansi) {free(value);return NT_ERROR_NOT_ENOUGH_MEMORY;}
        if(nt_WideCharToMultiByte(0,0,(const uint16_t*)value,(int32_t)(length/2),ansi,n,NULL,NULL)!=n) {
            free(ansi);free(value);return 13;
        }
        bytes=(const unsigned char*)ansi;
        length=(uint32_t)n;
    }
    const bool fits=!data || *size>=length;
    if(size) *size=length;
    if(type) *type=kind;
    if(data && fits && length) memcpy(data,bytes,length);
    free(ansi);free(value);
    return fits?0:234;
}

int32_t NT_MS_ABI nt_RegQueryValueExA(uintptr_t handle,const char *name,uint32_t *reserved,
                                    uint32_t *type,unsigned char *data,uint32_t *size)
{
    uint16_t wide[512];
    if(reserved || (data && !size)) return NT_ERROR_INVALID_PARAMETER;
    if(!registry_ansi_name(name,wide,512)) return NT_ERROR_INVALID_NAME;
    return registry_query_ansi(handle,name?wide:NULL,type,data,size);
}

int32_t NT_MS_ABI nt_RegDeleteKeyA(uintptr_t base,const char *subkey)
{
    uint16_t wide[PATH_MAX];
    if(!subkey || !*subkey) return NT_ERROR_INVALID_PARAMETER;
    if(!registry_ansi_name(subkey,wide,PATH_MAX)) return NT_ERROR_INVALID_NAME;
    return nt_RegDeleteKeyW(base,wide);
}

int32_t NT_MS_ABI nt_RegDeleteValueA(uintptr_t handle,const char *name)
{
    uint16_t wide[512];
    if(!registry_ansi_name(name,wide,512)) return NT_ERROR_INVALID_NAME;
    return nt_RegDeleteValueW(handle,name?wide:NULL);
}

/* Both APIs share the same enumeration index and original Unicode name.
 * In particular, query values by the original name even if ANSI display
 * requires substitution for a character outside the code page. */
static int32_t registry_enum_ansi(uintptr_t handle,uint32_t index,bool keys_only,
    char *name,uint32_t *name_size,uint16_t wide[512],struct nt_file_time *last_write)
{
    if(!name || !name_size) return NT_ERROR_INVALID_PARAMETER;
    uint32_t count=512;
    struct nt_file_time time={0};
    int32_t status=registry_enum(handle,index,keys_only,wide,&count,last_write?&time:NULL);
    if(status) return status;
    int32_t n=nt_WideCharToMultiByte(0,0,wide,(int32_t)count+1,NULL,0,NULL,NULL);
    if(n<=0) return 13;
    uint32_t capacity=*name_size;
    *name_size=(uint32_t)n-1;
    if(capacity<(uint32_t)n) return 234;
    if(nt_WideCharToMultiByte(0,0,wide,(int32_t)count+1,name,n,NULL,NULL)!=n) return 13;
    if(last_write) *last_write=time;
    return 0;
}

int32_t NT_MS_ABI nt_RegEnumKeyExA(uintptr_t handle,uint32_t index,char *name,uint32_t *size,
    uint32_t *reserved,char *class_name,uint32_t *class_size,struct nt_file_time *last_write)
{
    if(reserved || (class_name && (!class_size || !*class_size))) return NT_ERROR_INVALID_PARAMETER;
    uint16_t wide[512];
    int32_t status=registry_enum_ansi(handle,index,true,name,size,wide,last_write);
    if(!status) {if(class_name) *class_name=0; if(class_size) *class_size=0;}
    return status;
}

int32_t NT_MS_ABI nt_RegEnumValueA(uintptr_t handle,uint32_t index,char *name,uint32_t *name_size,
    uint32_t *reserved,uint32_t *type,unsigned char *data,uint32_t *size)
{
    if(reserved || (data && !size)) return NT_ERROR_INVALID_PARAMETER;
    uint16_t wide[512];
    int32_t status=registry_enum_ansi(handle,index,false,name,name_size,wide,NULL);
    if(status) return status;
    return registry_query_ansi(handle,wide,type,data,size);
}

int32_t NT_MS_ABI nt_RegFlushKey(uintptr_t handle)
{
    if(nt_fs4_remote_mode()) return NT_ERROR_NOT_SUPPORTED;
    char path[PATH_MAX]; int guard=-1;
    int32_t status=copy_key(handle,1,path);
    if(status) return status;
    status=registry_guard(path,LOCK_EX,&guard);
    if(status) return status;
    int rc;
    do {rc=fsync(guard);} while(rc<0 && errno==EINTR);
    close(guard);
    return rc==0?0:NT_ERROR_GEN_FAILURE;
}

/* M7.3 value-level convenience contracts over the existing W/A hive.
 * No second value store; typed reads use a single guarded snapshot. */
static int32_t expand_registry_string(const uint16_t *src,uint16_t **out,uint32_t *bytes)
{
    const size_t limit=MAX_VALUE+1u;
    uint16_t *expanded=malloc(limit*2),*name=malloc(limit*2);
    if(!expanded||!name){free(expanded);free(name);return NT_ERROR_NOT_ENOUGH_MEMORY;}
    size_t i=0,n=0;
    int32_t status=0;
    while(src[i]){
        if(src[i]=='%'){
            size_t end=i+1;
            while(src[end]&&src[end]!='%')++end;
            if(src[end]=='%'&&end>i+1){
                size_t len=end-i-1;
                if(len>=limit){status=NT_ERROR_NOT_SUPPORTED;break;}
                memcpy(name,src+i+1,len*2);name[len]=0;
                nt_SetLastError(0);
                uint32_t got=nt_GetEnvironmentVariableW(name,expanded+n,(uint32_t)(limit-n));
                if(got>=limit-n){status=NT_ERROR_NOT_SUPPORTED;break;}
                if(got||nt_GetLastError()==0){
                    n+=got;i=end+1;continue;
                }
                if(nt_GetLastError()!=NT_ERROR_ENVVAR_NOT_FOUND){status=(int32_t)nt_GetLastError();break;}
                /* Missing variables survive unchanged, not host getenv. */
                size_t literal=end-i+1;
                if(literal>=limit-n){status=NT_ERROR_NOT_SUPPORTED;break;}
                memcpy(expanded+n,src+i,literal*2);n+=literal;i=end+1;continue;
            }
        }
        if(n+1>=limit){status=NT_ERROR_NOT_SUPPORTED;break;}
        expanded[n++]=src[i++];
    }
    free(name);
    if(status){free(expanded);return status;}
    expanded[n]=0;*out=expanded;*bytes=(uint32_t)((n+1)*2);return 0;
}
static uint32_t type_mask(uint32_t type)
{
    switch(type){
        case REG_NONE:return 1;case REG_SZ:return 2;case REG_EXPAND_SZ:return 4;
        case REG_BINARY:return 8;case REG_DWORD:return 16;
        case REG_MULTI_SZ:return 32;case REG_QWORD:return 64;
        default:return 0;
    }
}
static int32_t get_value(uintptr_t base,const uint16_t *subkey,const uint16_t *name,
    uint32_t flags,uint32_t *type,void *data,uint32_t *size,bool ansi)
{
    const uint32_t capacity=data&&size?*size:0;
    const uint32_t mask=flags&0xffffu;
    int32_t status=0;
    if(data&&!size)return NT_ERROR_INVALID_PARAMETER;
    if((flags&~0x3003ffffu)||(flags&0x30000u)==0x30000u||
       ((mask&4u)&&mask!=0xffffu&&!(flags&0x10000000u)))status=NT_ERROR_INVALID_PARAMETER;
    /* Existing hive has one view; do not pretend WOW64 separation. */
    if(!status&&(flags&0x30000u))status=NT_ERROR_NOT_SUPPORTED;
    uintptr_t key=base;bool opened=false;
    if(!status&&subkey&&*subkey){
        status=nt_RegOpenKeyExW(base,subkey,0,1,&key);opened=!status;
    }
    unsigned char *value=NULL;uint32_t length=2u*(MAX_VALUE+1u),kind=0;
    if(!status){
        value=malloc(length);
        if(!value)status=NT_ERROR_NOT_ENOUGH_MEMORY;
        else status=nt_RegQueryValueExW(key,name,NULL,&kind,value,&length);
    }
    if(opened)(void)nt_RegCloseKey(key);
    const bool plain_string=kind==REG_SZ;
    if(!status&&kind==REG_EXPAND_SZ&&!(flags&0x10000000u)){
        uint16_t *expanded=NULL;
        status=expand_registry_string((const uint16_t *)value,&expanded,&length);
        if(!status){free(value);value=(unsigned char *)expanded;kind=REG_SZ;}
    }
    if(!status&&ansi&&(kind==REG_SZ||kind==REG_EXPAND_SZ||kind==REG_MULTI_SZ)){
        int32_t n=nt_WideCharToMultiByte(0,0,(const uint16_t *)value,(int32_t)(length/2),NULL,0,NULL,NULL);
        if(n<=0)status=13;
        else{
            unsigned char *converted=malloc((size_t)n);
            if(!converted)status=NT_ERROR_NOT_ENOUGH_MEMORY;
            else if(nt_WideCharToMultiByte(0,0,(const uint16_t *)value,(int32_t)(length/2),(char *)converted,n,NULL,NULL)!=n){
                free(converted);status=13;
            }else{free(value);value=converted;length=(uint32_t)n;}
        }
    }
    if(!status){
        if(type)*type=kind;
        /* Plain REG_SZ size-only and insufficient-buffer results reserve
         * one extra code unit on build 26300; success reports actual bytes. */
        if(size)*size=length+(plain_string&&(!data||capacity<length)?(ansi?1u:2u):0u);
        if(!(mask&type_mask(kind)))status=1630;
        else if(kind==REG_BINARY&&((mask==24&&length>4)||(mask==72&&length>8)))status=1629;
        else if(data&&capacity<length)status=234;
        /* Fitting DWORD and binary payloads survive type/size restriction
         * errors. ZEROONFAILURE below overrides this for the whole capacity. */
        if(data&&capacity>=length&&length&&(!status||
           ((kind==REG_DWORD||kind==REG_BINARY)&&status==1630)||
           (kind==REG_BINARY&&status==1629)))
            memcpy(data,value,length);
    }
    if(status&&data&&(flags&0x20000000u)&&capacity)memset(data,0,capacity);
    free(value);return status;
}
int32_t NT_MS_ABI nt_RegGetValueW(uintptr_t key,const uint16_t *subkey,const uint16_t *name,
    uint32_t flags,uint32_t *type,void *data,uint32_t *size)
{return get_value(key,subkey,name,flags,type,data,size,false);}
int32_t NT_MS_ABI nt_RegGetValueA(uintptr_t key,const char *subkey,const char *name,
    uint32_t flags,uint32_t *type,void *data,uint32_t *size)
{
    uint16_t sub[PATH_MAX],wide[512];
    if(!registry_ansi_name(subkey,sub,PATH_MAX)||!registry_ansi_name(name,wide,512)){
        if(data&&size&&(flags&0x20000000u))memset(data,0,*size);
        return NT_ERROR_INVALID_NAME;
    }
    return get_value(key,subkey?sub:NULL,name?wide:NULL,flags,type,data,size,true);
}
int32_t NT_MS_ABI nt_RegSetKeyValueW(uintptr_t base,const uint16_t *subkey,const uint16_t *name,
    uint32_t type,const void *data,uint32_t size)
{
    uintptr_t key=base;bool opened=subkey&&*subkey;
    int32_t status=opened?nt_RegCreateKeyExW(base,subkey,0,NULL,0,2,NULL,&key,NULL):0;
    if(status)return status;
    status=nt_RegSetValueExW(key,name,0,type,data,size);
    if(opened)(void)nt_RegCloseKey(key);
    return status;
}
int32_t NT_MS_ABI nt_RegSetKeyValueA(uintptr_t base,const char *subkey,const char *name,
    uint32_t type,const void *data,uint32_t size)
{
    uintptr_t key=base;bool opened=subkey&&*subkey;
    int32_t status=opened?nt_RegCreateKeyExA(base,subkey,0,NULL,0,2,NULL,&key,NULL):0;
    if(status)return status;
    status=nt_RegSetValueExA(key,name,0,type,data,size);
    if(opened)(void)nt_RegCloseKey(key);
    return status;
}
int32_t NT_MS_ABI nt_RegDeleteKeyValueW(uintptr_t base,const uint16_t *subkey,const uint16_t *name)
{
    uintptr_t key=base;bool opened=subkey&&*subkey;
    int32_t status=opened?nt_RegOpenKeyExW(base,subkey,0,2,&key):0;
    if(status)return status;
    status=nt_RegDeleteValueW(key,name);
    if(opened)(void)nt_RegCloseKey(key);
    return status;
}
int32_t NT_MS_ABI nt_RegDeleteKeyValueA(uintptr_t base,const char *subkey,const char *name)
{
    uint16_t sub[PATH_MAX],wide[512];
    if(!registry_ansi_name(subkey,sub,PATH_MAX)||!registry_ansi_name(name,wide,512))return NT_ERROR_INVALID_NAME;
    return nt_RegDeleteKeyValueW(base,subkey?sub:NULL,name?wide:NULL);
}
