/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#define FUSE_USE_VERSION 31
#include <fuse3/fuse.h>
int nti_fuse_version(void){return fuse_version();}
