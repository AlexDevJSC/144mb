/* SPDX-License-Identifier: MIT */
/* Full-process priority-class transition. This executable is disposable
 * because Linux nice downgrades may be irreversible without privileges.
 * A changed class is accepted only if ALL tracked guest TIDs were
 * actually updated; a denied request must leave ALL TIDs untouched. */
#define _GNU_SOURCE
#include "sync.h"
#include "nt_services.h"
#include "winbase.h"

#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

enum { NORMAL_PRIORITY_CLASS = 0x20u,
       BELOW_NORMAL_PRIORITY_CLASS = 0x4000u };
static uint32_t expected_class;
static int expected_nice;
static int failures;

static void expect(bool condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "process class multithread: %s\n", message);
        ++failures;
    }
}

static uint32_t NT_MS_ABI worker(void *unused)
{
    (void)unused;
    errno = 0;
    const int actual = getpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid));
    return errno == 0 && actual == expected_nice &&
           nt_GetPriorityClass(UINTPTR_MAX) == expected_class &&
           nt_GetThreadPriority(nt_GetCurrentThread()) == 0 ?
           0x144u : 0x1441u;
}

int main(void)
{
    errno = 0;
    const int initial = getpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid));
    if (errno != 0 || initial < -20 || initial > 19) {
        fputs("FAIL multithread priority: cannot read initial host nice\n", stderr);
        return EXIT_FAILURE;
    }
    const bool representable = initial <= 15;
    const bool inherited_fixture = getenv("NT_TEST_INHERITED_PRIORITY") != NULL;
    printf("M7511_MULTITHREAD initial_nice=%d target=%d\n", initial, initial + 4);
    uint32_t id = 0;
    uintptr_t thread = nt_CreateThread(NULL, 0, worker, NULL, 4u, &id);
    expect(thread != 0 && id != 0, "create owned suspended guest");
    if (!thread)
        return EXIT_FAILURE;
    errno = 0;
    expect(getpriority(PRIO_PROCESS, (id_t)id) == initial && errno == 0,
           "worker starts with actual inherited nice");

    nt_SetLastError(0x7171u);
    const bool changed = nt_SetPriorityClass(UINTPTR_MAX,
                                               BELOW_NORMAL_PRIORITY_CLASS) != 0;
    if (changed) {
        expected_class = BELOW_NORMAL_PRIORITY_CLASS;
        expected_nice = initial + 4;
        expect(representable, "successful transition is representable");
        expect(nt_GetLastError() == 0x7171u,
               "successful transition preserves LastError");
        printf("PASS privileged multithread priority transition %d->%d\n", initial, expected_nice);
    } else {
        expected_class = NORMAL_PRIORITY_CLASS;
        expected_nice = initial;
        expect(nt_GetLastError() == NT_ERROR_NOT_SUPPORTED ||
               (representable && nt_GetLastError() == NT_ERROR_ACCESS_DENIED),
               "unsupported host rollback, range or privilege yields explicit error");
        if (getenv("NT_REQUIRE_POSITIVE_MULTITHREAD_PRIORITY") != NULL)
            expect(false, "required positive transition must actually succeed");
        if (representable)
            puts("SKIP positive multithread priority transition: host cannot safely restore nice");
        else if (!inherited_fixture)
            puts("SKIP positive multithread priority transition: inherited nice leaves no representable +4 target");
    }
    errno = 0;
    expect(getpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid)) == expected_nice &&
           errno == 0,
           "main TID retained or changed to exactly the agreed nice");
    errno = 0;
    expect(getpriority(PRIO_PROCESS, (id_t)id) == expected_nice && errno == 0,
           "worker TID retained or changed to exactly the agreed nice");
    expect(nt_GetPriorityClass(UINTPTR_MAX) == expected_class,
           "Win32 class is committed only after verified Linux change");
    expect(nt_GetThreadPriority(thread) == 0,
           "worker relative priority remains normal after class transition");

    if (changed) {
        /* Prove reversal while BOTH runtime-owned TIDs still exist. */
        nt_SetLastError(0x7272u);
        expect(nt_SetPriorityClass(UINTPTR_MAX, NORMAL_PRIORITY_CLASS) &&
               nt_GetLastError() == 0x7272u, "reverse class transition succeeds");
        errno = 0;
        expect(getpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid)) == initial &&
               errno == 0, "leader restored to initial nice");
        errno = 0;
        expect(getpriority(PRIO_PROCESS, (id_t)id) == initial &&
               errno == 0, "suspended worker restored to initial nice");
        expect(nt_GetPriorityClass(UINTPTR_MAX) == NORMAL_PRIORITY_CLASS,
               "restored guest class");
        expect(nt_SetPriorityClass(UINTPTR_MAX, BELOW_NORMAL_PRIORITY_CLASS),
               "reapply class for worker observation");
        if (failures == 0)
            puts("PASS M7515 reversible two-TID priority transition");
    }

    expect(nt_ResumeThread(thread) == 1 &&
           nt_WaitForSingleObject(thread, 5000) == 0,
           "release worker after scheduler update");
    uint32_t exit_code = 0;
    expect(nt_GetExitCodeThread(thread, &exit_code) &&
           exit_code == 0x144u,
           "worker observes correct class and kernel nice");
    expect(nt_runtime_close_waitable(thread),
           "close canonical worker handle");
    if (failures == 0) {
        if (!changed && !representable && inherited_fixture)
            puts("PASS M7515 intentional inherited-nice range rejection");
        puts("PASS multithread class scheduling, verified rollback safety and guest observation");
    }
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
