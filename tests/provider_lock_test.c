/* SPDX-License-Identifier: MIT */
#include "provider_lock.h"
#include <assert.h>
#include <stdio.h>
#define REV "0123456789abcdef0123456789abcdef01234567"
#define HASH "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
#define PREFIX "1:fixture:" REV ":"
int main(void)
{
    struct nt_provider_lock lock;
    assert(nt_provider_lock_parse(&lock, NULL) && lock.count == 0);
    assert(nt_provider_lock_parse(&lock, PREFIX "a.dll=" HASH ",b.dll=" HASH));
    assert(lock.count == 2 && !strcmp(lock.id, "fixture") && !strcmp(lock.revision, REV));
    assert(nt_provider_lock_match(nt_provider_lock_find(&lock, "A.DLL"), "abc", 3));
    assert(!nt_provider_lock_match(nt_provider_lock_find(&lock, "a.dll"), "abd", 3));
    assert(!nt_provider_lock_match(nt_provider_lock_find(&lock, "c.dll"), "abc", 3));
    assert(!nt_provider_lock_parse(&lock, PREFIX "a.dll=" HASH ",a.dll=" HASH));
    assert(!nt_provider_lock_parse(&lock, PREFIX "A.dll=" HASH));
    assert(!nt_provider_lock_parse(&lock, PREFIX "../a.dll=" HASH));
    assert(!nt_provider_lock_parse(&lock, PREFIX "a.dll=" HASH ","));
    assert(!nt_provider_lock_parse(&lock, PREFIX "a.dll=1234"));
    assert(!nt_provider_lock_parse(&lock, "2:fixture:" REV ":a.dll=" HASH));
    assert(!nt_provider_lock_parse(&lock, "1:fixture:short:a.dll=" HASH));
    assert(!nt_provider_lock_parse(&lock, ""));
    assert(lock.count == 2); /* errors never publish a partial set */
    puts("PASS provider lock parser and SHA256");
    return 0;
}
