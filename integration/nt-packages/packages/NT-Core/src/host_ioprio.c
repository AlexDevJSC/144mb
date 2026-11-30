/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "nt_host_ioprio.h"
#include <errno.h>
#include <linux/ioprio.h>
#include <sys/syscall.h>
#include <unistd.h>

int nt_host_io_parse(const char *value, int *level)
{
    if (!level || (value && (value[0] < '0' || value[0] > '7' || value[1]))) {
        errno = EINVAL;
        return -1;
    }
    *level = value ? value[0] - '0' : -1;
    return 0;
}

int nt_host_io_apply(int level)
{
    if (level == -1)
        return NT_HOST_IO_DISABLED;
    if (level < 0 || level > 7) {
        errno = EINVAL;
        return NT_HOST_IO_ERROR;
    }
#if defined(SYS_ioprio_get) && defined(SYS_ioprio_set)
    long current = syscall(SYS_ioprio_get, IOPRIO_WHO_PROCESS, 0);
    if (current < 0)
        return NT_HOST_IO_ERROR;
    if (current != 0)
        return NT_HOST_IO_PRESERVED;
    const int requested = (IOPRIO_CLASS_BE << IOPRIO_CLASS_SHIFT) | level;
    if (syscall(SYS_ioprio_set, IOPRIO_WHO_PROCESS, 0, requested) < 0)
        return NT_HOST_IO_ERROR;
    current = syscall(SYS_ioprio_get, IOPRIO_WHO_PROCESS, 0);
    if (current < 0)
        return NT_HOST_IO_ERROR;
    if (current != requested) {
        errno = EIO;
        return NT_HOST_IO_ERROR;
    }
    return NT_HOST_IO_APPLIED;
#else
    errno = ENOSYS;
    return NT_HOST_IO_ERROR;
#endif
}
