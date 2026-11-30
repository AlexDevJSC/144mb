/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <sys/inotify.h>
int nti_inotify_new(void){return inotify_init1(IN_CLOEXEC|IN_NONBLOCK);}
int nti_inotify_watch(int fd,const char *path,uint32_t mask){return inotify_add_watch(fd,path,mask);}
