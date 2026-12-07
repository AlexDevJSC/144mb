/* SPDX-License-Identifier: MIT */
/* Process-local, non-elevated guest tokens. Not a host credential or
 * authority to access FS4: the storage service retains its own peer checks. */
#define _GNU_SOURCE
#include "guest_security.h"
#include "nt_acl_engine.h"
#include "nt_uidm.h"
#include <stdio.h>
#include <sys/stat.h>
#include "sync.h"
#include "nt_services.h"
#include "winbase.h"
#include <pthread.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/uio.h>

enum { TOKEN_DUPLICATE=2, TOKEN_QUERY=8, TOKEN_PRIMARY=1, TOKEN_IMPERSONATION=2,
       TOKEN_MAX=128, SD_MAX=65536,
       TOKEN_ELEVATION_TYPE_CLASS=18, TOKEN_LINKED_TOKEN_CLASS=19,
       TOKEN_ELEVATION_CLASS=20, TOKEN_ELEVATION_DEFAULT=1 };
struct guest_token {
    uintptr_t handle; uint32_t access,type,level;
    struct nt_uidm_identity identity;
};
/* Same-namespace proc reads describe the immediate parent only.
 * Failure leaves metadata unknown; never authorize using parent IDs.
 * Fixed paths, bounded complete reads, no environment override. */
