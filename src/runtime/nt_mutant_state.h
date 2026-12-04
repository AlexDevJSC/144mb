/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_MUTANT_STATE_H
#define NTNATIVE_MUTANT_STATE_H
/* Canonical transition rules, not a transport or an authorization layer.
 * Caller MUST serialize operations and supply a live authenticated owner.
 * The current local caller uses a host TID under wait_lock; a future
 * broker must use its own non-reusable owner generation, not a guest TID.
 */
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>

struct nt_mutant_state {
    int32_t count;
    uint64_t owner;
    bool abandoned;
};

enum nt_mutant_transition {
    NT_MUTANT_OK, NT_MUTANT_ABANDONED, NT_MUTANT_BUSY,
    NT_MUTANT_LIMIT, NT_MUTANT_NOT_OWNER, NT_MUTANT_INVALID
};

static inline bool nt_mutant_valid(const struct nt_mutant_state *s)
{
    return s && s->count<=1 &&
        ((s->count==1 && !s->owner) ||
         (s->count<=0 && s->owner && !s->abandoned));
}

static inline void nt_mutant_init(struct nt_mutant_state *s,uint64_t owner)
{
    *s=(struct nt_mutant_state){.count=owner?0:1,.owner=owner};
}

/* Preflight for WaitAll: no mutation until ALL objects are admissible. */
static inline enum nt_mutant_transition nt_mutant_preflight(
        const struct nt_mutant_state *s,uint64_t owner)
{
    if(!owner||!nt_mutant_valid(s))return NT_MUTANT_INVALID;
    if(s->owner && s->owner!=owner)return NT_MUTANT_BUSY;
    if(s->count==INT32_MIN)return NT_MUTANT_LIMIT;
    return s->abandoned?NT_MUTANT_ABANDONED:NT_MUTANT_OK;
}

static inline enum nt_mutant_transition nt_mutant_acquire(
        struct nt_mutant_state *s,uint64_t owner)
{
    const enum nt_mutant_transition r=nt_mutant_preflight(s,owner);
    if(r==NT_MUTANT_OK||r==NT_MUTANT_ABANDONED){
        --s->count;s->owner=owner;s->abandoned=false;
    }
    return r;
}

static inline enum nt_mutant_transition nt_mutant_release(
        struct nt_mutant_state *s,uint64_t owner,int32_t *previous)
{
    if(!owner||!nt_mutant_valid(s))return NT_MUTANT_INVALID;
    if(s->owner!=owner)return NT_MUTANT_NOT_OWNER;
    if(previous)*previous=s->count;
    if(++s->count==1)s->owner=0;
    return NT_MUTANT_OK;
}

static inline bool nt_mutant_abandon(struct nt_mutant_state *s,uint64_t owner)
{
    if(!owner||!nt_mutant_valid(s)||s->owner!=owner)return false;
    *s=(struct nt_mutant_state){.count=1,.abandoned=true};
    return true;
}
#endif
