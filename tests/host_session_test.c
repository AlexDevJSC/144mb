/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "nt_host_session.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    struct nt_host_session_options o;
    assert(nt_host_session_parse(NULL, NULL, &o) == 0 && !o.performance && !o.idle_inhibit);
    assert(nt_host_session_start(&o) == 0);
    assert(nt_host_session_parse("0", "1", &o) == 0 && !o.performance && o.idle_inhibit);
    assert(nt_host_session_parse("1", "0", &o) == 0 && o.performance && !o.idle_inhibit);
    assert(nt_host_session_parse("", "1", &o) == -1 && errno == EINVAL);
    assert(nt_host_session_parse("01", NULL, &o) == -1 && errno == EINVAL);
    assert(nt_host_session_parse(NULL, "yes", &o) == -1 && errno == EINVAL);
    assert(nt_host_session_parse(NULL, NULL, NULL) == -1 && errno == EINVAL);
    if (argc != 3 && argc != 4) return 0;
    assert(nt_host_session_parse(argv[1], argv[2], &o) == 0);
    int fd = open("/dev/null", O_RDONLY);
    assert(fd >= 0 && dup2(fd, 200) == 200); close(fd);
    int result = nt_host_session_start(&o);
    printf("MASK %d\n", result); fflush(stdout);
    assert(fcntl(200, F_GETFD) >= 0); close(200);
    if (argc == 4 && !strcmp(argv[3], "exec")) { execl("/bin/cat", "cat", (char *)NULL); return 1; }
    /* Keep owner alive until tester closes stdin or kills this process. */
    char c; ssize_t got;
    do { got = read(STDIN_FILENO, &c, 1); } while (got < 0 && errno == EINTR);
    if (got < 0) return 1;
    return 0;
}
