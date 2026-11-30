/* SPDX-License-Identifier: MIT */
#ifndef NT_PROVIDER_LOCK_H
#define NT_PROVIDER_LOCK_H
#include "host_profile_policy.h"
#include <openssl/evp.h>

/* Experimental host-pinned PE-local set. Not an upstream ABI certificate.
 * Version 1: 1:<id>:<40 lowercase hex revision>:<dll>=<sha256>[,...]
 * No pathname, download, native override or fallback is implied. */
enum { NT_LOCK_MAX_MODULES = 16, NT_LOCK_MAX_TEXT = 3200 };
struct nt_locked_module {
    char name[125];
    unsigned char sha256[32];
};
struct nt_provider_lock {
    char id[65], revision[41];
    size_t count;
    struct nt_locked_module modules[NT_LOCK_MAX_MODULES];
};

static inline int nt_lock_hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static inline const struct nt_locked_module *nt_provider_lock_find(
    const struct nt_provider_lock *lock, const char *name)
{
    for (size_t i = 0; i < lock->count; ++i)
        if (strcasecmp(lock->modules[i].name, name) == 0)
            return &lock->modules[i];
    return NULL;
}

static inline bool nt_provider_lock_parse(struct nt_provider_lock *out, const char *text)
{
    if (!out) return false;
    struct nt_provider_lock lock = {0};
    if (!text) { *out = lock; return true; }
    if (strlen(text) > NT_LOCK_MAX_TEXT || strncmp(text, "1:", 2)) return false;
    const char *id = text + 2, *end = strchr(id, ':');
    if (!end || end == id || end - id > 64) return false;
    for (const char *p = id; p < end; ++p)
        if (!nt_host_dll_char(*p) && *p != '-') return false;
    memcpy(lock.id, id, (size_t)(end-id));
    const char *rev = end + 1;
    end = strchr(rev, ':');
    if (!end || end - rev != 40) return false;
    for (const char *p = rev; p < end; ++p)
        if (nt_lock_hex(*p) < 0) return false;
    memcpy(lock.revision, rev, 40);
    const char *p = end + 1;
    for (;;) {
        if (lock.count == NT_LOCK_MAX_MODULES) return false;
        end = strchr(p, ',');
        if (!end) end = p + strlen(p);
        const char *eq = memchr(p, '=', (size_t)(end-p));
        if (!eq || eq == p || eq-p > 124 || end-eq != 65) return false;
        struct nt_locked_module *m = &lock.modules[lock.count];
        memcpy(m->name, p, (size_t)(eq-p));
        if (!nt_host_dll_list_valid(m->name) ||
            nt_provider_lock_find(&lock, m->name)) return false;
        for (size_t i = 0; i < 32; ++i) {
            int hi = nt_lock_hex(eq[1+2*i]), lo = nt_lock_hex(eq[2+2*i]);
            if (hi < 0 || lo < 0) return false;
            m->sha256[i] = (unsigned char)(hi*16+lo);
        }
        ++lock.count;
        if (!*end) break;
        p = end + 1;
    }
    *out = lock;
    return true;
}

/* Hash the exact byte buffer that will be passed to the image loader,
 * not a second open of a mutable filename. */
static inline bool nt_provider_lock_match(const struct nt_locked_module *module,
                                         const void *bytes, size_t length)
{
    unsigned char hash[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    return module && bytes && length &&
           EVP_Digest(bytes, length, hash, &n, EVP_sha256(), NULL) == 1 &&
           n == sizeof(module->sha256) &&
           memcmp(hash, module->sha256, n) == 0;
}
#endif
