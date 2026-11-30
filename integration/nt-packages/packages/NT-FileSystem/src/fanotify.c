/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <sys/fanotify.h>
#include <fcntl.h>
int nti_fanotify_new(void){return fanotify_init(FAN_CLASS_NOTIF|FAN_CLOEXEC|FAN_NONBLOCK|FAN_REPORT_FID,O_RDONLY|O_CLOEXEC);}
