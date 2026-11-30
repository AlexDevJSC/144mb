/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <sys/mman.h>
#include <errno.h>
void *nti_reserve(size_t bytes){return mmap(NULL,bytes,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);}
int nti_protect(void *p,size_t n,int prot){if((prot&PROT_WRITE)&&(prot&PROT_EXEC)){errno=EPERM;return -1;}return mprotect(p,n,prot);}
int nti_release(void *p,size_t n){return munmap(p,n);}
