/* SPDX-License-Identifier: MIT */
/* Included by registry.c. All writes go through the existing Win32 file
 * layer; no host filesystem path or backing descriptor is opened here. */
static pthread_mutex_t registry_mutation_lock = PTHREAD_MUTEX_INITIALIZER;

static bool registry_component(const char *s, size_t n)
{
    if (!n || n > 240 || s[n-1] == '.' || s[n-1] == ' ' ||
        (n == 1 && s[0] == '.') || (n == 2 && !memcmp(s,"..",2))) return false;
    for (size_t i=0; i<n; ++i)
        if ((unsigned char)s[i] < 32 || strchr("\\/:*?\"<>|", s[i])) return false;
    return true;
}

static bool registry_subpath(const char *s)
{
    if (!*s) return true;
    for (;;) {
        const char *end = strchr(s,'\\');
        size_t n = end ? (size_t)(end-s) : strlen(s);
        if (!registry_component(s,n)) return false;
        if (!end) return true;
        s=end+1;
    }
}

static bool registry_wide(const char *path, uint16_t wide[PATH_MAX])
{
    return nt_MultiByteToWideChar(65001,8,path,-1,wide,PATH_MAX)>0;
}

static bool registry_leaf(const uint16_t *name, char leaf[512])
{
    leaf[0]=0;
    return !name || !*name || (nt_runtime_wide_length(name,512)<512 &&
        nt_WideCharToMultiByte(65001,0x80,name,-1,leaf,512,NULL,NULL)>0 &&
        registry_component(leaf,strlen(leaf)));
}

static const char *registry_suffix(uint32_t type)
{
    switch(type) { case REG_SZ:return ".sz"; case REG_DWORD:return ".dword";
    case REG_NONE:return ".none"; case REG_MULTI_SZ:return ".multi"; case REG_DWORD_BIG_ENDIAN:return ".dwordbe"; case REG_BINARY:return ".bin"; case REG_QWORD:return ".qword"; case REG_EXPAND_SZ:return ".expand"; default:return NULL; }
}

static bool registry_value_path(const char *key, const char *leaf, uint32_t type,
                                uint16_t wide[PATH_MAX])
{
    char path[PATH_MAX]; const char *suffix=registry_suffix(type);
    if (!suffix) return false;
    int n=snprintf(path,sizeof(path),"%s\\%s%s",key,leaf,suffix);
    return n>=0 && (size_t)n<sizeof(path) && registry_wide(path,wide);
}

/* Cooperative registry readers and writers across processes use the same
 * pinned key directory inode. Host provisioning remains offline-only. */
static int32_t registry_guard(const char *key,int operation,int *fd)
{
    char canonical[PATH_MAX];
    *fd=nt_runtime_open_guest_directory(key,canonical,sizeof(canonical));
    if(*fd<0) return errno==ENOENT || errno==ENOTDIR ? NT_ERROR_FILE_NOT_FOUND : NT_ERROR_ACCESS_DENIED;
    int rc;
    do {rc=flock(*fd,operation);} while(rc<0 && errno==EINTR);
    if(rc<0) {close(*fd);*fd=-1;return NT_ERROR_NOT_SUPPORTED;}
    return 0;
}

static int32_t registry_find_type(const char *key,const char *leaf,uint32_t *kind)
{
    static const uint32_t types[]={REG_NONE,REG_SZ,REG_DWORD,REG_BINARY,REG_QWORD,REG_EXPAND_SZ,REG_MULTI_SZ,REG_DWORD_BIG_ENDIAN};
    *kind=UINT32_MAX;
    for(size_t i=0;i<sizeof(types)/sizeof(types[0]);++i) {
        uint16_t wide[PATH_MAX];
        if (!registry_value_path(key,leaf,types[i],wide)) return NT_ERROR_INVALID_NAME;
        uint32_t a=nt_GetFileAttributesW(wide);
        if(a==UINT32_MAX) {
            uint32_t error=nt_GetLastError();
            if(error==2 || error==3) continue;
            return (int32_t)error;
        }
        if ((a & (0x10|0x400)) || *kind!=UINT32_MAX) return 13; /* corrupt/conflicting value */
        *kind=types[i];
    }
    return 0;
}

