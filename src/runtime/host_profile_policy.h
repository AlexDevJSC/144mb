/* SPDX-License-Identifier: MIT */
#ifndef NT_HOST_PROFILE_POLICY_H
#define NT_HOST_PROFILE_POLICY_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

/* Trusted host launch hints; not a guest security boundary. */
static inline bool nt_host_gpu_valid(const char *s)
{
    return s == NULL || strcmp(s,"auto")==0 || strcmp(s,"amd")==0 ||
           strcmp(s,"intel")==0 || strcmp(s,"nvidia")==0 || strcmp(s,"cpu")==0;
}

/* Model 6: direct GPU presentation is the normal contract. CPU readback
 * is diagnostic-only and never an implicit fallback. */
enum nt_present_mode { NT_PRESENT_INVALID, NT_PRESENT_DIRECT, NT_PRESENT_DIAGNOSTIC };
static inline enum nt_present_mode nt_host_present_mode(const char *s)
{
    if (!s || strcmp(s,"direct")==0) return NT_PRESENT_DIRECT;
    if (strcmp(s,"diagnostic-readback")==0) return NT_PRESENT_DIAGNOSTIC;
    return NT_PRESENT_INVALID;
}

/* Only explicit DRM render nodes: never card*, controlD*, arbitrary paths
 * or display-master access. Number must agree with the device minor. */
static inline int nt_host_render_minor(const char *s)
{
    if(!s || strlen(s)!=10 || memcmp(s,"renderD",7)) return -1;
    unsigned value=0;
    for(size_t i=7;i<10;i++) {
        if(s[i]<'0' || s[i]>'9') return -1;
        value=value*10u+(unsigned)(s[i]-'0');
    }
    return value>=128 && value<=255?(int)value:-1;
}
static inline bool nt_host_gpu_sync_valid(const char *s)
{return !s || !strcmp(s,"nt-event") || !strcmp(s,"ntsync");}

/* 0 = automatic, 1 = match, -1 = not a match. Vulkan CPU type is 4. */
static inline int nt_host_gpu_match(const char *s, uint32_t vendor, bool cpu)
{
    if (s == NULL || strcmp(s,"auto")==0) return 0;
    if (strcmp(s,"cpu")==0) return cpu ? 1 : -1;
    if (cpu) return -1;
    if (strcmp(s,"amd")==0) return vendor==0x1002 ? 1 : -1;
    if (strcmp(s,"intel")==0) return vendor==0x8086 ? 1 : -1;
    if (strcmp(s,"nvidia")==0) return vendor==0x10de ? 1 : -1;
    return -1;
}

/* The PCI vendor attribute is a fixed four-digit hex ID plus newline.
 * Reject malformed sysfs data or mismatched explicitly selected GPU. */
static inline bool nt_host_render_vendor_matches(const char *preference,const char *value,size_t length)
{
    if(!nt_host_gpu_valid(preference) || (preference && !strcmp(preference,"cpu"))) return false;
    if(!preference || !strcmp(preference,"auto")) return true;
    if(!value || length!=7 || value[0]!='0' || value[1]!='x' || value[6]!='\n') return false;
    uint32_t vendor=0;
    for(size_t i=2;i<6;i++) {
        char c=value[i];
        unsigned digit=c>='0' && c<='9'?(unsigned)(c-'0'):
                       c>='a' && c<='f'?(unsigned)(c-'a'+10):16;
        if(digit>=16) return false;
        vendor=vendor*16+digit;
    }
    return nt_host_gpu_match(preference,vendor,false)==1;
}
static inline bool nt_host_dll_char(char c)
{
    return (c>='a' && c<='z') || (c>='0' && c<='9') || c=='_';
}

/* Comma-separated, max 16 unique canonical lower-case DLL names. */
static inline bool nt_host_dll_list_valid(const char *s)
{
    if (s==NULL || *s=='\0') return true;
    const char *starts[16]; size_t sizes[16]; size_t count=0;
    while (*s) {
        const char *end=strchr(s,',');
        size_t n=end ? (size_t)(end-s) : strlen(s);
        if (count==16 || n<5 || n>124 || !nt_host_dll_char(*s) || memcmp(s+n-4,".dll",4)!=0) return false;
        for (size_t i=0;i<n;++i) {
            if (!nt_host_dll_char(s[i]) && s[i]!='-' && s[i]!='.') return false;
            if (i && s[i]=='.' && s[i-1]=='.') return false;
        }
        for (size_t i=0;i<count;++i)
            if (sizes[i]==n && memcmp(starts[i],s,n)==0) return false;
        starts[count]=s; sizes[count++]=n;
        if (!end) return true;
        s=end+1;
        if (!*s) return false;
    }
    return true;
}

static inline bool nt_host_dll_native_only(const char *list,const char *normalized)
{
    if (!list || !normalized || !nt_host_dll_list_valid(list)) return false;
    const size_t len=strlen(normalized);
    while (*list) {
        const char *end=strchr(list,',');
        size_t n=end ? (size_t)(end-list) : strlen(list);
        if (n==len && strncasecmp(list,normalized,n)==0) return true;
        if (!end) break;
        list=end+1;
    }
    return false;
}
/* Model 5 v1: choose an entire provider, not an individual symbol.
 * Copy host policy once before any guest executes. A configured empty
 * external list denies all external PE modules; unset preserves legacy
 * application-local resolution. A native owner always takes precedence. */
enum nt_provider_kind { NT_PROVIDER_DENIED, NT_PROVIDER_NATIVE, NT_PROVIDER_PE_LOCAL };
enum { NT_PROVIDER_LIST_CAP = 2000 };
struct nt_provider_policy {
    bool restrict_external;
    char native_only[NT_PROVIDER_LIST_CAP];
    char external_allow[NT_PROVIDER_LIST_CAP];
};

static inline bool nt_provider_policy_init(struct nt_provider_policy *out,
                                          const char *native_only, const char *external_allow)
{
    if (!out || !nt_host_dll_list_valid(native_only) ||
        !nt_host_dll_list_valid(external_allow)) return false;
    *out = (struct nt_provider_policy){0};
    out->restrict_external = external_allow != NULL;
    if (native_only) memcpy(out->native_only, native_only, strlen(native_only)+1);
    if (external_allow) memcpy(out->external_allow, external_allow, strlen(external_allow)+1);
    return true;
}

static inline enum nt_provider_kind nt_provider_choose(const struct nt_provider_policy *p,
                                                       const char *name, bool native_owner)
{
    if (!p || !name) return NT_PROVIDER_DENIED;
    if (native_owner) return NT_PROVIDER_NATIVE;
    if (nt_host_dll_native_only(p->native_only,name)) return NT_PROVIDER_DENIED;
    if (p->restrict_external && !nt_host_dll_native_only(p->external_allow,name))
        return NT_PROVIDER_DENIED;
    return NT_PROVIDER_PE_LOCAL;
}
#endif
