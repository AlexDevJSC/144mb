/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <selinux/selinux.h>
int nti_selinux_enforcing(void){return security_getenforce();}