static int32_t registry_create_dirs(char *path, uint32_t *disposition)
{
    /* Only the private HKCU tree, never arbitrary DOS paths. */
    if (strncasecmp(path,"C:\\Registry\\HKCU",16)!=0 ||
        (path[16] && path[16]!='\\')) return NT_ERROR_ACCESS_DENIED;
    for (char *p=path+3;;++p) {
        if (*p!='\\' && *p) continue;
        char saved=*p; *p=0;
        uint16_t wide[PATH_MAX];
        bool converted=registry_wide(path,wide);
        bool made=converted && nt_CreateDirectoryW(wide,NULL);
        uint32_t err=converted ? nt_GetLastError():NT_ERROR_INVALID_NAME;
        if (!made && (err==NT_ERROR_ALREADY_EXISTS || err==NT_ERROR_FILE_EXISTS)) {
            uint32_t a=nt_GetFileAttributesW(wide);
            if(a!=UINT32_MAX && (a&0x10)) err=0;
        }
        *p=saved;
        if (!made && err) return (int32_t)err;
        if (!saved) { if(disposition) *disposition=made?1u:2u; return 0; }
    }
}

int32_t NT_MS_ABI nt_RegCreateKeyExW(uintptr_t base,const uint16_t *subkey,uint32_t reserved,
    uint16_t *class_name,uint32_t options,uint32_t access,const void *security,
    uintptr_t *result,uint32_t *disposition)
{
    if (!result || reserved || options || security || (class_name && *class_name)) return NT_ERROR_INVALID_PARAMETER;
    if (nt_fs4_remote_mode()) return NT_ERROR_NOT_SUPPORTED;
    if ((access & ~0x2031fu) || (access&0x300u)==0x300u) return NT_ERROR_ACCESS_DENIED;
    char path[PATH_MAX];
    int32_t status=copy_key(base,4u|(access&~0x300u),path);
    if(status) return status;
    if(subkey && *subkey) {
        size_t n=strlen(path);
        if(n>=sizeof(path)-2 || nt_runtime_wide_length(subkey,PATH_MAX)==PATH_MAX ||
            !nt_WideCharToMultiByte(65001,0x80,subkey,-1,path+n+1,(int32_t)(sizeof(path)-n-1),NULL,NULL) ||
            !registry_subpath(path+n+1)) return NT_ERROR_INVALID_NAME;
        path[n]='\\';
    }
    uint32_t disp=0;
    pthread_mutex_lock(&registry_mutation_lock);
    status=registry_create_dirs(path,&disp);
    if (!status) status=nt_RegOpenKeyExW(base,subkey,0,access,result);
    pthread_mutex_unlock(&registry_mutation_lock);
    if(!status && disposition) *disposition=disp;
    return status;
}

