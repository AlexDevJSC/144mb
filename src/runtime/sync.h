/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_SYNC_H
#define NTNATIVE_SYNC_H

#include "compat.h"
#include "ntnative/counter.h"

typedef uint32_t (NT_MS_ABI *nt_thread_start)(void *);
typedef void (NT_MS_ABI *nt_fls_callback)(void *);

void NT_MS_ABI nt_InitializeCriticalSection(void *section);
int32_t NT_MS_ABI nt_InitializeCriticalSectionEx(void *section, uint32_t spin, uint32_t flags);
void NT_MS_ABI nt_EnterCriticalSection(void *section);
void NT_MS_ABI nt_LeaveCriticalSection(void *section);
void NT_MS_ABI nt_DeleteCriticalSection(void *section);
void NT_MS_ABI nt_AcquireSRWLockExclusive(void *lock);
uint8_t NT_MS_ABI nt_TryAcquireSRWLockExclusive(void *lock);
void NT_MS_ABI nt_ReleaseSRWLockExclusive(void *lock);
int32_t NT_MS_ABI nt_SleepConditionVariableSRW(void *condition, void *lock, uint32_t timeout, uint32_t flags);
void NT_MS_ABI nt_WakeConditionVariable(void *condition);
void NT_MS_ABI nt_WakeAllConditionVariable(void *condition);
int32_t NT_MS_ABI nt_InitOnceBeginInitialize(void *once, uint32_t flags, int32_t *pending, void **context);
int32_t NT_MS_ABI nt_InitOnceComplete(void *once, uint32_t flags, void *context);

uintptr_t NT_MS_ABI nt_CreateEventW(const void *security, int32_t manual, int32_t initial, const uint16_t *name);
uintptr_t NT_MS_ABI nt_OpenEventW(uint32_t access, int32_t inherit, const uint16_t *name);
uintptr_t NT_MS_ABI nt_CreateSemaphoreW(const void *security, int32_t initial,
                                        int32_t maximum, const uint16_t *name);
uintptr_t NT_MS_ABI nt_OpenSemaphoreW(uint32_t access, int32_t inherit, const uint16_t *name);
int32_t NT_MS_ABI nt_ReleaseSemaphore(uintptr_t handle, int32_t count, int32_t *previous);
uintptr_t NT_MS_ABI nt_CreateMutexW(const void *, int32_t, const uint16_t *);
uintptr_t NT_MS_ABI nt_CreateMutexA(const void *, int32_t, const char *);
uintptr_t NT_MS_ABI nt_OpenMutexW(uint32_t, int32_t, const uint16_t *);
uintptr_t NT_MS_ABI nt_OpenMutexA(uint32_t, int32_t, const char *);
int32_t NT_MS_ABI nt_ReleaseMutex(uintptr_t);
int32_t NT_MS_ABI nt_SetEvent(uintptr_t event);
int32_t NT_MS_ABI nt_ResetEvent(uintptr_t event);
uint32_t NT_MS_ABI nt_WaitForSingleObject(uintptr_t handle, uint32_t milliseconds);
uint32_t NT_MS_ABI nt_WaitForSingleObjectEx(uintptr_t handle, uint32_t milliseconds, int32_t alertable);
uint32_t NT_MS_ABI nt_WaitForMultipleObjects(uint32_t count, const uintptr_t *handles,
                                          int32_t all, uint32_t milliseconds);
uint32_t NT_MS_ABI nt_WaitForMultipleObjectsEx(uint32_t count, const uintptr_t *handles,
                                            int32_t all, uint32_t milliseconds, int32_t alertable);
/* Host-only retained local event, not an exposed guest HANDLE. The
 * caller must release after all host callbacks have stopped. */
struct nt_host_event;
struct nt_host_event *nt_runtime_retain_local_event(uintptr_t handle);
void nt_runtime_signal_local_event(struct nt_host_event *event);
void nt_runtime_release_local_event(struct nt_host_event *event);
bool nt_runtime_close_waitable(uintptr_t handle);
nt_status nt_runtime_close_waitable_status(uintptr_t handle);
bool nt_runtime_set_waitable_flags(uintptr_t handle, uint32_t mask, uint32_t flags);
uint32_t nt_runtime_count_waitable_handles(void);
bool nt_runtime_has_inheritable_waitables(void);
bool nt_runtime_get_waitable_flags(uintptr_t handle, uint32_t *flags);
nt_status nt_runtime_duplicate_waitable(uintptr_t source, uint32_t access,
                                         uint32_t attributes, uint32_t options,
                                         uintptr_t *target);
uintptr_t NT_MS_ABI nt_GetCurrentThread(void);
uint32_t NT_MS_ABI nt_GetProcessId(uintptr_t handle);
uintptr_t NT_MS_ABI nt_OpenProcess(uint32_t access, int32_t inherit, uint32_t process_id);
nt_status nt_runtime_check_self_process(uintptr_t handle, uint32_t any_access);
uint32_t NT_MS_ABI nt_GetProcessIdOfThread(uintptr_t handle);
uint32_t NT_MS_ABI nt_QueueUserAPC(void (NT_MS_ABI *callback)(uintptr_t),
                                   uintptr_t handle, uintptr_t data);
uint32_t NT_MS_ABI nt_SleepEx(uint32_t milliseconds, int32_t alertable);
uint32_t NT_MS_ABI nt_QueueUserAPC2(void (NT_MS_ABI *callback)(uintptr_t),
                                     uintptr_t handle, uintptr_t data, uint32_t flags);
/* Host-only supervisor control plane: translate a real local NT HANDLE
 * (with access rights checked) to a generation-pinned parent IPC lease.
 * Never expose this helper through KERNEL32/NTDLL guest imports. */
