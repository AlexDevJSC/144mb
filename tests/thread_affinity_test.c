/* SPDX-License-Identifier: MIT */
/* Stage-4 real Linux pthread affinity and HANDLE-lifetime regression.
 * This test narrows its *own* test process's CPU affinity; never edits a
 * host process other than itself. It restores the original cpuset. */
#define _GNU_SOURCE
#include "sync.h"
#include "nt_services.h"
#include "winbase.h"

#include <sched.h>
#include <sys/resource.h>
#include <errno.h>
#include <sys/syscall.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

enum { THREAD_SET_INFORMATION = 0x20, THREAD_QUERY_LIMITED_INFORMATION = 0x800,
       THREAD_ALL_ACCESS = 0x1fffff, SYNCHRONIZE = 0x100000 };

static cpu_set_t expected;
static int failures;
static int expected_worker_nice;
static int32_t expected_worker_priority;

static void check(int value, const char *label)
{
    if (!value) {
        fprintf(stderr, "thread affinity failure: %s\n", label);
        ++failures;
    }
}

static uint64_t filetime_value(const struct nt_file_time *stamp)
{
    return ((uint64_t)stamp->high << 32) | stamp->low;
}

static uint32_t NT_MS_ABI affinity_worker(void *unused)
{
    (void)unused;
    cpu_set_t current;
    if (sched_getaffinity(0, sizeof(current), &current) != 0 ||
        !CPU_EQUAL(&current, &expected))
        return 0x1441u;
    return 0x144u;
}

static uint32_t NT_MS_ABI low_priority_worker(void *unused)
{
    (void)unused;
    errno = 0;
    int value = getpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid));
    return errno == 0 && value == expected_worker_nice &&
           nt_GetThreadPriority(nt_GetCurrentThread()) == expected_worker_priority ?
           0x144u : 0x1441u;
}