int32_t NT_MS_ABI nt_RegSetValueExW(uintptr_t handle,const uint16_t *name,uint32_t reserved,
                                    uint32_t type,const unsigned char *data,uint32_t size)
{
    if(reserved || (!data && size) || size>MAX_VALUE) return NT_ERROR_INVALID_PARAMETER;
    if(nt_fs4_remote_mode()) return NT_ERROR_NOT_SUPPORTED;
    if(!registry_suffix(type)) return NT_ERROR_NOT_SUPPORTED;
    char key[PATH_MAX],leaf[512];
    int32_t status=copy_key(handle,2,key);
    if(status) return status;
    if(!registry_leaf(name,leaf)) return NT_ERROR_INVALID_NAME;
    unsigned char *encoded=malloc(MAX_VALUE+1);
    if(!encoded) return NT_ERROR_NOT_ENOUGH_MEMORY;
    uint32_t length=size;
    if(type==REG_DWORD) {
        uint32_t v;
        if(size!=4) { free(encoded); return NT_ERROR_INVALID_PARAMETER; }
        memcpy(&v,data,4);
        int n=snprintf((char*)encoded,MAX_VALUE+1,"%u",(unsigned)v);
        if(n<0) {free(encoded);return NT_ERROR_INVALID_PARAMETER;}
        length=(uint32_t)n;
    } else if(type==REG_SZ || type==REG_EXPAND_SZ) {
        /* Build 26300 probe 1.1: REG_SZ without its final NUL is
         * accepted and read back terminated, even by QueryValueEx.
         * Retain the canonical UTF-8 hive and reject embedded NULs. */
        if(size<2 || size%2) {free(encoded);return NT_ERROR_INVALID_PARAMETER;}
        uint16_t *w=malloc((size_t)size+2);
        if(!w) {free(encoded);return NT_ERROR_NOT_ENOUGH_MEMORY;}
        memcpy(w,data,size);
        size_t units=size/2;
        size_t used=nt_runtime_wide_length(w,units);
        if((used<units && used!=units-1) || (used==units && type!=REG_SZ)) {
            free(w);free(encoded);return NT_ERROR_INVALID_PARAMETER;
        }
        w[units]=0;
        int n=nt_WideCharToMultiByte(65001,0x80,w,-1,(char*)encoded,MAX_VALUE+1,NULL,NULL);
        free(w);
        if(!n) {free(encoded);return NT_ERROR_INVALID_PARAMETER;}
        length=(uint32_t)n-1;
    } else if((type==REG_MULTI_SZ && !registry_multi_valid(data,size)) || (type==REG_DWORD_BIG_ENDIAN && size!=4)) {free(encoded);return NT_ERROR_INVALID_PARAMETER;}
    else if(type==REG_QWORD && size!=8) {free(encoded);return NT_ERROR_INVALID_PARAMETER;}
    else if(size) memcpy(encoded,data,size);
    uint16_t target[PATH_MAX],temp[PATH_MAX]; char tmp[PATH_MAX];
    pthread_mutex_lock(&registry_mutation_lock);
    uint32_t old=0; int guard=-1;
    status=registry_guard(key,LOCK_EX,&guard);
    if(status) goto done;
    status=registry_find_type(key,leaf,&old);
    if(status) goto done;
    if(old!=UINT32_MAX && old!=type) {status=NT_ERROR_NOT_SUPPORTED;goto done;}
    if(!registry_value_path(key,leaf,type,target)) {status=NT_ERROR_INVALID_NAME;goto done;}
    uint64_t random;
    if(getrandom(&random,sizeof(random),0)!=(ssize_t)sizeof(random)) {status=NT_ERROR_GEN_FAILURE;goto done;}
    int n=snprintf(tmp,sizeof(tmp),"%s\\__ntreg_tmp_%016llx",key,(unsigned long long)random);
    if(n<0 || (size_t)n>=sizeof(tmp) || !registry_wide(tmp,temp)) {status=NT_ERROR_INVALID_NAME;goto done;}
    uintptr_t file=nt_CreateFileW(temp,0x40000000u,0,NULL,1,0x80,0);
    if(file==UINTPTR_MAX) {status=(int32_t)nt_GetLastError();goto done;}
    uint32_t written=0;
    if(length && (!nt_WriteFile(file,encoded,length,&written,NULL) || written!=length))
        status=NT_ERROR_GEN_FAILURE;
    if(!status && !nt_FlushFileBuffers(file)) status=(int32_t)nt_GetLastError();
    if(!nt_CloseHandle(file) && !status) status=(int32_t)nt_GetLastError();
    if(!status && !nt_MoveFileExW(temp,target,old!=UINT32_MAX?1u:0u)) status=(int32_t)nt_GetLastError();
    if(status) (void)nt_DeleteFileW(temp);
done:
    if(guard>=0) close(guard);
    pthread_mutex_unlock(&registry_mutation_lock);
    free(encoded);
    return status;
}

