/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#define UNW_LOCAL_ONLY
#include <libunwind.h>
int nti_unwind_ip(uintptr_t *out){unw_context_t c;unw_cursor_t u;unw_word_t ip=0;int r=unw_getcontext(&c);if(r<0)return r;r=unw_init_local(&u,&c);if(r<0)return r;r=unw_step(&u);if(r<=0)return r;r=unw_get_reg(&u,UNW_REG_IP,&ip);if(r==0)*out=(uintptr_t)ip;return r;}
