/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <fcntl.h>
int nti_ntsync_open(void){return open("/dev/ntsync",O_RDWR|O_CLOEXEC);}