int32_t NT_MS_ABI nt_RegDeleteValueW(uintptr_t handle,const uint16_t *name)
{
    if(nt_fs4_remote_mode()) return NT_ERROR_NOT_SUPPORTED;
    char key[PATH_MAX],leaf[512];
    int32_t status=copy_key(handle,2,key);
    if(status) return status;
    if(!registry_leaf(name,leaf)) return NT_ERROR_INVALID_NAME;
    pthread_mutex_lock(&registry_mutation_lock);
    uint32_t type=0; uint16_t path[PATH_MAX]; int guard=-1;
    status=registry_guard(key,LOCK_EX,&guard);
    if(!status) status=registry_find_type(key,leaf,&type);
    if(!status) {
        if(type==UINT32_MAX) status=NT_ERROR_FILE_NOT_FOUND;
        else if(!registry_value_path(key,leaf,type,path)) status=NT_ERROR_INVALID_NAME;
        else if(!nt_DeleteFileW(path)) status=(int32_t)nt_GetLastError();
    }
    if(guard>=0) close(guard);
    pthread_mutex_unlock(&registry_mutation_lock);
    return status;
}


/* Closed empty leaf keys only. Keep the existing confined FS4 directory
 * deletion gate, including its nonblocking inode lock and WAL checks.
 * Nonempty keys are rejected without deleting values or children.
 * Path-based legacy handles cannot safely model deleted-but-open keys. */
int32_t NT_MS_ABI nt_RegDeleteKeyW(uintptr_t base,const uint16_t *subkey)
{
    if(!subkey || !*subkey) return NT_ERROR_INVALID_PARAMETER;
    if(nt_fs4_remote_mode()) return NT_ERROR_NOT_SUPPORTED;
    char path[PATH_MAX];
    uint16_t wide[PATH_MAX];
    int32_t status=copy_key(base,4u,path);
    if(status) return status;
    size_t n=strlen(path);
    if(strncasecmp(path,"C:\\Registry\\HKCU",16)!=0 ||
       (path[16] && path[16]!='\\')) return NT_ERROR_ACCESS_DENIED;
    if(n>=sizeof(path)-2 || nt_runtime_wide_length(subkey,PATH_MAX)==PATH_MAX ||
       !nt_WideCharToMultiByte(65001,0x80,subkey,-1,path+n+1,
                              (int32_t)(sizeof(path)-n-1),NULL,NULL) ||
       !registry_subpath(path+n+1)) return NT_ERROR_INVALID_NAME;
    path[n]='\\';
    if(!registry_wide(path,wide)) return NT_ERROR_INVALID_NAME;
    pthread_mutex_lock(&registry_mutation_lock);
    pthread_mutex_lock(&registry_lock);
    /* Do not invalidate an existing local key handle by removing its
     * path. Deny rather than let a stale handle target a recreated key. */
    for(size_t i=0;i<MAX_KEYS;++i) {
        if(keys[i].handle && keys[i].path &&
           !strncasecmp(keys[i].path,path,strlen(path)) &&
           (keys[i].path[strlen(path)]==0 || keys[i].path[strlen(path)]=='\\')) {
            status=NT_ERROR_NOT_SUPPORTED;
            break;
        }
    }
    if(!status && !nt_RemoveDirectoryW(wide)) {
        uint32_t error=nt_GetLastError();
        status=error==NT_ERROR_DIR_NOT_EMPTY?NT_ERROR_ACCESS_DENIED:
               error==NT_ERROR_PATH_NOT_FOUND?NT_ERROR_FILE_NOT_FOUND:(int32_t)error;
    }
    pthread_mutex_unlock(&registry_lock);
    pthread_mutex_unlock(&registry_mutation_lock);
    return status;
}

