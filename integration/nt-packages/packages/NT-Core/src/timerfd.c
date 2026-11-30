/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <sys/timerfd.h>
int nti_timer_new(void){return timerfd_create(CLOCK_MONOTONIC,TFD_CLOEXEC|TFD_NONBLOCK);}
int nti_timer_arm(int fd,const struct itimerspec *s){return timerfd_settime(fd,0,s,NULL);}
