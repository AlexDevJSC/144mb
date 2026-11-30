/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <fcntl.h>
int nti_ofd_lock(int fd,short type,off_t off,off_t len){struct flock l={.l_type=type,.l_whence=SEEK_SET,.l_start=off,.l_len=len};return fcntl(fd,F_OFD_SETLK,&l);}
