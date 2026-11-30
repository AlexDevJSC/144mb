/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <sys/eventfd.h>
int nti_event_new(void){return eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);}
int nti_event_signal(int fd,uint64_t v){return eventfd_write(fd,v);}
int nti_event_consume(int fd,uint64_t *v){return eventfd_read(fd,v);}