struct nt_broker_thread_info;
bool nt_runtime_supervisor_open_thread_handle(uintptr_t handle, uint32_t rights,
    struct nt_broker_thread_info *identity, uint64_t *capability);
uint32_t NT_MS_ABI nt_GetThreadId(uintptr_t handle);
uintptr_t NT_MS_ABI nt_OpenThread(uint32_t access, int32_t inherit, uint32_t thread_id);
nt_status nt_runtime_query_thread(uintptr_t handle, uint32_t *thread_id,
                                   uintptr_t *teb, uint32_t *exit_code);
nt_status nt_runtime_query_thread_scheduling(uintptr_t handle, uintptr_t *affinity,
                                             int32_t *priority);
uintptr_t NT_MS_ABI nt_CreateRemoteThread(uintptr_t process, const void *security,
    size_t stack, nt_thread_start start, void *parameter, uint32_t flags, uint32_t *thread_id);
uintptr_t NT_MS_ABI nt_CreateRemoteThreadEx(uintptr_t process, const void *security,
    size_t stack, nt_thread_start start, void *parameter, uint32_t flags,
    const void *attributes, uint32_t *thread_id);
uintptr_t NT_MS_ABI nt_CreateThread(const void *security, size_t stack, nt_thread_start start,
                                   void *parameter, uint32_t flags, uint32_t *thread_id);
uint32_t NT_MS_ABI nt_SuspendThread(uintptr_t handle);
uint32_t NT_MS_ABI nt_ResumeThread(uintptr_t handle);
int32_t NT_MS_ABI nt_GetThreadContext(uintptr_t handle, struct nt_context64 *context);
int32_t NT_MS_ABI nt_SetThreadContext(uintptr_t handle, const struct nt_context64 *context);
/* x64 GROUP_AFFINITY layout: KAFFINITY, USHORT Group, USHORT Reserved[3].
 * This bridge reports actual Linux kernel affinity. It does not invent
 * CPU groups for unsupported host schedulers or foreign Windows threads. */
struct nt_processor_number {
    uint16_t group;
    uint8_t number;
    uint8_t reserved;
};
uint32_t NT_MS_ABI nt_GetCurrentProcessorNumber(void);
void NT_MS_ABI nt_GetCurrentProcessorNumberEx(struct nt_processor_number *result);
uint16_t NT_MS_ABI nt_GetActiveProcessorGroupCount(void);
uint32_t NT_MS_ABI nt_GetActiveProcessorCount(uint16_t group);
int32_t NT_MS_ABI nt_GetProcessGroupAffinity(uintptr_t process, uint16_t *count,
                                             uint16_t *groups);
struct nt_group_affinity {
    uintptr_t mask;
    uint16_t group;
    uint16_t reserved[3];
};
int32_t NT_MS_ABI nt_GetThreadGroupAffinity(uintptr_t handle,
                                            struct nt_group_affinity *result);
int32_t NT_MS_ABI nt_SetThreadGroupAffinity(uintptr_t handle,
                                            const struct nt_group_affinity *desired,
                                            struct nt_group_affinity *previous);
uintptr_t NT_MS_ABI nt_SetThreadAffinityMask(uintptr_t handle, uintptr_t mask);
int32_t NT_MS_ABI nt_SetThreadPriority(uintptr_t handle, int32_t priority);
int32_t NT_MS_ABI nt_GetThreadPriority(uintptr_t handle);
int32_t NT_MS_ABI nt_GetThreadPriorityBoost(uintptr_t handle, int32_t *disabled);
int32_t NT_MS_ABI nt_SetThreadPriorityBoost(uintptr_t handle, int32_t disabled);
int32_t NT_MS_ABI nt_GetProcessPriorityBoost(uintptr_t handle, int32_t *disabled);
int32_t NT_MS_ABI nt_SetProcessPriorityBoost(uintptr_t handle, int32_t disabled);
uint32_t NT_MS_ABI nt_GetPriorityClass(uintptr_t process);
int32_t NT_MS_ABI nt_SetPriorityClass(uintptr_t process, uint32_t priority_class);
int32_t nt_runtime_current_process_base_priority(void);
int32_t NT_MS_ABI nt_GetThreadTimes(uintptr_t handle, struct nt_file_time *created,
    struct nt_file_time *exited, struct nt_file_time *kernel, struct nt_file_time *user);
int32_t NT_MS_ABI nt_GetProcessTimes(uintptr_t handle, struct nt_file_time *created,
    struct nt_file_time *exited, struct nt_file_time *kernel, struct nt_file_time *user);
int32_t NT_MS_ABI nt_GetProcessAffinityMask(uintptr_t process, uintptr_t *process_mask,
                                            uintptr_t *system_mask);
int32_t NT_MS_ABI nt_SetProcessAffinityMask(uintptr_t process, uintptr_t mask);
void NT_MS_ABI nt_ExitThread(uint32_t code);
int32_t NT_MS_ABI nt_TerminateThread(uintptr_t thread, uint32_t code);
void NT_MS_ABI nt_FreeLibraryAndExitThread(uintptr_t module, uint32_t code);
int32_t NT_MS_ABI nt_GetExitCodeThread(uintptr_t thread, uint32_t *code);
int32_t NT_MS_ABI nt_SetThreadDescription(uintptr_t thread, const uint16_t *description);
int32_t NT_MS_ABI nt_GetThreadDescription(uintptr_t thread, uint16_t **description);
uint32_t NT_MS_ABI nt_FlsAlloc(nt_fls_callback callback);
int32_t NT_MS_ABI nt_FlsFree(uint32_t index);
void *NT_MS_ABI nt_FlsGetValue(uint32_t index);
int32_t NT_MS_ABI nt_FlsSetValue(uint32_t index, void *value);
void nt_runtime_run_fls_cleanup(void);

#endif
