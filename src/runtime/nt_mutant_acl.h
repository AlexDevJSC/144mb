/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_MUTANT_ACL_H
#define NTNATIVE_MUTANT_ACL_H
#include "nt_acl_engine.h"

/* Generic rights follow the current local MUTANT mapping. Independent
 * oracle verification is still required. MAXIMUM_ALLOWED is deliberately
 * unsupported by the ACL admission function; never expand it to ALL
 * before checking a real descriptor. */
enum { NT_MUTANT_ALL_ACCESS=0x1f0001u };
static inline struct nt_acl_generic_mapping nt_mutant_generic_mapping(void)
{
    return (struct nt_acl_generic_mapping){
        .read=0x20001u,.write=0x20000u,.execute=0x120000u,
        .all=NT_MUTANT_ALL_ACCESS};
}
static inline uint32_t nt_mutant_map_generic(uint32_t access)
{
    const struct nt_acl_generic_mapping m=nt_mutant_generic_mapping();
    uint32_t rights=access&~UINT32_C(0xf0000000);
    if(access&UINT32_C(0x80000000))rights|=m.read;
    if(access&UINT32_C(0x40000000))rights|=m.write;
    if(access&UINT32_C(0x20000000))rights|=m.execute;
    if(access&UINT32_C(0x10000000))rights|=m.all;
    return rights;
}

/* Foundation for future authenticated local/broker admission. No guest
 * entrypoint: caller must obtain the token independently, not from IPC
 * claims. Do not treat this function alone as ACL enforcement. */
static inline int nt_mutant_acl_check(const uint8_t *sd,size_t bytes,
        const struct nt_acl_token *token,uint32_t access,uint32_t *granted)
{
    if(!granted)return NT_ACL_INVALID;
    *granted=0;
    const uint32_t rights=nt_mutant_map_generic(access);
    if(rights&~(uint32_t)NT_MUTANT_ALL_ACCESS)return NT_ACL_UNSUPPORTED;
    const struct nt_acl_generic_mapping m=nt_mutant_generic_mapping();
    return nt_acl_access_check_mapped(sd,bytes,token,access,&m,granted);
}
#endif
