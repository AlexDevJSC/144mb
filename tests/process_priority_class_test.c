/* SPDX-License-Identifier: MIT */
/* Scheduler-backed priority classes, single-thread transition guarantee.
 * This executable is disposable: lowering Linux nice is not reversible
 * without CAP_SYS_NICE. Never mutate another process or host TID. */
#define _GNU_SOURCE
#include "sync.h"
#include "nt_services.h"
#include "nt_core_information.h"
#include "winbase.h"

#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

enum { PROCESS_SET_INFORMATION = 0x200, PROCESS_QUERY_LIMITED_INFORMATION = 0x1000,
       NORMAL_PRIORITY_CLASS = 0x20, IDLE_PRIORITY_CLASS = 0x40,
       REALTIME_PRIORITY_CLASS = 0x100, BELOW_NORMAL_PRIORITY_CLASS = 0x4000 };

static int failures;
static int expected_worker_nice;
static int expected_worker_priority;
static uint32_t expected_worker_class;
static void expect(int value, const char *description)
{
    if (!value) {
        ++failures;
        fprintf(stderr, "priority class failure: %s\n", description);
    }
}

static uint32_t NT_MS_ABI worker(void *parameter)
{
    (void)parameter;
    errno = 0;
    const int nice = getpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid));
    return errno == 0 && nice == expected_worker_nice &&
           nt_GetThreadPriority(nt_GetCurrentThread()) == expected_worker_priority &&
           nt_GetPriorityClass(UINTPTR_MAX) == expected_worker_class ?
           0x144u : 0x1441u;
}

