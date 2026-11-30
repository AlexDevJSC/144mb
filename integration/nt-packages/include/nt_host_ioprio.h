/* SPDX-License-Identifier: MIT */
#ifndef NT_HOST_IOPRIO_H
#define NT_HOST_IOPRIO_H

/* Host-only, single-threaded pre-exec policy. No guest PID or handles. */
enum nt_host_io_result {
    NT_HOST_IO_ERROR = -1,
    NT_HOST_IO_DISABLED = 0,
    NT_HOST_IO_APPLIED = 1,
    NT_HOST_IO_PRESERVED = 2
};
/* NULL means disabled (-1); only one ASCII digit 0..7 is accepted.
 * Invalid input returns -1/EINVAL without writing the output. */
int nt_host_io_parse(const char *value, int *level);
/* -1 disables; 0..7 sets best effort only when raw priority is unset.
 * Explicit existing policy (including hints) is never overwritten.
 * Returns NT_HOST_IO_ERROR with errno if syscall/policy fails.
 * Applies to the calling thread, inherited by ordinary fork/exec.
 * Call once, in the trusted launcher before starting threads or guests. */
int nt_host_io_apply(int level);
#endif
