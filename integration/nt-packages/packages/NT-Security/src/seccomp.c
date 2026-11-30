/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <seccomp.h>
#include <errno.h>
int nti_seccomp_deny_ptrace(void){scmp_filter_ctx c=seccomp_init(SCMP_ACT_ALLOW);if(!c){errno=ENOMEM;return -1;}int r=seccomp_rule_add(c,SCMP_ACT_ERRNO(EPERM),SCMP_SYS(ptrace),0);if(!r)r=seccomp_load(c);seccomp_release(c);if(r<0){errno=-r;return -1;}return 0;}
