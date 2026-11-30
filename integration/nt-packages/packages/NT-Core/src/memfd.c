/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <sys/mman.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdint.h>
int nti_section_fd(size_t bytes) {
 if(!bytes || bytes>INT64_MAX) {errno=EINVAL;return -1;}
 int fd=memfd_create("nt-section",MFD_CLOEXEC|MFD_ALLOW_SEALING); if(fd<0)return -1;
 if(ftruncate(fd,(off_t)bytes)<0 || fcntl(fd,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL)<0){int e=errno;close(fd);errno=e;return -1;} return fd;
}
