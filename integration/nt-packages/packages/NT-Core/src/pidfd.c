/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <unistd.h>
#include <sys/syscall.h>
int nti_pidfd_open(pid_t pid) { return (int)syscall(SYS_pidfd_open,pid,0); }
int nti_pidfd_signal(int fd,int sig) { return (int)syscall(SYS_pidfd_send_signal,fd,sig,NULL,0); }
