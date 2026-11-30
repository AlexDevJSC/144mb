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

enum { MAX_KEYS = 128, MAX_VALUE = 64 * 1024, REG_SZ = 1, REG_BINARY = 3, REG_DWORD = 4 };
struct key { uintptr_t handle; char *path; uint32_t access; };
static struct key keys[MAX_KEYS];
static uintptr_t next_handle = 0x7a000001;
static pthread_mutex_t registry_lock = PTHREAD_MUTEX_INITIALIZER;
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
    const int directory = nt_runtime_open_guest_directory(path, canonical, sizeof(canonical));
    if (directory < 0)
        return errno == ENOENT || errno == ENOTDIR ? NT_ERROR_FILE_NOT_FOUND : NT_ERROR_ACCESS_DENIED;
    close(directory);
    char *name = strdup(canonical);
    if (name == NULL)
        return NT_ERROR_NOT_ENOUGH_MEMORY;
    pthread_mutex_lock(&registry_lock);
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
    if(!kind) return NT_ERROR_FILE_NOT_FOUND;
    const char *suffix=kind==REG_SZ?".sz":kind==REG_DWORD?".dword":".bin";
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
    if (kind == REG_SZ) {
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
