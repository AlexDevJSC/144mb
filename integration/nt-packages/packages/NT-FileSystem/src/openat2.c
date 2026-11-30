/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <linux/openat2.h>
#include <sys/syscall.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
int nti_open_beneath(int rootfd,const char *p,int f,mode_t m){
 if(rootfd<0||!p||!*p||*p=='/'){errno=EINVAL;return -1;}
 struct open_how h={.flags=(unsigned)(f|O_CLOEXEC),.mode=m,.resolve=RESOLVE_BENEATH|RESOLVE_NO_MAGICLINKS|RESOLVE_NO_SYMLINKS};
 return (int)syscall(SYS_openat2,rootfd,p,&h,sizeof h);
}