int main(void)
{
    errno = 0;
    const int initial = getpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid));
    if (errno != 0 || initial < -20 || initial > 19) {
        fputs("FAIL process class: cannot read initial host nice\n", stderr);
        return EXIT_FAILURE;
    }
    int base = initial;
    uint32_t klass = NORMAL_PRIORITY_CLASS;
    int32_t nt_base = 8;
    printf("M7511_CLASS initial_nice=%d\n", initial);
    uintptr_t read_only = nt_OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0,
                                         (uint32_t)getpid());
    uintptr_t write_only = nt_OpenProcess(PROCESS_SET_INFORMATION, 0,
                                          (uint32_t)getpid());
    expect(read_only && write_only, "open independent process handles");
    nt_SetLastError(0x5151u);
    expect(nt_GetPriorityClass(read_only) == NORMAL_PRIORITY_CLASS &&
           nt_GetLastError() == 0x5151u, "normal class and unchanged LastError");
    nt_SetLastError(0);
    expect(!nt_SetPriorityClass(read_only, BELOW_NORMAL_PRIORITY_CLASS) &&
           nt_GetLastError() == NT_ERROR_ACCESS_DENIED,
           "query-only handle cannot set class");
    nt_SetLastError(0);
    expect(!nt_GetPriorityClass(write_only) &&
           nt_GetLastError() == NT_ERROR_ACCESS_DENIED,
           "write-only handle cannot query class");
    nt_SetLastError(0);
    expect(!nt_SetPriorityClass(UINTPTR_MAX, REALTIME_PRIORITY_CLASS) &&
           nt_GetLastError() == NT_ERROR_NOT_SUPPORTED,
           "reject Windows realtime scheduling, never fake it");
    nt_SetLastError(0);
    expect(!nt_SetPriorityClass(UINTPTR_MAX, 0x123456u) &&
           nt_GetLastError() == NT_ERROR_INVALID_PARAMETER,
           "reject an unknown priority class");
    const struct { uint32_t klass; int offset; int32_t nt_base; } transitions[] = {
        { BELOW_NORMAL_PRIORITY_CLASS, 4, 6 },
        { IDLE_PRIORITY_CLASS, 10, 4 }
    };
    for (size_t i = 0; i < sizeof(transitions)/sizeof(transitions[0]); ++i) {
        const int requested = initial + transitions[i].offset;
        nt_SetLastError(0x6161u);
        if (requested <= 19) {
            expect(nt_SetPriorityClass(UINTPTR_MAX, transitions[i].klass) &&
                   nt_GetLastError() == 0x6161u, "real representable class transition");
            base = requested;
            klass = transitions[i].klass;
            nt_base = transitions[i].nt_base;
        } else {
            expect(!nt_SetPriorityClass(UINTPTR_MAX, transitions[i].klass) &&
                   nt_GetLastError() == NT_ERROR_NOT_SUPPORTED,
                   "reject class outside Linux nice range without clamping");
        }
        errno = 0;
        expect(getpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid)) == base &&
               errno == 0, "verify actual kernel nice after transition or rejection");
        expect(nt_GetPriorityClass(UINTPTR_MAX) == klass &&
               nt_runtime_current_process_base_priority() == nt_base &&
               nt_GetThreadPriority(nt_GetCurrentThread()) == 0,
               "verify class, NT base and relative priority after each request");
    }

    uintptr_t thread = nt_CreateThread(NULL, 0, worker, NULL, 4, NULL);
    expect(thread != 0, "create suspended worker under selected class");
    if (thread) {
        /* Exercise a no-op and verify a multi-TID reverse transition if
         * the host actually permits it. Otherwise every TID must remain
         * untouched. Never request additional host privileges. */
        nt_SetLastError(0x7171u);
        expect(nt_SetPriorityClass(UINTPTR_MAX, klass) &&
               nt_GetLastError() == 0x7171u, "same class is a no-op");
        if (klass != NORMAL_PRIORITY_CLASS) {
            nt_SetLastError(0x7171u);
            const bool restored = nt_SetPriorityClass(UINTPTR_MAX, NORMAL_PRIORITY_CLASS) != 0;
            if (restored) {
                expect(nt_GetLastError() == 0x7171u, "restore preserves LastError");
                base = initial;
                klass = NORMAL_PRIORITY_CLASS;
            } else {
                expect(nt_GetLastError() == NT_ERROR_NOT_SUPPORTED ||
                       nt_GetLastError() == NT_ERROR_ACCESS_DENIED,
                       "multi-TID reverse transition denied explicitly");
            }
        }
        errno = 0;
        expect(getpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid)) == base && errno == 0,
               "leader class transition verified in kernel");
        expect(nt_GetPriorityClass(UINTPTR_MAX) == klass &&
               nt_GetThreadPriority(thread) == 0,
               "worker inherited or retained process class base nice");
        expected_worker_class = klass;
        expected_worker_nice = base;
        expected_worker_priority = 0;
        nt_SetLastError(0x7171u);
        if (base <= 17) {
            expect(nt_SetThreadPriority(thread, -1) &&
                   nt_GetLastError() == 0x7171u &&
                   nt_GetThreadPriority(thread) == -1,
                   "relative BELOW_NORMAL worker priority");
            expected_worker_nice = base + 2;
            expected_worker_priority = -1;
        } else {
            expect(!nt_SetThreadPriority(thread, -1) &&
                   nt_GetLastError() == NT_ERROR_NOT_SUPPORTED &&
                   nt_GetThreadPriority(thread) == 0,
                   "reject unrepresentable relative priority without clamping");
        }
        expect(nt_ResumeThread(thread) == 1 &&
               nt_WaitForSingleObject(thread, 5000) == 0,
               "execute and join new guest thread");
        uint32_t result = 0;
        expect(nt_GetExitCodeThread(thread, &result) && result == 0x144u,
               "worker observed exact kernel nice and relative priority");
        expect(nt_runtime_close_waitable(thread), "close thread handle");
    }
    /* An unrelated Linux process has a numeric PID/TID but never gains
     * a guest HANDLE via that number. No scheduler request may escape to
     * it, even when it belongs to the same UNIX account. */
    extern char **environ;
    pid_t foreign = 0;
    char *argv[] = {"sleep", "5", NULL};
    const int spawn_result = posix_spawnp(&foreign, "sleep", NULL, NULL, argv, environ);
    expect(spawn_result == 0 && foreign > 0, "spawn unrelated Linux child");
    if (spawn_result == 0 && foreign > 0) {
        nt_SetLastError(0);
        const uintptr_t opened = nt_OpenThread(0x20u, 0, (uint32_t)foreign);
        expect(opened == 0 && nt_GetLastError() == NT_ERROR_INVALID_PARAMETER,
               "OpenThread never binds a foreign TID from Linux");
        struct nt_client_id client = {(uintptr_t)foreign, (uintptr_t)foreign};
        uintptr_t native_handle = 0x5151u;
        expect(nt_NtOpenThread(&native_handle, 0x20u, NULL, &client) ==
                   NT_STATUS_NOT_SUPPORTED && native_handle == 0x5151u,
               "NtOpenThread explicitly rejects a foreign client ID");
        nt_SetLastError(0);
        expect(!nt_SetThreadPriority((uintptr_t)foreign, -1) &&
               nt_GetLastError() == NT_ERROR_INVALID_HANDLE,
               "host PID value is never an authorized priority HANDLE");
        nt_SetLastError(0);
        struct nt_group_affinity group = {.group = 0, .mask = 1};
        expect(!nt_SetThreadGroupAffinity((uintptr_t)foreign, &group, NULL) &&
               nt_GetLastError() == NT_ERROR_INVALID_HANDLE,
               "host PID value is never an authorized group-affinity HANDLE");
        nt_SetLastError(0);
        expect(nt_GetPriorityClass((uintptr_t)foreign) == 0 &&
               nt_GetLastError() == NT_ERROR_INVALID_HANDLE,
               "host PID is not a Win32 process HANDLE");
        errno = 0;
        const int actual = getpriority(PRIO_PROCESS, (id_t)foreign);
        expect(errno == 0 && actual == base,
               "foreign Linux child retained its scheduler priority");
        (void)kill(foreign, SIGTERM);
        (void)waitpid(foreign, NULL, 0);
    }
    expect(nt_runtime_close_waitable(read_only) &&
           nt_runtime_close_waitable(write_only), "close process handles");
    if (failures == 0)
        printf("PASS priority classes: inherited nice=%d final=%d, rights, no partial multithread updates, relative thread nice\n", initial, base);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
