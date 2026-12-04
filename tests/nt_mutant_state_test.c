/* SPDX-License-Identifier: MIT */
#include "nt_mutant_state.h"
#include "nt_mutant_acl.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void transitions(void)
{
    struct nt_mutant_state m;
    const uint64_t a=UINT64_C(0x100000001),b=UINT64_C(0x200000001);
    int32_t previous=1234;
    nt_mutant_init(&m,0);
    assert(nt_mutant_valid(&m)&&m.count==1);
    assert(nt_mutant_preflight(&m,a)==NT_MUTANT_OK&&m.count==1);
    assert(nt_mutant_acquire(&m,a)==NT_MUTANT_OK&&m.count==0);
    assert(nt_mutant_acquire(&m,b)==NT_MUTANT_BUSY&&m.count==0);
    assert(nt_mutant_acquire(&m,a)==NT_MUTANT_OK&&m.count==-1);
    assert(nt_mutant_release(&m,b,&previous)==NT_MUTANT_NOT_OWNER&&previous==1234);
    assert(nt_mutant_release(&m,a,&previous)==NT_MUTANT_OK&&previous==-1&&m.count==0);
    assert(!nt_mutant_abandon(&m,b));
    assert(nt_mutant_abandon(&m,a)&&m.count==1&&m.abandoned);
    assert(nt_mutant_preflight(&m,b)==NT_MUTANT_ABANDONED&&m.abandoned);
    assert(nt_mutant_acquire(&m,b)==NT_MUTANT_ABANDONED&&!m.abandoned&&m.owner==b);
    assert(nt_mutant_release(&m,b,&previous)==NT_MUTANT_OK&&previous==0&&m.count==1&&!m.owner);
    nt_mutant_init(&m,a);
    m.count=INT32_MIN;
    assert(nt_mutant_acquire(&m,a)==NT_MUTANT_LIMIT&&m.count==INT32_MIN);
    assert(nt_mutant_release(&m,a,&previous)==NT_MUTANT_OK&&previous==INT32_MIN);
    m.owner=0;
    assert(nt_mutant_acquire(&m,b)==NT_MUTANT_INVALID);
}

static void rights(void)
{
    struct nt_acl_unix_token owner,other;
    assert(nt_acl_unix_token_init(&owner,1001,100));
    assert(nt_acl_unix_token_init(&other,1002,100));
    /* One ALLOW ACE granting GENERIC_READ only to the owner's SID.
     * Self-relative DACL, no implicit owner privilege. */
    uint8_t sd[52]={0};
    sd[0]=1;sd[2]=4;sd[3]=0x80;sd[16]=20;
    sd[20]=2;sd[22]=32;sd[24]=1;
    sd[30]=24;sd[35]=0x80;
    memcpy(sd+36,owner.sid_bytes[0],16);
    uint32_t grant=99;
    assert(nt_mutant_acl_check(sd,sizeof(sd),&owner.token,UINT32_C(0x80000000),&grant)==NT_ACL_ALLOWED);
    assert(grant==0x20001u);
    assert(nt_mutant_acl_check(sd,sizeof(sd),&other.token,1,&grant)==NT_ACL_DENIED&&grant==0);
    assert(nt_mutant_acl_check(sd,sizeof(sd),&owner.token,UINT32_C(0x02000000),&grant)==NT_ACL_UNSUPPORTED&&grant==0);
    assert(nt_mutant_acl_check(sd,sizeof(sd),&owner.token,UINT32_C(0x10000000),&grant)==NT_ACL_DENIED&&grant==0);
    sd[28]=1; /* DENY ACE */
    assert(nt_mutant_acl_check(sd,sizeof(sd),&owner.token,1,&grant)==NT_ACL_DENIED&&grant==0);
    sd[30]=255;
    assert(nt_mutant_acl_check(sd,sizeof(sd),&owner.token,1,&grant)<0&&grant==0);
}
int main(void)
{
    transitions();rights();
    puts("PASS canonical MUTANT transitions, generation-sized owner IDs and object-specific ACL admission foundation");
    return 0;
}
