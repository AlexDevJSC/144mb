/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <linux/landlock.h>
#include <sys/syscall.h>
#include <unistd.h>
int nti_landlock_abi(void){return (int)syscall(SYS_landlock_create_ruleset,NULL,0,LANDLOCK_CREATE_RULESET_VERSION);}