/* Enumerate the existing hive rather than invent a parallel cache. Ordering
 * follows directory enumeration; concurrent modifications invalidate indices. */
static int32_t registry_enum(uintptr_t handle,uint32_t index,bool keys_only,
                             uint16_t *name,uint32_t *name_size,struct nt_file_time *last_write)
{
    if(!name_size || !name) return NT_ERROR_INVALID_PARAMETER;
    if(nt_fs4_remote_mode()) return NT_ERROR_NOT_SUPPORTED;
    char key[PATH_MAX],pattern[PATH_MAX]; uint16_t wide[PATH_MAX];
    int32_t status=copy_key(handle,keys_only?8u:1u,key);
    if(status) return status;
    int n=snprintf(pattern,sizeof(pattern),"%s\\*",key);
    if(n<0 || (size_t)n>=sizeof(pattern) || !registry_wide(pattern,wide)) return NT_ERROR_INVALID_NAME;
    struct nt_find_data_w entry;
    uintptr_t search=nt_FindFirstFileW(wide,&entry);
    if(search==UINTPTR_MAX) {uint32_t e=nt_GetLastError();return e==2?259:(int32_t)e;}
    status=259;
    do {
        bool dir=(entry.info.attributes&0x10)!=0;
        if(dir!=keys_only || (entry.info.attributes&0x400)) continue;
        char leaf[1024];
        if(!nt_WideCharToMultiByte(65001,0x80,entry.name,-1,leaf,sizeof(leaf),NULL,NULL)) continue;
        if(!keys_only) {
            char *dot=strrchr(leaf,'.');
            if(!dot || (strcasecmp(dot,".sz") && strcasecmp(dot,".dword") && strcasecmp(dot,".bin") && strcasecmp(dot,".qword") && strcasecmp(dot,".expand") && strcasecmp(dot,".none") && strcasecmp(dot,".multi") && strcasecmp(dot,".dwordbe"))) continue;
            *dot=0;
        }
        if((keys_only || *leaf) && !registry_component(leaf,strlen(leaf))) continue;
        if(index) {--index;continue;}
        int units=nt_MultiByteToWideChar(65001,8,leaf,-1,NULL,0);
        if(units<=0) {status=13;break;}
        uint32_t capacity=*name_size;
        *name_size=(uint32_t)units-1;
        if(capacity<(uint32_t)units) {status=234;break;}
        if(!nt_MultiByteToWideChar(65001,8,leaf,-1,name,units)) {status=13;break;}
        if(last_write) *last_write=entry.info.written;
        status=0;break;
    } while(nt_FindNextFileW(search,&entry));
    if(status==259 && nt_GetLastError()!=NT_ERROR_NO_MORE_FILES) status=(int32_t)nt_GetLastError();
    (void)nt_FindClose(search);
    return status;
}

int32_t NT_MS_ABI nt_RegEnumKeyExW(uintptr_t handle,uint32_t index,uint16_t *name,uint32_t *size,
    uint32_t *reserved,uint16_t *class_name,uint32_t *class_size,struct nt_file_time *last_write)
{
    if(reserved) return NT_ERROR_INVALID_PARAMETER;
    if(class_name && (!class_size || !*class_size)) return NT_ERROR_INVALID_PARAMETER;
    int32_t status=registry_enum(handle,index,true,name,size,last_write);
    if(!status) {if(class_name) *class_name=0; if(class_size) *class_size=0;}
    return status;
}

int32_t NT_MS_ABI nt_RegEnumValueW(uintptr_t handle,uint32_t index,uint16_t *name,uint32_t *name_size,
    uint32_t *reserved,uint32_t *type,unsigned char *data,uint32_t *size)
{
    if(reserved || (data && !size)) return NT_ERROR_INVALID_PARAMETER;
    int32_t status=registry_enum(handle,index,false,name,name_size,NULL);
    if(status) return status;
    return nt_RegQueryValueExW(handle,name,NULL,type,data,size);
}
