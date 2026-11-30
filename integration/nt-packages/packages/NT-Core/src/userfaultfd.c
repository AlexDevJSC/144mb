/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <linux/userfaultfd.h>
#include <sys/syscall.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
int nti_userfaultfd_open(void){int fd=(int)syscall(SYS_userfaultfd,O_CLOEXEC|O_NONBLOCK|UFFD_USER_MODE_ONLY);if(fd<0)return -1;struct uffdio_api a={.api=UFFD_API};if(ioctl(fd,UFFDIO_API,&a)<0){int e=errno;close(fd);errno=e;return -1;}return fd;}
