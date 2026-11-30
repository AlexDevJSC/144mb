/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "nt_host_session.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

/* Public libsystemd ABI, resolved optionally; no build dependency. */
typedef struct sd_bus sd_bus;
typedef struct sd_bus_message sd_bus_message;
typedef struct sd_bus_error sd_bus_error;
struct bus_api {
    void *lib;
    int (*open_system)(sd_bus **);
    int (*open_user)(sd_bus **);
    int (*timeout)(sd_bus *, uint64_t);
    int (*call)(sd_bus *, const char *, const char *, const char *, const char *,
                sd_bus_error *, sd_bus_message **, const char *, ...);
    int (*read)(sd_bus_message *, const char *, ...);
    sd_bus_message *(*unref_message)(sd_bus_message *);
    sd_bus *(*close_bus)(sd_bus *);
};
static int load_api(struct bus_api *a)
{
    a->lib = dlopen("libsystemd.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!a->lib) return -1;
#define LOAD(field, name) do { \
    void *sym = dlsym(a->lib, name); \
    _Static_assert(sizeof(a->field) == sizeof(sym), "Linux function pointer ABI"); \
    if (!sym) goto failed; \
    memcpy(&a->field, &sym, sizeof(sym)); \
} while (0)
    LOAD(open_system, "sd_bus_open_system"); LOAD(open_user, "sd_bus_open_user");
    LOAD(timeout, "sd_bus_set_method_call_timeout"); LOAD(call, "sd_bus_call_method");
    LOAD(read, "sd_bus_message_read"); LOAD(unref_message, "sd_bus_message_unref");
    LOAD(close_bus, "sd_bus_close_unref");
#undef LOAD
    return 0;
failed:
    dlclose(a->lib); a->lib = NULL; return -1;
}
struct lease { sd_bus *bus; uint32_t cookie; const char *name, *path, *interface, *release; };
static int acquire(struct bus_api *a, struct lease *l, bool power)
{
    static const char *const names[] = {"org.freedesktop.UPower.PowerProfiles", "net.hadess.PowerProfiles"};
    static const char *const paths[] = {"/org/freedesktop/UPower/PowerProfiles", "/net/hadess/PowerProfiles"};
    int rc = power ? a->open_system(&l->bus) : a->open_user(&l->bus);
    if (rc < 0 || !l->bus || a->timeout(l->bus, UINT64_C(750000)) < 0) goto fail;
    for (unsigned i = 0; i < (power ? 2u : 1u); ++i) {
        l->name = power ? names[i] : "org.freedesktop.ScreenSaver";
        l->path = power ? paths[i] : "/org/freedesktop/ScreenSaver";
        l->interface = l->name;
        l->release = power ? "ReleaseProfile" : "UnInhibit";
        sd_bus_message *reply = NULL;
        rc = power ? a->call(l->bus, l->name, l->path, l->interface,
                            "HoldProfile", NULL, &reply, "sss", "performance", "NT application running", "org.ntnative.Linux")
                   : a->call(l->bus, l->name, l->path, l->interface,
                            "Inhibit", NULL, &reply, "ss", "NT Native Linux", "NT application running");
        if (rc >= 0 && reply && a->read(reply, "u", &l->cookie) > 0) {
            a->unref_message(reply); return 0;
        }
        if (reply) a->unref_message(reply);
        /* An uncertain call result may still have installed a hold. Close
         * this unique owner before trying a different endpoint. */
        a->close_bus(l->bus); l->bus = NULL;
        if (!power || i != 0) return -1;
        if (a->open_system(&l->bus) < 0 || !l->bus || a->timeout(l->bus, UINT64_C(750000)) < 0) goto fail;
    }
fail:
    if (l->bus) a->close_bus(l->bus);
    l->bus = NULL; return -1;
}
static void release(struct bus_api *a, struct lease *l)
{
    if (!l->bus) return;
    /* Release explicitly; disconnect also revokes owner-bound holds. */
    (void)a->call(l->bus, l->name, l->path, l->interface, l->release,
                  NULL, NULL, "u", l->cookie);
    a->close_bus(l->bus); l->bus = NULL;
}
static int parse_flag(const char *s, bool *out)
{
    if (s && ((s[0] != '0' && s[0] != '1') || s[1])) return -1;
    *out = s && s[0] == '1'; return 0;
}
int nt_host_session_parse(const char *power, const char *idle, struct nt_host_session_options *out)
{
    struct nt_host_session_options v;
    if (!out || parse_flag(power, &v.performance) || parse_flag(idle, &v.idle_inhibit)) {
        errno = EINVAL; return -1;
    }
    *out = v; return 0;
}
static int close_except(int x, int y)
{
#ifdef SYS_close_range
    unsigned a = (unsigned)(x < y ? x : y), b = (unsigned)(x < y ? y : x);
    if ((a && syscall(SYS_close_range, 0u, a - 1u, 0u) < 0) ||
        (b > a + 1u && syscall(SYS_close_range, a + 1u, b - 1u, 0u) < 0) ||
        syscall(SYS_close_range, b + 1u, UINT_MAX, 0u) < 0) return -1;
    return 0;
#else
    (void)x; (void)y; return -1;
#endif
}
static void guardian(int owner, int notify, struct nt_host_session_options opts)
{
    if (close_except(owner, notify) < 0) _exit(1); /* no inherited host grants */
    struct bus_api a = {0}; struct lease power = {0}, idle = {0};
    unsigned char mask = 0;
    if (load_api(&a) == 0) {
        if (opts.performance && acquire(&a, &power, true) == 0) mask |= NT_HOST_POWER_HELD;
        if (opts.idle_inhibit && acquire(&a, &idle, false) == 0) mask |= NT_HOST_IDLE_HELD;
    }
    if (write(notify, &mask, 1) != 1) _exit(1);
    close(notify);
    /* Even with no acquired lease, remain until owner exit: no zombie while
     * the application runs. PID identity is pinned, no numeric PID polling. */
    struct pollfd p = { .fd = owner, .events = POLLIN };
    int rc; do { rc = poll(&p, 1, -1); } while (rc < 0 && errno == EINTR);
    if (a.lib) { release(&a, &idle); release(&a, &power); dlclose(a.lib); }
    close(owner); _exit(rc < 0 ? 1 : 0);
}
int nt_host_session_start(const struct nt_host_session_options *opts)
{
    if (!opts) { errno = EINVAL; return -1; }
    if (!opts->performance && !opts->idle_inhibit) return 0;
    /* Do not operate under elevated/mismatched identity. */
    if (!geteuid() || geteuid() != getuid() || getegid() != getgid()) { errno = EPERM; return -1; }
#if defined(SYS_pidfd_open) && defined(SYS_close_range)
    /* With default SIGCHLD our child cannot be reaped by a handler or
     * auto-reaped before the timeout path uses its PID. */
    struct sigaction action;
    if (sigaction(SIGCHLD, NULL, &action) < 0) return -1;
    if (action.sa_handler != SIG_DFL || (action.sa_flags & SA_NOCLDWAIT)) { errno = EINVAL; return -1; }
    int owner = (int)syscall(SYS_pidfd_open, getpid(), 0);
    if (owner < 0) return -1;
    int p[2];
    if (pipe2(p, O_CLOEXEC) < 0) { int e = errno; close(owner); errno = e; return -1; }
    pid_t child = fork();
    if (!child) { close(p[0]); guardian(owner, p[1], *opts); }
    int e = errno; close(owner); close(p[1]);
    if (child < 0) { close(p[0]); errno = e; return -1; }
    struct pollfd ready = { .fd = p[0], .events = POLLIN };
    /* Bounded startup; interrupted startup fails open for optional hints. */
    int n = poll(&ready, 1, 5000); unsigned char mask = 0;
    ssize_t got = n > 0 ? read(p[0], &mask, 1) : -1;
    e = n == 0 ? ETIMEDOUT : n < 0 ? errno : EIO;
    close(p[0]);
    if (got == 1) return mask;
    /* This is our unreaped child; not an arbitrary PID. */
    (void)kill(child, SIGKILL);
    while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {}
    errno = e; return -1;
#else
    errno = ENOSYS; return -1;
#endif
}
