/* SPDX-License-Identifier: MIT */
#ifndef NT_HOST_SESSION_H
#define NT_HOST_SESSION_H
#include <stdbool.h>
#include <sys/types.h>
/* Host only. Zero configuration has no effects. */
struct nt_host_session_options { bool performance, idle_inhibit; };
enum { NT_HOST_POWER_HELD = 1, NT_HOST_IDLE_HELD = 2 };
/* Exact 0/1 or absent. On invalid input returns -1/EINVAL. */
int nt_host_session_parse(const char *power, const char *idle,
                          struct nt_host_session_options *out);
/* Call only once from the single-threaded, unprivileged pre-exec launcher.
 * Returns acquired mask (possibly 0), or -1 on guardian setup failure.
 * Guardian owns leases until this process exits, including exec failure.
 * No guest IPC; no additional descriptors survive in the launcher. */
int nt_host_session_start(const struct nt_host_session_options *options);
#endif
