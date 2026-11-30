/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
/* Test double for the public sd-bus ABI, never installed or used by runtime. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
struct sd_bus { int power; unsigned held; };
struct sd_bus_message { uint32_t cookie; };
struct sd_bus_error;
static void record(const char *s)
{
    FILE *f = fopen(getenv("NT_TEST_BUS_LOG"), "a"); assert(f);
    fprintf(f, "%s\n", s); assert(fclose(f) == 0);
}
static int create(struct sd_bus **out, int power)
{
    assert(fcntl(200, F_GETFD) == -1 && errno == EBADF);
    *out = calloc(1, sizeof(**out)); assert(*out); (*out)->power = power;
    record(power ? "OPEN_POWER" : "OPEN_IDLE"); return 0;
}
int sd_bus_open_system(struct sd_bus **out) { return create(out, 1); }
int sd_bus_open_user(struct sd_bus **out) { return create(out, 0); }
int sd_bus_set_method_call_timeout(struct sd_bus *b, uint64_t usec) { assert(b && usec == 750000); return 0; }
int sd_bus_call_method(struct sd_bus *b, const char *name, const char *path, const char *interface,
                       const char *member, struct sd_bus_error *error, struct sd_bus_message **reply,
                       const char *signature, ...)
{
    (void)error; assert(b && name && path && !strcmp(interface, name));
    const char *mode = getenv("NT_TEST_BUS_MODE"); assert(mode);
    va_list ap; va_start(ap, signature);
    if (!strcmp(member, "HoldProfile") || !strcmp(member, "Inhibit")) {
        assert(!strcmp(signature, b->power ? "sss" : "ss"));
        if (b->power) {
            assert(!strcmp(va_arg(ap, const char *), "performance"));
            assert(!strcmp(va_arg(ap, const char *), "NT application running"));
            assert(!strcmp(va_arg(ap, const char *), "org.ntnative.Linux"));
        } else {
            assert(!strcmp(va_arg(ap, const char *), "NT Native Linux"));
            assert(!strcmp(va_arg(ap, const char *), "NT application running"));
        }
        va_end(ap);
        if (!strcmp(mode, "fail")) return -EACCES;
        if (!strcmp(mode, "slow")) { sleep(8); return -ETIMEDOUT; }
        if (b->power && !strcmp(mode, "legacy") && !strcmp(name, "org.freedesktop.UPower.PowerProfiles")) return -ENOENT;
        assert(reply); *reply = malloc(sizeof(**reply)); assert(*reply);
        (*reply)->cookie = b->power ? 51 : 52; b->held = 1;
        record(b->power ? "HOLD_POWER" : "HOLD_IDLE"); return 0;
    }
    assert(b->held && !strcmp(signature, "u"));
    assert(va_arg(ap, unsigned) == (b->power ? 51u : 52u)); va_end(ap);
    assert(!strcmp(member, b->power ? "ReleaseProfile" : "UnInhibit"));
    b->held = 0; record(b->power ? "RELEASE_POWER" : "RELEASE_IDLE"); return 0;
}
int sd_bus_message_read(struct sd_bus_message *m, const char *signature, ...)
{
    assert(!strcmp(signature, "u")); va_list ap; va_start(ap, signature);
    *va_arg(ap, uint32_t *) = m->cookie; va_end(ap); return 1;
}
struct sd_bus_message *sd_bus_message_unref(struct sd_bus_message *m) { free(m); return NULL; }
struct sd_bus *sd_bus_close_unref(struct sd_bus *b) { assert(!b->held); record(b->power ? "CLOSE_POWER" : "CLOSE_IDLE"); free(b); return NULL; }