int main(void)
{
    /* Diagnostic only: do not change the service nice, host permissions or
     * scheduling assertions. This reports the inherited environment. */
    errno = 0;
    const int initial_nice = getpriority(PRIO_PROCESS, 0);
    const int initial_errno = errno;
    if(initial_errno || initial_nice < -20 || initial_nice > 19)return EXIT_FAILURE;
    const bool priority_representable=initial_nice<=17;
    expected_worker_nice=initial_nice+(priority_representable?2:0);
    expected_worker_priority=priority_representable?-1:0;
    struct rlimit nice_limit = {0,0};
    const int limit_status = getrlimit(RLIMIT_NICE, &nice_limit);
    fprintf(stderr, "priority diagnostic: inherited_nice=%d errno=%d rlimit_status=%d rlimit_nice_soft=%llu\n",
            initial_nice, initial_errno, limit_status, (unsigned long long)nice_limit.rlim_cur);
    cpu_set_t original;
    if (sched_getaffinity(0, sizeof(original), &original) != 0)
        return EXIT_FAILURE;
    struct nt_file_time created = {0}, ended = {0}, kernel_time = {0}, user_time = {0};
    check(nt_GetThreadTimes(nt_GetCurrentThread(), &created, &ended, &kernel_time, &user_time) &&
          filetime_value(&created) != 0 && filetime_value(&ended) == 0,
          "native current-thread FILETIME and CPU accounting");
    check(nt_GetProcessTimes(UINTPTR_MAX, &created, &ended, &kernel_time, &user_time) &&
          filetime_value(&created) != 0 && filetime_value(&ended) == 0,
          "native current-process FILETIME and CPU accounting");
    int selected = -1;
    for (int i = 0; i < CPU_SETSIZE; ++i)
        if (CPU_ISSET(i, &original)) {
            selected = i;
            break;
        }
    if (selected == -1) {
        /* The legacy thread-0 fixture cannot run on a high-only cpuset;
         * a process-wide query must nevertheless use a real primary group. */
        uintptr_t process_mask = 0, system_mask = 0;
        nt_SetLastError(0x144u);
        check(nt_GetProcessAffinityMask(UINTPTR_MAX, &process_mask, &system_mask) &&
              process_mask != 0 && process_mask == system_mask &&
              nt_GetLastError() == 0x144u,
              "process group query succeeds on high-only Linux cpuset");
        puts("SKIP legacy thread group0 fixture: no CPUs below 64 available");
        return failures ? EXIT_FAILURE : EXIT_SUCCESS;
    }

    CPU_ZERO(&expected);
    CPU_SET(selected, &expected);
    check(sched_setaffinity(0, sizeof(expected), &expected) == 0,
          "limit test process affinity");
    uintptr_t cpu_mask = (uintptr_t)UINT64_C(1);
    uintptr_t process_mask = 0, system_mask = 0;
    nt_SetLastError(0x1440u);
    check(nt_GetProcessAffinityMask(UINTPTR_MAX, &process_mask, &system_mask) &&
          process_mask == cpu_mask && system_mask == cpu_mask &&
          nt_GetLastError() == 0x1440u,
          "report actual sandbox CPU mask");
    uintptr_t self_query = nt_OpenProcess(0x1000u, 0, (uint32_t)getpid());
    check(self_query && nt_GetProcessAffinityMask(self_query, &process_mask, &system_mask),
          "query affinity with restricted process handle");
    uintptr_t self_terminate = nt_OpenProcess(1, 0, (uint32_t)getpid());
    nt_SetLastError(0);
    check(self_terminate != 0 &&
          !nt_GetProcessAffinityMask(self_terminate, &process_mask, &system_mask) &&
          nt_GetLastError() == NT_ERROR_ACCESS_DENIED,
          "deny process affinity query without rights");
    check(nt_runtime_close_waitable(self_query) &&
          nt_runtime_close_waitable(self_terminate), "close process aliases");
    nt_SetLastError(0);
    check(!nt_GetProcessAffinityMask(UINTPTR_MAX, NULL, &system_mask) &&
          nt_GetLastError() == NT_ERROR_INVALID_PARAMETER, "reject null mask output");

    uint32_t id = 0;
    uintptr_t thread = nt_CreateThread(NULL, 0, affinity_worker, NULL, 4, &id);
    check(thread && id, "create suspended worker");
    struct nt_file_time t_created = {0}, t_exited = {0}, t_kernel = {0}, t_user = {0};
    check(nt_GetThreadTimes(thread, &t_created, &t_exited, &t_kernel, &t_user) &&
          filetime_value(&t_created) != 0 && filetime_value(&t_exited) == 0,
          "suspended thread has creation time, not exit time");
    uintptr_t query_only = nt_OpenThread(THREAD_QUERY_LIMITED_INFORMATION, 0, id);
    nt_SetLastError(0);
    check(query_only && !nt_SetThreadAffinityMask(query_only, cpu_mask) &&
          nt_GetLastError() == NT_ERROR_ACCESS_DENIED,
          "deny affinity modification without set rights");

    nt_SetLastError(0);
    check(nt_SetThreadAffinityMask(thread, cpu_mask) == cpu_mask,
          "apply exact Linux processor set to suspended worker");
    check(!nt_SetThreadAffinityMask(thread, 0) &&
          nt_GetLastError() == NT_ERROR_INVALID_PARAMETER,
          "reject zero affinity mask");
    nt_SetLastError(0x9777u);
    check(nt_NtSetInformationThread(thread, 4, &cpu_mask, sizeof(cpu_mask)) ==
          NT_STATUS_SUCCESS && nt_GetLastError() == 0x9777u,
          "NT ThreadAffinityMask preserves LastError");
    check(nt_NtSetInformationThread(thread, 4, &cpu_mask, 1) ==
          NT_STATUS_INFO_LENGTH_MISMATCH &&
          nt_NtSetInformationThread(thread, 77, &cpu_mask, sizeof(cpu_mask)) ==
          NT_STATUS_INVALID_INFO_CLASS &&
          nt_NtSetInformationThread(thread, 4, NULL, sizeof(cpu_mask)) ==
          NT_STATUS_ACCESS_VIOLATION,
          "native affinity validation");

    uintptr_t alias = 0;
    check(nt_runtime_duplicate_waitable(thread, THREAD_SET_INFORMATION,
          0, 0, &alias) == NT_STATUS_SUCCESS && alias,
          "duplicate set-only thread handle");
    check(nt_SetThreadAffinityMask(alias, cpu_mask) == cpu_mask,
          "apply affinity via alias of same host thread");
    check(nt_runtime_close_waitable(alias) &&
          nt_runtime_close_waitable(query_only), "release restricted handles");
    check(nt_ResumeThread(thread) == 1 &&
          nt_WaitForSingleObject(thread, 5000) == 0,
          "thread executes on requested host CPU");
    uint32_t code = 0;
    check(nt_GetExitCodeThread(thread, &code) && code == 0x144u,
          "worker observed real CPU affinity");
    check(nt_runtime_close_waitable(thread), "release first thread");
    /* Only decrease Linux priority: restoring a lower nice value may
     * require CAP_SYS_NICE, so test on a disposable suspended thread. */
    id = 0;
    thread = nt_CreateThread(NULL, 0, low_priority_worker, NULL, 4, &id);
    check(thread && id, "create priority test worker");
    if (thread) {
        errno = 0;
        const int before_nice = getpriority(PRIO_PROCESS, (id_t)id);
        const int before_errno = errno;
        nt_SetLastError(0);
        const int32_t before_priority = nt_GetThreadPriority(thread);
        const uint32_t before_error = nt_GetLastError();
        fprintf(stderr, "priority diagnostic: worker_before_nice=%d errno=%d win32_priority=%d last_error=%u\n",
                before_nice, before_errno, (int)before_priority, before_error);
        check(before_errno==0 && before_nice==initial_nice && before_priority==0,
              "fresh worker inherits actual host baseline and Win32 NORMAL");
        query_only = nt_OpenThread(THREAD_QUERY_LIMITED_INFORMATION, 0, id);
        nt_SetLastError(0);
        check(query_only && !nt_SetThreadPriority(query_only, -1) &&
              nt_GetLastError() == NT_ERROR_ACCESS_DENIED,
              "query-only thread handle cannot change scheduling");
        nt_SetLastError(0);
        const int set_ok = nt_SetThreadPriority(thread, -1);
        const uint32_t set_error = nt_GetLastError();
        errno = 0;
        const int after_nice = getpriority(PRIO_PROCESS, (id_t)id);
        const int after_errno = errno;
        nt_SetLastError(0);
        const int32_t after_priority = nt_GetThreadPriority(thread);
        const uint32_t after_error = nt_GetLastError();
        fprintf(stderr, "priority diagnostic: set_ok=%d set_error=%u worker_after_nice=%d errno=%d win32_priority=%d last_error=%u\n",
                set_ok, set_error, after_nice, after_errno, (int)after_priority, after_error);
        if(priority_representable)
            check(set_ok, "set BELOW_NORMAL via inherited Linux nice + 2");
        else
            check(!set_ok && set_error==NT_ERROR_NOT_SUPPORTED,
                  "unrepresentable nice above 19 rejected without change");
        check(after_errno==0 && after_nice==expected_worker_nice &&
              after_priority==expected_worker_priority, "read real Linux relative priority mapping");
        nt_SetLastError(0);
        check(!nt_SetThreadPriority(thread, 3) &&
              nt_GetLastError() == NT_ERROR_INVALID_PARAMETER,
              "reject unknown Win32 priority");
        uintptr_t set_only = nt_OpenThread(THREAD_SET_INFORMATION, 0, id);
        nt_SetLastError(0);
        check(set_only && nt_GetThreadPriority(set_only) == INT32_MAX &&
              nt_GetLastError() == NT_ERROR_ACCESS_DENIED,
              "set-only handle cannot query scheduling");
        check(nt_ResumeThread(thread) == 1 &&
              nt_WaitForSingleObject(thread, 5000) == 0,
              "release priority-test worker");
        uint32_t low_code = 0;
        check(nt_GetExitCodeThread(thread, &low_code) && low_code == 0x144u,
              "worker observes exact inherited-relative nice and priority on its own Linux TID");
        check(nt_GetThreadTimes(thread, &t_created, &t_exited, &t_kernel, &t_user) &&
              filetime_value(&t_exited) >= filetime_value(&t_created) &&
              filetime_value(&t_exited) != 0,
              "terminated thread retains exact exit timestamp and rusage");
        nt_SetLastError(0);
        check(!nt_GetThreadTimes(set_only, &t_created, &t_exited, &t_kernel, &t_user) &&
              nt_GetLastError() == NT_ERROR_ACCESS_DENIED,
              "set-only handle cannot query thread times");
        check(nt_runtime_close_waitable(query_only) &&
              nt_runtime_close_waitable(set_only) &&
              nt_runtime_close_waitable(thread),
              "close priority worker and restricted handles");
    }
    nt_SetLastError(0);
    check(nt_GetThreadPriority(0) == INT32_MAX &&
          nt_GetLastError() == NT_ERROR_INVALID_HANDLE, "invalid thread query");


    /* Drop the original handle while a worker still owns the canonical
     * thread state. Open/duplicate/close/wait cannot recycle a live slot. */
    for (int i = 0; i < 48; ++i) {
        id = 0;
        thread = nt_CreateThread(NULL, 0, affinity_worker, NULL, 4, &id);
        if (!thread || !id) { check(0, "stress: create"); break; }
        alias = 0;
        if (nt_runtime_duplicate_waitable(thread, THREAD_ALL_ACCESS,
              0, 0, &alias) != NT_STATUS_SUCCESS || !alias) {
            check(0, "stress: duplicate");
            break;
        }
        check(nt_runtime_close_waitable(thread), "stress: close original");
        check(nt_ResumeThread(alias) == 1, "stress: resume via alias");
        check(nt_WaitForSingleObject(alias, 5000) == 0, "stress: join via alias");
        check(nt_GetExitCodeThread(alias, &code) && code == 0x144u,
              "stress: real host affinity");
        check(nt_runtime_close_waitable(alias), "stress: close last alias");
    }
    check(sched_setaffinity(0, sizeof(original), &original) == 0,
          "restore original host affinity");
    if (!failures)
        puts("PASS stage-4 CPU affinity, priorities, FILETIME/rusage, handle rights, and 48 thread lifetimes");
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
