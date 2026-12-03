/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_UIDM_H
#define NTNATIVE_UIDM_H
/* UIDM v1: identity translation, never a credential or privilege grant.
 * Scope matters: a namespace-local ID and its parent ID are different
 * coordinates. Neither a SID nor a parent ID proves host-root ownership. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { NT_UIDM_USER=1, NT_UIDM_GROUP=2, NT_UIDM_SID_BYTES=16,
       NT_UIDM_MAX_RANGES=340 };
struct nt_uidm_range { uint32_t local, parent, count; };
struct nt_uidm_map { struct nt_uidm_range range[NT_UIDM_MAX_RANGES]; size_t count; };
struct nt_uidm_identity {
    uint32_t local_uid, local_gid;
    uint32_t parent_uid, parent_gid;
    bool parent_uid_known, parent_gid_known;
    bool namespace_known;
    uint64_t namespace_device, namespace_inode;
    uint8_t user_sid[NT_UIDM_SID_BYTES], group_sid[NT_UIDM_SID_BYTES];
};

static inline uint32_t nt_uidm_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1]<<8) |
           ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
}
static inline void nt_uidm_make_sid(uint8_t sid[NT_UIDM_SID_BYTES],
                                    uint32_t kind,uint32_t id)
{
    memset(sid,0,NT_UIDM_SID_BYTES);
    sid[0]=1;sid[1]=2;sid[7]=22;
    for(unsigned i=0;i<4;i++){
        sid[8+i]=(uint8_t)(kind>>(8*i));
        sid[12+i]=(uint8_t)(id>>(8*i));
    }
}
/* Only S-1-22-1-id / S-1-22-2-id; SYSTEM, administrators, domain SIDs,
 * Everyone and malformed SIDs must never translate to Linux IDs. */
static inline bool nt_uidm_decode_sid(const uint8_t *sid,size_t size,
                                      uint32_t *kind,uint32_t *id)
{
    static const uint8_t prefix[8]={1,2,0,0,0,0,0,22};
    if(!sid||size!=NT_UIDM_SID_BYTES||!kind||!id||
       memcmp(sid,prefix,sizeof(prefix)))return false;
    uint32_t k=nt_uidm_get32(sid+8);
    if(k!=NT_UIDM_USER&&k!=NT_UIDM_GROUP)return false;
    *kind=k;*id=nt_uidm_get32(sid+12);return true;
}
static inline bool nt_uidm_range_overlap(uint32_t a,uint32_t n,
                                         uint32_t b,uint32_t m)
{
    return (uint64_t)a+n>b && (uint64_t)b+m>a;
}
/* ID -1 (UINT32_MAX) is reserved by Linux. Reject overflow, empty,
 * overlapping or ambiguous maps in either direction. */
static inline bool nt_uidm_add_range(struct nt_uidm_map *map,
                                      struct nt_uidm_range r)
{
    if(!map||map->count>=NT_UIDM_MAX_RANGES||!r.count||
       (uint64_t)r.local+r.count>UINT32_MAX||
       (uint64_t)r.parent+r.count>UINT32_MAX)return false;
    for(size_t i=0;i<map->count;i++){
        struct nt_uidm_range q=map->range[i];
        if(nt_uidm_range_overlap(r.local,r.count,q.local,q.count)||
           nt_uidm_range_overlap(r.parent,r.count,q.parent,q.count))return false;
    }
    map->range[map->count++]=r;return true;
}
static inline bool nt_uidm_decimal(const char **cursor,uint32_t *value)
{
    const char *p=*cursor;uint64_t n=0;
    while(*p==' '||*p=='\t')++p;
    if(*p<'0'||*p>'9')return false;
    do{
        n=n*10u+(unsigned)(*p-'0');
        if(n>UINT32_MAX)return false;
        ++p;
    }while(*p>='0'&&*p<='9');
    *cursor=p;*value=(uint32_t)n;return true;
}
/* Parse the exact three-column /proc/.../{uid,gid}_map format.
 * Input must be a complete NUL-terminated snapshot, not guest data.
 * No partial map is published on parse failure. */
static inline bool nt_uidm_parse_map(const char *text,struct nt_uidm_map *out)
{
    if(!text||!out)return false;
    struct nt_uidm_map tmp={0};const char *p=text;
    while(*p){
        struct nt_uidm_range r;
        if(!nt_uidm_decimal(&p,&r.local)||(*p!=' '&&*p!='\t')||
           !nt_uidm_decimal(&p,&r.parent)||(*p!=' '&&*p!='\t')||
           !nt_uidm_decimal(&p,&r.count))return false;
        while(*p==' '||*p=='\t')++p;
        if(*p&&*p!='\n')return false;
        if(!nt_uidm_add_range(&tmp,r))return false;
        if(*p=='\n')++p;
    }
    if(!tmp.count)return false;
    *out=tmp;return true;
}
/* A missing mapping is unknown, not an overflow UID, root or Nobody.
 * The map must have been constructed with add_range/parse_map. */
static inline bool nt_uidm_translate(const struct nt_uidm_map *map,
                                      uint32_t id,bool to_parent,uint32_t *out)
{
    if(!map||!out||map->count>NT_UIDM_MAX_RANGES||id==UINT32_MAX)return false;
    for(size_t i=0;i<map->count;i++){
        struct nt_uidm_range r=map->range[i];
        uint32_t from=to_parent?r.local:r.parent;
        uint32_t to=to_parent?r.parent:r.local;
        if(id>=from && (uint64_t)id-from<r.count){
            uint64_t translated=(uint64_t)to+(id-from);
            if(translated>=UINT32_MAX)return false;
            *out=(uint32_t)translated;return true;
        }
    }
    return false;
}
static inline void nt_uidm_init(struct nt_uidm_identity *identity,
                                 uint32_t uid,uint32_t gid,
                                 const struct nt_uidm_map *uid_map,
                                 const struct nt_uidm_map *gid_map)
{
    memset(identity,0,sizeof(*identity));
    identity->local_uid=uid;identity->local_gid=gid;
    identity->parent_uid_known=nt_uidm_translate(uid_map,uid,true,&identity->parent_uid);
    identity->parent_gid_known=nt_uidm_translate(gid_map,gid,true,&identity->parent_gid);
    /* Preserve legacy ACL SID coordinates. Never silently remap persisted
     * ACLs to parent IDs; that needs a separately authenticated migration. */
    nt_uidm_make_sid(identity->user_sid,NT_UIDM_USER,uid);
    nt_uidm_make_sid(identity->group_sid,NT_UIDM_GROUP,gid);
}
#endif
