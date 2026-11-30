/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
int nti_futex_wait(uint32_t *p,uint32_t v,const struct timespec *t){return (int)syscall(SYS_futex,p,FUTEX_WAIT,v,t,NULL,0);}
int nti_futex_wake(uint32_t *p,int n){return (int)syscall(SYS_futex,p,FUTEX_WAKE,n,NULL,NULL,0);}