static bool read_identity_map(const char *path,struct nt_uidm_map *map)
{
    char buffer[16384];
    FILE *f=fopen(path,"r");
    if(!f)return false;
    size_t n=fread(buffer,1,sizeof(buffer)-1,f);
    bool complete=feof(f)&&!ferror(f);
    fclose(f);
    if(!complete||memchr(buffer,0,n))return false;
    buffer[n]=0;
    return nt_uidm_parse_map(buffer,map);
}
static void capture_identity(struct nt_uidm_identity *identity)
{
    struct nt_uidm_map uid_map={0},gid_map={0};
    bool u=read_identity_map("/proc/self/uid_map",&uid_map);
    bool g=read_identity_map("/proc/self/gid_map",&gid_map);
    nt_uidm_init(identity,(uint32_t)geteuid(),(uint32_t)getegid(),
                 u?&uid_map:NULL,g?&gid_map:NULL);
    struct stat ns;
    if(stat("/proc/self/ns/user",&ns)==0){
        identity->namespace_known=true;
        identity->namespace_device=(uint64_t)ns.st_dev;
        identity->namespace_inode=(uint64_t)ns.st_ino;
    }
}
static pthread_mutex_t token_lock=PTHREAD_MUTEX_INITIALIZER;
static struct guest_token tokens[TOKEN_MAX];
/* Distinct namespace from existing 32-bit file/waitable/section handles. */
static uintptr_t next_token=UINT64_C(0x7354000000000004);
static int32_t fail(uint32_t error){nt_SetLastError(error);return 0;}
static bool snapshot(uintptr_t h,struct guest_token *out)
{
    bool found=false;pthread_mutex_lock(&token_lock);
    for(size_t i=0;i<TOKEN_MAX;++i)if(h&&tokens[i].handle==h){*out=tokens[i];found=true;break;}
    pthread_mutex_unlock(&token_lock);return found;
}
static int32_t allocate(struct guest_token t,uintptr_t *out)
{
    pthread_mutex_lock(&token_lock);
    for(size_t i=0;i<TOKEN_MAX;++i)if(!tokens[i].handle&&next_token<UINT64_C(0x7355000000000000)){
        t.handle=next_token;next_token+=16;tokens[i]=t;*out=t.handle;
        pthread_mutex_unlock(&token_lock);return 1;
    }
    pthread_mutex_unlock(&token_lock);return fail(NT_ERROR_NOT_ENOUGH_MEMORY);
}
bool nt_guest_token_close(uintptr_t h)
{
    bool found=false;pthread_mutex_lock(&token_lock);
    for(size_t i=0;i<TOKEN_MAX;++i)if(h&&tokens[i].handle==h){memset(&tokens[i],0,sizeof(tokens[i]));found=true;break;}
    pthread_mutex_unlock(&token_lock);return found;
}
bool nt_guest_token_get_flags(uintptr_t h,uint32_t *flags)
{
    struct guest_token t;if(!flags||!snapshot(h,&t))return false;
    *flags=0;return true;
}
size_t nt_guest_token_count(void)
{
    size_t count=0;pthread_mutex_lock(&token_lock);
    for(size_t i=0;i<TOKEN_MAX;++i)if(tokens[i].handle)++count;
    pthread_mutex_unlock(&token_lock);return count;
}
int32_t NT_MS_ABI nt_OpenProcessToken(uintptr_t process,uint32_t access,uintptr_t *out)
{
    if(!out)return fail(NT_ERROR_INVALID_PARAMETER);
    *out=0;
    nt_status status=nt_runtime_check_self_process(process,0x1400u);
    if(status!=NT_STATUS_SUCCESS)return fail(nt_runtime_nt_error(status));
    if(access&~(TOKEN_QUERY|TOKEN_DUPLICATE))return fail(NT_ERROR_ACCESS_DENIED);
    struct guest_token t={.access=access,.type=TOKEN_PRIMARY};
    capture_identity(&t.identity);
    return allocate(t,out);
}
int32_t NT_MS_ABI nt_DuplicateToken(uintptr_t h,uint32_t level,uintptr_t *out)
{
    if(!out)return fail(NT_ERROR_INVALID_PARAMETER);
    *out=0;struct guest_token t;
    if(!snapshot(h,&t))return fail(NT_ERROR_INVALID_HANDLE);
    if(!(t.access&TOKEN_DUPLICATE))return fail(NT_ERROR_ACCESS_DENIED);
    if(level!=1&&level!=2)return fail(NT_ERROR_NOT_SUPPORTED);
    if(t.type==TOKEN_IMPERSONATION&&level>t.level)return fail(1346);
    t.type=TOKEN_IMPERSONATION;t.level=level;t.access=TOKEN_QUERY;
    return allocate(t,out);
}
struct sid_attr { void *sid; uint32_t attrs,pad; };
struct token_groups { uint32_t count,pad; struct sid_attr groups[2]; };
struct token_priv { uint32_t count; struct nt_guest_luid luid; uint32_t attrs; };
_Static_assert(sizeof(struct sid_attr)==16 && sizeof(struct token_priv)==16,"Win64 token ABI");
int32_t NT_MS_ABI nt_GetTokenInformation(uintptr_t h,uint32_t cls,void *out,uint32_t cap,uint32_t *needed)
{
    if(!needed)return fail(NT_ERROR_INVALID_PARAMETER);
    struct guest_token t;
    if(!snapshot(h,&t))return fail(NT_ERROR_INVALID_HANDLE);
    if(!(t.access&TOKEN_QUERY))return fail(NT_ERROR_ACCESS_DENIED);
    uint32_t n=0,value=0;
    switch(cls){
        case 1:n=32;break; /* TOKEN_USER + SID */
        case 2:n=68;break; /* TOKEN_GROUPS + two SIDs */
        case 3:n=sizeof(struct token_priv);break;
        case 8:n=4;value=t.type;break;
        case 9:if(t.type!=TOKEN_IMPERSONATION)return fail(87);n=4;value=t.level;break;
        /* This immutable topology is independent of Linux UID, even UID 0.
         * Limited requires a real linked Full token and an authenticated
         * guest elevation policy; neither exists in the standalone model. */
        case TOKEN_ELEVATION_TYPE_CLASS:n=4;value=TOKEN_ELEVATION_DEFAULT;break;
        case TOKEN_LINKED_TOKEN_CLASS:return fail(NT_ERROR_NOT_SUPPORTED);
        case TOKEN_ELEVATION_CLASS:n=4;value=0;break;
        case 25:n=28;break;
        default:return fail(NT_ERROR_NOT_SUPPORTED);
    }
    *needed=n;
    if(!out||cap<n)return fail(NT_ERROR_INSUFFICIENT_BUFFER);
    memset(out,0,n);uint8_t *p=out;
    struct nt_acl_unix_token identity;
    if(!nt_acl_unix_token_init(&identity,t.identity.local_uid,t.identity.local_gid))return fail(NT_ERROR_GEN_FAILURE);
    if(cls==1){
        struct sid_attr a={.sid=p+16};memcpy(p,&a,sizeof(a));memcpy(p+16,t.identity.user_sid,16);
    }else if(cls==2){
        struct token_groups g={.count=2,.groups={{.sid=p+40,.attrs=7},{.sid=p+56,.attrs=7}}};
        memcpy(p,&g,sizeof(g));memcpy(p+40,t.identity.group_sid,16);memcpy(p+56,identity.token.sid[2],12);
    }else if(cls==3){
        /* Compatibility marker only; no bypass of host/FS4 traversal. */
        const struct token_priv v={.count=1,.luid={23,0},.attrs=3};memcpy(p,&v,sizeof(v));
    }else if(cls==25){
        const struct sid_attr a={.sid=p+16,.attrs=0x60};
        const uint8_t medium[12]={1,1,0,0,0,0,0,16,0,32,0,0};
        memcpy(p,&a,sizeof(a));memcpy(p+16,medium,sizeof(medium));
    }else memcpy(p,&value,4);
    return 1;
}
static const struct {const char *name;uint32_t id;} privileges[]={
    {"SeSecurityPrivilege",8},{"SeTakeOwnershipPrivilege",9},{"SeBackupPrivilege",17},
    {"SeRestorePrivilege",18},{"SeDebugPrivilege",20},{"SeChangeNotifyPrivilege",23},
    {"SeImpersonatePrivilege",29},{"SeCreateGlobalPrivilege",30}
};
static int32_t lookup(const char *name,struct nt_guest_luid *out)
{
    if(!name||!out)return fail(NT_ERROR_INVALID_PARAMETER);
    for(size_t i=0;i<sizeof(privileges)/sizeof(privileges[0]);++i)
        if(!strcasecmp(name,privileges[i].name)){*out=(struct nt_guest_luid){privileges[i].id,0};return 1;}
    return fail(1313); /* ERROR_NO_SUCH_PRIVILEGE */
}
int32_t NT_MS_ABI nt_LookupPrivilegeValueA(const char *system,const char *name,struct nt_guest_luid *out)
{
    if(system&&*system)return fail(NT_ERROR_NOT_SUPPORTED);
    return lookup(name,out);
}
int32_t NT_MS_ABI nt_LookupPrivilegeValueW(const uint16_t *system,const uint16_t *name,struct nt_guest_luid *out)
{
    if(system&&*system)return fail(NT_ERROR_NOT_SUPPORTED);
    char ascii[64];if(!name||!out)return fail(NT_ERROR_INVALID_PARAMETER);
    size_t i=0;for(;i<sizeof(ascii)-1&&name[i];++i){if(name[i]>127)return fail(1313);ascii[i]=(char)name[i];}
    if(name[i])return fail(1313);
    ascii[i]=0;return lookup(ascii,out);
}
static uint16_t u16(const uint8_t *p){return (uint16_t)(p[0]|((uint16_t)p[1]<<8));}
static uint32_t u32(const uint8_t *p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static void p16(uint8_t *p,uint16_t n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
static void p32(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;++i)p[i]=(uint8_t)(n>>(8*i));}
/* AccessCheck has no length parameter. Safely copy bounded self-relative
 * components, never follow unchecked offsets or read across unmapped pages. */
static bool read_bytes(const void *src,void *dst,size_t bytes)
{
    struct iovec local={dst,bytes},remote={(void *)src,bytes};
    return process_vm_readv(getpid(),&local,1,&remote,1,0)==(ssize_t)bytes;
}
static uint8_t *copy_descriptor(const void *sd,size_t *size)
{
    uint8_t head[20];uintptr_t base=(uintptr_t)sd;
    if(!sd||base>UINTPTR_MAX-SD_MAX||!read_bytes(sd,head,sizeof(head))||
       head[0]!=1||!(u16(head+2)&0x8000)||u16(head+2)&0x10||u32(head+12))return NULL;
    size_t end=20;
    for(unsigned i=0;i<3;++i){
        uint32_t off=u32(head+(i==2?16:4+4*i));
        if(!off){if(i<2)return NULL;continue;}
        uint8_t part[8];if(off<20||off%4||off>SD_MAX-8||
            !read_bytes((const void *)(base+off),part,sizeof(part)))return NULL;
        size_t n=i==2?u16(part+2):8u+4u*part[1];
        if(n<8||n>SD_MAX-off)return NULL;
        if(off+n>end)end=off+n;
    }
    uint8_t *p=malloc(end);if(!p)return NULL;
    if(!read_bytes(sd,p,end)||memcmp(p,head,20)||nt_acl_validate_descriptor(p,end)!=NT_ACL_ALLOWED){free(p);return NULL;}
    *size=end;return p;
}
int32_t NT_MS_ABI nt_AccessCheck(const void *sd,uintptr_t h,uint32_t desired,
    const struct nt_guest_mapping *mapping,void *priv,uint32_t *plen,uint32_t *granted,int32_t *allowed)
{
    if(!mapping||!plen||!granted||!allowed||!sd)return fail(NT_ERROR_INVALID_PARAMETER);
    struct guest_token t;if(!snapshot(h,&t))return fail(NT_ERROR_INVALID_HANDLE);
    if(!(t.access&TOKEN_QUERY))return fail(NT_ERROR_ACCESS_DENIED);
    if(t.type!=TOKEN_IMPERSONATION)return fail(1347); /* ERROR_NO_IMPERSONATION_TOKEN */
    if(desired&0xf0000000u)return fail(1360); /* ERROR_GENERIC_NOT_MAPPED */
    /* Object-owner rights, MAXIMUM_ALLOWED, SACL and privileges require
     * an object-specific policy not present in this first guest layer. */
    if(desired&0xffff0000u)return fail(NT_ERROR_NOT_SUPPORTED);
    uint32_t capacity=*plen;*plen=8;
    if(!priv||capacity<8)return fail(NT_ERROR_INSUFFICIENT_BUFFER);
    size_t bytes=0;uint8_t *copy=copy_descriptor(sd,&bytes);
    if(!copy)return fail(1338); /* ERROR_INVALID_SECURITY_DESCR */
    struct nt_acl_unix_token identity;
    if(!nt_acl_unix_token_init(&identity,t.identity.local_uid,t.identity.local_gid)){free(copy);return fail(NT_ERROR_GEN_FAILURE);}
    const struct nt_acl_generic_mapping map={mapping->read,mapping->write,mapping->execute,mapping->all};
    uint32_t result=0;
    int checked=nt_acl_access_check_mapped(copy,bytes,&identity.token,desired,&map,&result);
    free(copy);
    if(checked<0)return fail(NT_ERROR_NOT_SUPPORTED);
    memset(priv,0,8);*granted=result;*allowed=checked==NT_ACL_ALLOWED;
    return 1; /* A denied access decision is not API failure. */
}
/* Narrow SDDL constructor: owner/group SY, WD, BA; DACL ordered
 * allow/deny ACEs with hexadecimal rights and these same well-known SIDs.
 * Unsupported grammar fails explicitly; no persistence or authorization. */
static bool sid_alias(const uint16_t **cursor,uint8_t out[16],size_t *len)
{
    const uint16_t *p=*cursor;uint8_t authority;uint32_t first,second=0;unsigned count=1;
    if(p[0]=='S'&&p[1]=='Y'){authority=5;first=18;}
    else if(p[0]=='W'&&p[1]=='D'){authority=1;first=0;}
    else if(p[0]=='B'&&p[1]=='A'){authority=5;first=32;second=544;count=2;}
    else return false;
    memset(out,0,16);out[0]=1;out[1]=(uint8_t)count;out[7]=authority;
    p32(out+8,first);if(count==2)p32(out+12,second);
    *len=8+4*count;*cursor=p+2;return true;
}
static bool consume(const uint16_t **cursor,const char *literal)
{
    const uint16_t *p=*cursor;
    while(*literal){if(*p!=(uint16_t)(unsigned char)*literal++)return false;++p;}
    *cursor=p;return true;
}
int32_t NT_MS_ABI nt_ConvertStringSecurityDescriptorToSecurityDescriptorW(const uint16_t *text,uint32_t revision,void **out,uint32_t *size)
{
    if(!out||!text||revision!=1)return fail(NT_ERROR_INVALID_PARAMETER);
    *out=NULL;if(size)*size=0;
    uint8_t sd[4096]={1,0,4,0x80},sid[16];size_t at=20,n=0;
    const uint16_t *p=text;
    if(!consume(&p,"O:")||!sid_alias(&p,sid,&n))return fail(1338);
    p32(sd+4,(uint32_t)at);memcpy(sd+at,sid,n);at+=n;
    if(!consume(&p,"G:")||!sid_alias(&p,sid,&n))return fail(1338);
    p32(sd+8,(uint32_t)at);memcpy(sd+at,sid,n);at+=n;
    if(!consume(&p,"D:"))return fail(1338);
    size_t acl=at;p32(sd+16,(uint32_t)acl);sd[at]=2;at+=8;uint16_t count=0;
    while(*p){
        if(!consume(&p,"("))return fail(1338);
        uint8_t type;if(*p=='A')type=0;else if(*p=='D')type=1;else return fail(NT_ERROR_NOT_SUPPORTED);
        ++p;if(!consume(&p,";;0x"))return fail(1338);
        uint32_t mask=0;unsigned digits=0;
        while(*p){uint16_t ch=*p;unsigned digit;
            if(ch>='0'&&ch<='9')digit=ch-'0';else if(ch>='a'&&ch<='f')digit=ch-'a'+10;
            else if(ch>='A'&&ch<='F')digit=ch-'A'+10;else break;
            if(++digits>8)return fail(1338);
            mask=(mask<<4)|digit;++p;
        }
        if(!digits||!consume(&p,";;;")||!sid_alias(&p,sid,&n)||!consume(&p,")")||
           at+8+n>sizeof(sd))return fail(1338);
        sd[at]=type;p16(sd+at+2,(uint16_t)(8+n));p32(sd+at+4,mask);
        memcpy(sd+at+8,sid,n);at+=8+n;++count;
    }
    p16(sd+acl+2,(uint16_t)(at-acl));p16(sd+acl+4,count);
    if(nt_acl_validate_descriptor(sd,at)!=NT_ACL_ALLOWED)return fail(1338);
    uintptr_t mem=nt_LocalAlloc(0,at);if(!mem)return fail(NT_ERROR_NOT_ENOUGH_MEMORY);
    memcpy((void *)mem,sd,at);*out=(void *)mem;if(size)*size=(uint32_t)at;return 1;
}
