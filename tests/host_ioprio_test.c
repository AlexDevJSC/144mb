/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "nt_host_ioprio.h"
#include <assert.h>
#include <errno.h>
#include <linux/ioprio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

static long get_io(void)
{
    return syscall(SYS_ioprio_get, IOPRIO_WHO_PROCESS, 0);
}
static int set_io(int value)
{
    return (int)syscall(SYS_ioprio_set, IOPRIO_WHO_PROCESS, 0, value);
}
static int best_effort(int level)
{
    return (IOPRIO_CLASS_BE << IOPRIO_CLASS_SHIFT) | level;
}
static int unavailable(int error)
{
    return error == ENOSYS || error == EPERM || error == EACCES || error == EOPNOTSUPP;
}
int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--verify-exec")) {
        assert(get_io() == best_effort(2));
        return 0;
    }
    int level = 99;
    assert(!nt_host_io_parse(NULL, &level) && level == -1);
    for (int i = 0; i < 8; ++i) {
        char value[] = {(char)('0' + i), 0};
        assert(!nt_host_io_parse(value, &level) && level == i);
    }
    const char *bad[] = {"", "8", "-1", "+2", " 2", "2 ", "22", "x"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        level = 99;
        assert(nt_host_io_parse(bad[i], &level) == -1 && errno == EINVAL && level == 99);
    }
    assert(nt_host_io_parse("2", NULL) == -1 && errno == EINVAL);
    assert(nt_host_io_apply(-1) == NT_HOST_IO_DISABLED);
    assert(nt_host_io_apply(-2) == NT_HOST_IO_ERROR && errno == EINVAL);
    assert(nt_host_io_apply(8) == NT_HOST_IO_ERROR && errno == EINVAL);
    puts("PASS strict host configuration and disabled/invalid policy");
    long original = get_io();
    if (original < 0 && unavailable(errno)) {
        puts("SKIP ioprio syscall unavailable/restricted");
        return 0;
    }
    assert(original >= 0);
    fflush(stdout);
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        /* Only the disposable child changes policy. */
        if (set_io(0) < 0) {
            assert(unavailable(errno));
            _exit(77);
        }
        assert(get_io() == 0);
        int result = nt_host_io_apply(2);
        if (result == NT_HOST_IO_ERROR && unavailable(errno))
            _exit(77);
        assert(result == NT_HOST_IO_APPLIED && get_io() == best_effort(2));
        assert(nt_host_io_apply(0) == NT_HOST_IO_PRESERVED);
        assert(nt_host_io_apply(-1) == NT_HOST_IO_DISABLED);
        assert(get_io() == best_effort(2));
        pid_t grandchild = fork();
        assert(grandchild >= 0);
        if (!grandchild) {
            assert(get_io() == best_effort(2));
            execl("/proc/self/exe", "host-ioprio-test", "--verify-exec", (char *)NULL);
            _exit(126);
        }
        int status;
        assert(waitpid(grandchild, &status, 0) == grandchild);
        assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
        _exit(0);
    }
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
    assert(get_io() == original);
    if (WEXITSTATUS(status) == 77) {
        puts("SKIP live ioprio set restricted; parent unchanged");
        return 0;
    }
    assert(WEXITSTATUS(status) == 0);
    puts("PASS best-effort I/O, explicit policy preserved, fork/exec inheritance and parent unchanged");
    return 0;
}
