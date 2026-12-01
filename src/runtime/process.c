/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "winbase.h"
#include "winfile.h"
#include "child_process.h"
#include "sync.h"
#include "thread_broker_ipc.h"
#include "thread_broker_auth.h"
#include "thread_broker_registry.h"
#include "ntnative/guest_boundary_runtime.h"

#include <errno.h>
#include <sys/random.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <sys/prctl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/mman.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

enum { COMMAND_LINE_MAX = 32767, MAX_ARGUMENTS = 4096 };

static struct {
    uintptr_t module;
    const char *path, *line;
    uint16_t *wide_path, *wide_line;
    size_t image_size, tls_callback_count;
    uint32_t entry_rva;
    struct nt_guest_tls tls;
    const unsigned char *tls_callbacks;
    char **argv;
    char *arguments;
    int argc;
    struct nt_guest_process process;
    uint16_t initial_directory[PATH_MAX];
    uint16_t *initial_environment;
    bool process_ready;
} guest;
static pthread_mutex_t guest_process_lock = PTHREAD_MUTEX_INITIALIZER;
struct guest_ldr_module_record {
    struct guest_ldr_module_record *next;
    uintptr_t base;
    struct nt_guest_ldr_entry entry;
    uint16_t *wide_path;
};
static struct guest_ldr_module_record *external_modules;

static void insert_link(struct nt_guest_list_entry *head, struct nt_guest_list_entry *item)
{
    struct nt_guest_list_entry *tail = (struct nt_guest_list_entry *)head->blink;
    item->flink = (uintptr_t)head;
    item->blink = (uintptr_t)tail;
    tail->flink = (uintptr_t)item;
    head->blink = (uintptr_t)item;
}

static void remove_link(struct nt_guest_list_entry *item)
{
    if (item->flink == 0 || item->blink == 0)
        return;
    struct nt_guest_list_entry *prev = (struct nt_guest_list_entry *)item->blink;
    struct nt_guest_list_entry *next = (struct nt_guest_list_entry *)item->flink;
    prev->flink = (uintptr_t)next;
    next->blink = (uintptr_t)prev;
    item->flink = item->blink = 0;
}

bool nt_runtime_guest_register_dll(uintptr_t base, size_t bytes, uintptr_t entry,
                                    const char *guest_full_path)
{
    if (base == 0 || guest_full_path == NULL || bytes == 0 || bytes > UINT32_MAX)
        return false;
    struct guest_ldr_module_record *record = calloc(1, sizeof(*record));
    if (record == NULL)
        return false;
    record->wide_path = nt_runtime_utf8_to_wide(guest_full_path);
    if (record->wide_path == NULL) {
        free(record);
        return false;
    }
    size_t length = nt_runtime_wide_length(record->wide_path, 32767);
    if (length == 32767 || length > UINT16_MAX / sizeof(uint16_t) - 1) {
        free(record->wide_path);
        free(record);
        return false;
    }
    size_t leaf = 0;
    for (size_t i = 0; i < length; ++i)
        if (record->wide_path[i] == '\\' || record->wide_path[i] == '/')
            leaf = i + 1;
    record->base = base;
    record->entry = (struct nt_guest_ldr_entry){
        .dll_base = base, .entry_point = entry, .image_size = (uint32_t)bytes,
        .full_name = {(uint16_t)(length * 2), (uint16_t)((length + 1) * 2), record->wide_path},
        .base_name = {(uint16_t)((length - leaf) * 2),
                      (uint16_t)((length - leaf + 1) * 2), record->wide_path + leaf}
    };
    pthread_mutex_lock(&guest_process_lock);
    bool accepted = guest.process_ready;
    for (struct guest_ldr_module_record *current = external_modules; current; current = current->next)
        if (current->base == base)
            accepted = false;
    if (accepted) {
        insert_link(&guest.process.loader.load_order, &record->entry.load_links);
        insert_link(&guest.process.loader.memory_order, &record->entry.memory_links);
        insert_link(&guest.process.loader.initialization_order, &record->entry.initialization_links);
        record->next = external_modules;
        external_modules = record;
    }
    pthread_mutex_unlock(&guest_process_lock);
    if (!accepted) {
        free(record->wide_path);
        free(record);
    }
    return accepted;
}

void nt_runtime_guest_unregister_dll(uintptr_t base)
{
    pthread_mutex_lock(&guest_process_lock);
    struct guest_ldr_module_record **link = &external_modules;
    while (*link != NULL && (*link)->base != base)
        link = &(*link)->next;
    struct guest_ldr_module_record *found = *link;
    if (found != NULL) {
        *link = found->next;
        remove_link(&found->entry.load_links);
        remove_link(&found->entry.memory_links);
        remove_link(&found->entry.initialization_links);
    }
    pthread_mutex_unlock(&guest_process_lock);
    if (found != NULL) {
        free(found->wide_path);
        free(found);
    }
}



static void clear_argv(void)
{
    free(guest.argv);
    free(guest.arguments);
    guest.argv = NULL;
    guest.arguments = NULL;
    guest.argc = 0;
}

bool nt_runtime_set_guest_image(uintptr_t module, const char *path, const char *command_line)
{
    if (module != 0 && (path == NULL || *path == '\0' || command_line == NULL ||
        strnlen(path, COMMAND_LINE_MAX) == COMMAND_LINE_MAX ||
        strnlen(command_line, COMMAND_LINE_MAX) == COMMAND_LINE_MAX))
        return false;
    uint16_t *wide_path = module != 0 ? nt_runtime_utf8_to_wide(path) : NULL;
    uint16_t *wide_line = module != 0 ? nt_runtime_utf8_to_wide(command_line) : NULL;
    if (module != 0 && (wide_path == NULL || wide_line == NULL)) {
        free(wide_path);
        free(wide_line);
        return false;
    }
    clear_argv();
    while (external_modules != NULL)
        nt_runtime_guest_unregister_dll(external_modules->base);
    free(guest.initial_environment);
    guest.initial_environment = NULL;
    guest.process_ready = false;
    free(guest.wide_path);
    free(guest.wide_line);
    guest.module = module;
    guest.path = module != 0 ? path : NULL;
    guest.line = module != 0 ? command_line : NULL;
    guest.wide_path = wide_path;
    guest.wide_line = wide_line;
    guest.image_size = 0;
    guest.entry_rva = 0;
    guest.tls = (struct nt_guest_tls){0};
    guest.tls_callbacks = NULL;
    guest.tls_callback_count = 0;
    return true;
}

static struct nt_guest_unicode_string process_string(uint16_t *buffer)
{
    if (!buffer)
        return (struct nt_guest_unicode_string){0};
    size_t length = nt_runtime_wide_length(buffer, UINT16_MAX / sizeof(*buffer) - 1);
    return (struct nt_guest_unicode_string){
        (uint16_t)(length * sizeof(*buffer)), (uint16_t)((length + 1) * sizeof(*buffer)), buffer,
    };
}

/* Minimal direct process tests may link without the optional hardware
 * bridge; full runtime links it as a normal component. */
extern bool nt_runtime_guest_hardware_fault_thread_attach(void)
    __attribute__((weak));
extern bool nt_runtime_guest_hardware_fault_install(void)
    __attribute__((weak));
extern bool nt_runtime_guest_async_apc_install(void)
    __attribute__((weak));
extern bool nt_runtime_guest_async_apc_thread_attach(void)
    __attribute__((weak));

bool nt_runtime_enter_guest_thread(struct nt_guest_thread *thread, uintptr_t module,
                                   const struct nt_guest_tls *initial)
{
    /* The worker configures the guest image before starting any PE thread. */
    if (!module || module != guest.module)
        return false;
    pthread_mutex_lock(&guest_process_lock);
    if (!guest.process_ready) {
        guest.initial_environment = nt_GetEnvironmentStringsW();
        if (!guest.initial_environment) {
            pthread_mutex_unlock(&guest_process_lock);
            return false;
        }
        nt_guest_process_init(&guest.process, module, nt_GetProcessHeap());
        struct nt_guest_process_parameters *parameters = &guest.process.parameters;
        parameters->input = nt_GetStdHandle((uint32_t)-10);
        parameters->output = nt_GetStdHandle((uint32_t)-11);
        parameters->error = nt_GetStdHandle((uint32_t)-12);
        uint32_t length = nt_GetCurrentDirectoryW(PATH_MAX, guest.initial_directory);
        if (length && length < PATH_MAX)
            parameters->current_directory = process_string(guest.initial_directory);
        parameters->image_path = process_string(guest.wide_path);
        parameters->command_line = process_string(guest.wide_line);
        parameters->environment = guest.initial_environment;
        nt_guest_process_bind_image(&guest.process, &parameters->image_path, guest.image_size);
        if (guest.image_size > 0 && guest.entry_rva < guest.image_size)
            guest.process.image_entry.entry_point = module + guest.entry_rva;
        guest.process_ready = true;
    }
    pthread_mutex_unlock(&guest_process_lock);
    if (!nt_guest_thread_enter_in_process(thread, module, initial, &guest.process))
        return false;
    if (nt_guest_boundary_current_session() != NULL &&
        !nt_guest_boundary_thread_attach((uintptr_t)nt_guest_thread_teb())) {
        (void)nt_guest_thread_leave(thread);
        return false;
    }
    /* A reviewed PE loader (not a guest import) supplies the immutable
     * .text grant. Install the CPU signal stack even for an image with no
     * .pdata so a pure PE loop can receive a private special-APC nudge.
     * The APC signal is optional if the host already owns that realtime
     * signal; regular import-return dispatch remains available. */
    uintptr_t code_begin = 0, code_end = 0;
    const bool trusted_pe =
        nt_guest_boundary_import_gate_enabled() &&
        nt_guest_boundary_get_image_range(&code_begin, &code_end);
    if (!nt_runtime_external_module_prepare_thread(thread) ||
        (trusted_pe && nt_runtime_guest_hardware_fault_install != NULL &&
         !nt_runtime_guest_hardware_fault_install()) ||
        (nt_runtime_guest_hardware_fault_thread_attach != NULL &&
         !nt_runtime_guest_hardware_fault_thread_attach())) {
        (void)nt_guest_thread_leave(thread);
        return false;
    }
    if (trusted_pe && nt_runtime_guest_async_apc_install != NULL &&
        nt_runtime_guest_async_apc_thread_attach != NULL &&
        nt_runtime_guest_async_apc_install() &&
        !nt_runtime_guest_async_apc_thread_attach()) {
        (void)nt_guest_thread_leave(thread);
        return false;
    }
    return true;
}

void nt_runtime_set_guest_image_extent(size_t size) { guest.image_size = size; }
void nt_runtime_set_guest_image_entrypoint(uint32_t rva) { guest.entry_rva = rva; }

void nt_runtime_set_guest_tls(const struct nt_guest_tls *initial, const unsigned char *callbacks, size_t count)
{
    guest.tls = *initial;
    guest.tls_callbacks = callbacks;
    guest.tls_callback_count = count;
}

const struct nt_guest_tls *nt_runtime_guest_tls(void) { return &guest.tls; }

void nt_runtime_notify_tls(uint32_t reason)
{
    if (reason == 2) /* DLL_THREAD_ATTACH, before EXE static TLS callbacks */
        nt_runtime_external_module_thread_event(reason);
    typedef void (NT_MS_ABI *tls_callback)(void *, uint32_t, void *);
    for (size_t i = 0; i < guest.tls_callback_count; ++i) {
        tls_callback callback;
        memcpy(&callback, guest.tls_callbacks + i * sizeof(callback), sizeof(callback));
        callback((void *)guest.module, reason, NULL);
    }
    if (reason == 3) /* DLL_THREAD_DETACH, after EXE static TLS callbacks */
        nt_runtime_external_module_thread_event(reason);
}

uintptr_t nt_runtime_guest_image_at(uintptr_t address)
{
    if (guest.module != 0 && address >= guest.module &&
        address - guest.module < guest.image_size)
        return guest.module;
    return nt_runtime_external_module_at(address);
}

char *NT_MS_ABI nt_GetCommandLineA(void) { return (char *)guest.line; }
uint16_t *NT_MS_ABI nt_GetCommandLineW(void) { return guest.wide_line; }

uint32_t NT_MS_ABI nt_GetModuleFileNameW(uintptr_t module, uint16_t *buffer, uint32_t size)
{
    const bool main_image = module == 0 || module == guest.module;
    const char *external = main_image ? NULL : nt_runtime_external_module_filename(module);
    if (guest.module == 0 || (!main_image && external == NULL)) {
        nt_SetLastError(NT_ERROR_MOD_NOT_FOUND);
        return 0;
    }
    if (size == 0 || buffer == NULL) {
        nt_SetLastError(size == 0 ? NT_ERROR_INSUFFICIENT_BUFFER : NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    uint16_t *temporary = external != NULL ? nt_runtime_utf8_to_wide(external) : NULL;
    if (external != NULL && temporary == NULL) {
        nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    const uint16_t *full = temporary != NULL ? temporary : guest.wide_path;
    size_t length = nt_runtime_wide_length(full, COMMAND_LINE_MAX);
    const bool truncated = length >= size;
    if (truncated)
        length = size - 1;
    memcpy(buffer, full, length * sizeof(*buffer));
    buffer[length] = 0;
    free(temporary);
    if (truncated)
        nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
    return truncated ? size : (uint32_t)length;
}

uintptr_t NT_MS_ABI nt_RtlPcToFileHeader(const void *address, uintptr_t *image)
{
    const uintptr_t base = nt_runtime_guest_image_at((uintptr_t)address);
    if (image != NULL)
        *image = base;
    return base;
}

uintptr_t nt_runtime_guest_module(void)
{
    return guest.module;
}

uint32_t NT_MS_ABI nt_GetModuleFileNameA(uintptr_t module, char *buffer, uint32_t size)
{
    const bool main_image = module == 0 || module == guest.module;
    const char *source = main_image ? guest.path : nt_runtime_external_module_filename(module);
    if (guest.module == 0 || source == NULL) {
        nt_SetLastError(NT_ERROR_MOD_NOT_FOUND);
        return 0;
    }
    if (size == 0 || buffer == NULL) {
        nt_SetLastError(size == 0 ? NT_ERROR_INSUFFICIENT_BUFFER : NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const size_t length = strlen(source);
    if (length >= size) {
        memcpy(buffer, source, size - 1);
        buffer[size - 1] = '\0';
        nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
        return size;
    }
    memcpy(buffer, source, length + 1);
    return (uint32_t)length;
}

static bool separator(char byte)
{
    return byte == ' ' || byte == '\t';
}

static const char *program_name(const char *p, char **copy)
{
    bool quoted = false;
    while (*p != '\0' && (quoted || !separator(*p))) {
        if (*p == '"')
            quoted = !quoted;
        else if (copy != NULL)
            *(*copy)++ = *p;
        ++p;
    }
    return p;
}

char *NT_MS_ABI nt_get_narrow_winmain_command_line(void)
{
    if (guest.line == NULL) {
        errno = EINVAL;
        return NULL;
    }
    const char *p = program_name(guest.line, NULL);
    while (separator(*p))
        ++p;
    return (char *)p;
}

static const char *copy_argument(const char *p, char **output)
{
    bool quoted = false;
    while (*p != '\0' && (quoted || !separator(*p))) {
        const char *first = p;
        while (*p == '\\')
            ++p;
        size_t slashes = (size_t)(p - first);
        if (*p != '"') {
            while (slashes != 0) {
                *(*output)++ = '\\';
                --slashes;
            }
            if (*p == '\0' || (!quoted && separator(*p)))
                break;
            *(*output)++ = *p++;
        } else {
            for (size_t i = 0; i < slashes / 2; ++i)
                *(*output)++ = '\\';
            ++p;
            if ((slashes & 1) != 0 || (quoted && *p == '"')) {
                *(*output)++ = '"';
                if ((slashes & 1) == 0)
                    ++p;
            } else {
                quoted = !quoted;
            }
        }
    }
    return p;
}

int NT_MS_ABI nt_configure_narrow_argv(int mode)
{
    if (mode == 0) {
        clear_argv();
        return 0;
    }
    if (mode != 1 || guest.line == NULL) {
        errno = mode == 2 ? ENOTSUP : EINVAL;
        return -1;
    }
    const bool empty_line = *guest.line == '\0';
    const char *line = empty_line ? guest.path : guest.line;
    char **argv = calloc(MAX_ARGUMENTS + 1, sizeof(*argv));
    char *arguments = malloc(strlen(line) + 2);
    if (argv == NULL || arguments == NULL) {
        free(argv);
        free(arguments);
        errno = ENOMEM;
        return -1;
    }
    char *out = arguments;
    int count = 1;
    argv[0] = out;
    const char *p;
    if (empty_line) {
        const size_t length = strlen(line);
        memcpy(out, line, length);
        out += length;
        p = line + length;
    } else {
        p = program_name(line, &out);
    }
    *out++ = '\0';
    while (*p != '\0') {
        while (separator(*p))
            ++p;
        if (*p == '\0')
            break;
        if (count == MAX_ARGUMENTS) {
            free(argv);
            free(arguments);
            errno = E2BIG;
            return -1;
        }
        argv[count++] = out;
        p = copy_argument(p, &out);
        *out++ = '\0';
    }
    clear_argv();
    guest.argv = argv;
    guest.arguments = arguments;
    guest.argc = count;
    return 0;
}

const char *const *nt_runtime_guest_argv(int *count)
{
    *count = guest.argc;
    return (const char *const *)guest.argv;
}

static int worker_status_fd = -1;
/* Trusted launcher-only opt-in. No guest PE import resolves this toggle.
 * The existing fork is the correct topology for ptrace: parent of the
 * actual executing PE guest owns the authenticated broker and child pidfd.
 * This works for both top-level and recursively launched PE processes. */
static bool supervisor_ipc_requested;
static bool supervisor_thread_control_requested;
/* Trusted-host-only opt-in for controlled PE compatibility fixtures.
 * External PE images never receive this grant by default. */
void nt_runtime_enable_supervisor_thread_control(void)
{
    supervisor_ipc_requested = true;
    supervisor_thread_control_requested = true;
}

void nt_runtime_enable_supervisor_ipc(void)
{
    supervisor_ipc_requested = true;
}

/* The opt-in asynchronous supervisor permits stops only if every
 * native import can prove its unwind behavior. CET SHSTK cannot change
 * underneath a return-address-rewriting import gate. SHSTK_STATUS is
 * read-only and remains available; mutating/future SHSTK requests are
 * rejected in the child kernel, including direct guest syscall attempts.
 * This is installed ONLY in a trusted supervisor-enabled fixture process,
 * not in normal user applications and not in the parent supervisor. */
static bool install_supervised_cet_seccomp(void)
{
#if defined(__linux__) && defined(__x86_64__) && defined(SYS_arch_prctl)
    const struct sock_filter filter[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
                 offsetof(struct seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
                 offsetof(struct seccomp_data, nr)),
        /* Reject x32 syscall-number bit instead of permitting a second
         * ABI to bypass the arch_prctl argument check. */
        BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, UINT32_C(0x40000000), 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_arch_prctl, 0, 4),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
                 offsetof(struct seccomp_data, args[0])),
        /* Permit the kernel-owned read-only status query only. Unknown
         * future codes in the SHSTK namespace remain denied as well. */
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, UINT32_C(0x5005), 2, 0),
        BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, UINT32_C(0x5000), 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
    };
    struct sock_fprog program = {
        .len = (unsigned short)(sizeof(filter) / sizeof(filter[0])),
        .filter = (struct sock_filter *)filter
    };
    if (prctl(PR_SET_NO_NEW_PRIVS, 1L, 0L, 0L, 0L) != 0)
        return false;
    return prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0;
#else
    return false; /* Fail closed if this kernel lacks the enforcement. */
#endif
}

static _Noreturn void finish_worker(uint32_t code)
{
    ssize_t result;
    do {
        result = write(worker_status_fd, &code, sizeof(code));
    } while (result < 0 && errno == EINTR);
    _Exit(result == sizeof(code) ? EXIT_SUCCESS : EXIT_FAILURE);
}

bool nt_runtime_run_fixture(nt_int_callback entry, uint32_t *exit_code)
{
    if (entry == NULL || exit_code == NULL || worker_status_fd >= 0)
        return false;
    int channel[2];
    if (pipe(channel) != 0)
        return false;
    /* Shared before fork: the direct parent must observe each live
     * guest TID's phase without reading a PE-controlled UNIX pointer.
     * The detached server takes ownership after a successful start. */
    struct nt_guest_boundary_session *boundary = NULL;
    if (supervisor_ipc_requested) {
        boundary = mmap(NULL, sizeof(*boundary), PROT_READ | PROT_WRITE,
                        MAP_ANONYMOUS | MAP_SHARED, -1, 0);
        if (boundary == MAP_FAILED) {
            close(channel[0]);
            close(channel[1]);
            return false;
        }
        memset(boundary, 0, sizeof(*boundary));
    }
    int supervisor_socket[2] = {-1, -1};
    uint8_t secret[16] = {0};
    if (supervisor_ipc_requested &&
        (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0,
                    supervisor_socket) != 0 ||
         !nt_thread_broker_generate_secret(secret))) {
        close(channel[0]);
        close(channel[1]);
        if (supervisor_socket[0] >= 0) close(supervisor_socket[0]);
        if (supervisor_socket[1] >= 0) close(supervisor_socket[1]);
        if (boundary != NULL) (void)munmap(boundary, sizeof(*boundary));
        return false;
    }
    const pid_t child = fork();
    if (child == 0) {
        close(channel[0]);
        worker_status_fd = channel[1];
        /* Never authorise an async stop if this child cannot enforce a
         * fixed CET policy against direct guest syscalls. */
        if (supervisor_thread_control_requested &&
            !install_supervised_cet_seccomp())
            _Exit(EXIT_FAILURE);
        nt_guest_boundary_install_child_session(boundary);
        if (supervisor_ipc_requested) {
            close(supervisor_socket[0]);
            /* Recursive --child runs already carry their *parent's*
             * broker socket. Never send grandchild RPCs on that inherited
             * endpoint: the kernel sender PID would not match its peer.
             * Detach the inherited copy and establish a fresh direct-
             * parent connection before executing a guest instruction. */
            nt_broker_client_detach();
            if (!nt_broker_client_attach(supervisor_socket[1]))
                _Exit(EXIT_FAILURE);
        }
        finish_worker((uint32_t)entry());
    }
    close(channel[1]);
    if (supervisor_socket[1] >= 0)
        close(supervisor_socket[1]);
    if (child < 0) {
        close(channel[0]);
        if (supervisor_socket[0] >= 0) close(supervisor_socket[0]);
        memset(secret, 0, sizeof(secret));
        if (boundary != NULL) (void)munmap(boundary, sizeof(*boundary));
        return false;
    }
    uint64_t generation = 0;
    int pidfd = -1;
    bool broker_ready = !supervisor_ipc_requested;
    if (supervisor_ipc_requested) {
#if defined(SYS_pidfd_open)
        pidfd = (int)syscall(SYS_pidfd_open, child, 0);
#endif
        if (pidfd >= 0 &&
            nt_broker_register_child(child, pidfd, getuid(), getgid(),
                                     secret, &generation)) {
            struct nt_thread_broker_registered_peer peer = {
                .child_pid = child, .uid = getuid(), .gid = getgid(),
                .child_pidfd = pidfd,
                .allowed_access = NT_BROKER_QUERY_LIMITED_INFORMATION |
                    (supervisor_thread_control_requested ?
                     NT_BROKER_SERVER_ENABLE_THREAD_CONTROL : 0u),
                .guest_session = boundary
            };
            (void)nt_guest_boundary_get_image_range(&peer.trusted_code_begin,
                                                      &peer.trusted_code_end);
            /* Direct-parent-only authority. Copies the bounded manifest
             * before the child can modify any part of its runtime state. */
            const bool trusted_manifest =
                nt_guest_boundary_get_startup_code_ranges(
                    peer.trusted_startup_dlls, NT_GUEST_ADDITIONAL_CODE_MAX,
                    &peer.trusted_startup_dll_count);
            memcpy(peer.secret, secret, sizeof(peer.secret));
            if (trusted_manifest &&
                nt_broker_server_start(supervisor_socket[0], &peer)) {
                boundary = NULL; /* detached server now owns the mapping */
                /* Detached server owns fd; send handshake from this
                 * parent before the child is permitted to run PE code. */
                broker_ready = nt_broker_server_handshake(supervisor_socket[0], secret);
                if (!broker_ready)
                    (void)shutdown(supervisor_socket[0], SHUT_RDWR);
            } else {
                close(supervisor_socket[0]);
            }
        } else {
            close(supervisor_socket[0]);
        }
        memset(secret, 0, sizeof(secret));
        if (boundary != NULL) {
            (void)munmap(boundary, sizeof(*boundary));
            boundary = NULL;
        }
        if (!broker_ready) {
            /* The failing topology has a live direct child, not a
             * guest-supplied PID. A child that cannot authenticate is
             * never allowed to execute arbitrary PE instructions. */
#if defined(SYS_pidfd_send_signal)
            if (pidfd >= 0)
                (void)syscall(SYS_pidfd_send_signal, pidfd, SIGKILL, NULL, 0);
            else
#endif
                (void)kill(child, SIGKILL);
        }
    }
    uint32_t code;
    ssize_t length;
    do {
        length = read(channel[0], &code, sizeof(code));
    } while (length < 0 && errno == EINTR);
    close(channel[0]);
    int status;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (generation)
        nt_broker_unregister_child(child, generation);
    if (pidfd >= 0)
        close(pidfd);
    if (!broker_ready ||
        waited != child || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 0 || length != sizeof(code))
        return false;
    *exit_code = code;
    return true;
}

int32_t NT_MS_ABI nt_TerminateProcess(uintptr_t process, uint32_t code)
{
    if (process == UINTPTR_MAX ||
        nt_runtime_check_self_process(process, 1u) == NT_STATUS_SUCCESS) {
        if (worker_status_fd >= 0)
            finish_worker(code);
        nt_SetLastError(NT_ERROR_ACCESS_DENIED);
        return 0;
    }
    const nt_status status = nt_runtime_terminate_child_process(process, code);
    if (status != NT_STATUS_SUCCESS)
        nt_SetLastError(nt_runtime_nt_error(status));
    return status == NT_STATUS_SUCCESS;
}

nt_status NT_MS_ABI nt_NtTerminateProcess(uintptr_t process, nt_status exit_code)
{
    if (process == UINTPTR_MAX ||
        nt_runtime_check_self_process(process, 1u) == NT_STATUS_SUCCESS) {
        if (worker_status_fd >= 0)
            finish_worker((uint32_t)exit_code);
        return NT_STATUS_ACCESS_DENIED;
    }
    return nt_runtime_terminate_child_process(process, (uint32_t)exit_code);
}

void NT_MS_ABI nt_ExitProcess(uint32_t code)
{
    (void)nt_TerminateProcess(UINTPTR_MAX, code);
}

void NT_MS_ABI nt_exit(int code)
{
    if (worker_status_fd >= 0) {
        nt_cexit();
        finish_worker((uint32_t)code);
    }
    errno = EPERM;
}

void NT_MS_ABI nt_quick_exit(int code)
{
    if (worker_status_fd >= 0) {
        nt_c_exit();
        finish_worker((uint32_t)code);
    }
    errno = EPERM;
}

void NT_MS_ABI nt_terminate(void)
{
    nt_quick_exit(3);
}

uint16_t **NT_MS_ABI nt_CommandLineToArgvW(const uint16_t *command, int32_t *count)
{
    if (command == NULL || count == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return NULL;
    }
    const bool empty = *command == 0;
    if (empty)
        command = guest.wide_path;
    if (command == NULL) {
        nt_SetLastError(NT_ERROR_MOD_NOT_FOUND);
        return NULL;
    }
    const size_t length = nt_runtime_wide_length(command, COMMAND_LINE_MAX);
    if (length == COMMAND_LINE_MAX) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return NULL;
    }
    const size_t pointers = length + 2;
    uint16_t **argv = (uint16_t **)nt_LocalAlloc(0, pointers * sizeof(*argv) +
                                                   (length + 2) * sizeof(**argv));
    if (argv == NULL)
        return NULL;
    uint16_t *out = (uint16_t *)(argv + pointers);
    const uint16_t *in = command;
    int32_t argc = 0;
    argv[argc++] = out;
    if (empty) {
        memcpy(out, command, (length + 1) * sizeof(*out));
    } else {
        const bool program_quoted = *in == '"';
        if (program_quoted)
            ++in;
        while (*in != 0 && (program_quoted ? *in != '"' : *in != ' ' && *in != '\t'))
            *out++ = *in++;
        if (program_quoted && *in == '"')
            ++in;
        *out++ = 0;
        while (*in != 0) {
            while (*in == ' ' || *in == '\t')
                ++in;
            if (*in == 0)
                break;
            argv[argc++] = out;
            bool quoted = false;
            while (*in != 0 && (quoted || (*in != ' ' && *in != '\t'))) {
                size_t slashes = 0;
                while (*in == '\\') {
                    ++slashes;
                    ++in;
                }
                if (*in == '"') {
                    for (size_t i = 0; i < slashes / 2; ++i)
                        *out++ = '\\';
                    ++in;
                    if (slashes % 2 != 0) {
                        *out++ = '"';
                    } else if (quoted && *in == '"') {
                        *out++ = *in++;
                    } else {
                        quoted = !quoted;
                    }
                } else {
                    for (size_t i = 0; i < slashes; ++i)
                        *out++ = '\\';
                    if (*in == 0 || (!quoted && (*in == ' ' || *in == '\t')))
                        break;
                    *out++ = *in++;
                }
            }
            *out++ = 0;
        }
    }
    argv[argc] = NULL;
    *count = argc;
    return argv;
}

static _Thread_local uint32_t com_initializations, com_mode;

bool nt_runtime_com_initialized(void)
{
    return com_initializations != 0;
}

int32_t NT_MS_ABI nt_CoInitializeEx(void *reserved, uint32_t mode)
{
    if (reserved != NULL || (mode & ~UINT32_C(0x0e)) != 0)
        return (int32_t)UINT32_C(0x80070057);
    const uint32_t apartment = mode & 2;
    if (com_initializations != 0 && com_mode != apartment)
        return (int32_t)UINT32_C(0x80010106);
    if (com_initializations == UINT32_MAX)
        return (int32_t)UINT32_C(0x80004005);
    com_mode = apartment;
    return com_initializations++ == 0 ? 0 : 1;
}

void NT_MS_ABI nt_CoUninitialize(void)
{
    if (com_initializations != 0)
        --com_initializations;
}

int32_t NT_MS_ABI nt_CoInitialize(void *reserved)
{
    return nt_CoInitializeEx(reserved,2); /* COINIT_APARTMENTTHREADED */
}

void *NT_MS_ABI nt_CoTaskMemAlloc(size_t bytes)
{
    return malloc(bytes?bytes:1);
}

void *NT_MS_ABI nt_CoTaskMemRealloc(void *ptr,size_t bytes)
{
    if(!ptr) return nt_CoTaskMemAlloc(bytes);
    if(!bytes) {free(ptr);return NULL;}
    return realloc(ptr,bytes);
}

struct nt_com_guid { uint32_t first; uint16_t second,third; uint8_t tail[8]; };
_Static_assert(sizeof(struct nt_com_guid)==16,"COM GUID layout");

static int guid_hex(uint16_t c)
{
    if(c>='0' && c<='9') return c-'0';
    if(c>='A' && c<='F') return c-'A'+10;
    if(c>='a' && c<='f') return c-'a'+10;
    return -1;
}

static bool guid_parse_group(const uint16_t **cursor,unsigned count,uint32_t *value)
{
    *value=0;
    for(unsigned i=0;i<count;++i) {
        int n=guid_hex(**cursor);
        if(n<0) return false;
        *value=(*value<<4)|(uint32_t)n;
        ++*cursor;
    }
    return true;
}

/* Canonical braced GUID only. ProgID resolution requires registry class
 * activation support, not a Linux library search. No guessed CLSID. */
int32_t NT_MS_ABI nt_CLSIDFromString(const uint16_t *text,void *output)
{
    if(!output) return (int32_t)UINT32_C(0x80070057);
    struct nt_com_guid guid={0};
    if(!text) {memcpy(output,&guid,sizeof(guid));return 0;}
    const uint16_t *p=text;
    uint32_t value;
    if(*p++!='{' || !guid_parse_group(&p,8,&guid.first) || *p++!='-' ||
       !guid_parse_group(&p,4,&value)) return (int32_t)UINT32_C(0x800401f3);
    guid.second=(uint16_t)value;
    if(*p++!='-' || !guid_parse_group(&p,4,&value) || *p++!='-')
        return (int32_t)UINT32_C(0x800401f3);
    guid.third=(uint16_t)value;
    for(unsigned i=0;i<8;++i) {
        if(i==2 && *p++!='-') return (int32_t)UINT32_C(0x800401f3);
        if(!guid_parse_group(&p,2,&value)) return (int32_t)UINT32_C(0x800401f3);
        guid.tail[i]=(uint8_t)value;
    }
    if(*p++!='}' || *p) return (int32_t)UINT32_C(0x800401f3);
    memcpy(output,&guid,sizeof(guid));
    return 0;
}

int32_t NT_MS_ABI nt_IIDFromString(const uint16_t *text,void *output)
{
    return nt_CLSIDFromString(text,output);
}

int32_t NT_MS_ABI nt_StringFromGUID2(const void *input,uint16_t *output,int32_t capacity)
{
    if(!input || !output || capacity<39) return 0;
    struct nt_com_guid guid;
    memcpy(&guid,input,sizeof(guid));
    char text[39];
    int n=snprintf(text,sizeof(text),"{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
        (unsigned)guid.first,(unsigned)guid.second,(unsigned)guid.third,
        (unsigned)guid.tail[0],(unsigned)guid.tail[1],(unsigned)guid.tail[2],
        (unsigned)guid.tail[3],(unsigned)guid.tail[4],(unsigned)guid.tail[5],
        (unsigned)guid.tail[6],(unsigned)guid.tail[7]);
    if(n!=38) return 0;
    for(int i=0;i<=n;++i) output[i]=(uint16_t)(unsigned char)text[i];
    return 39;
}

int32_t NT_MS_ABI nt_CoCreateGuid(void *output)
{
    if(!output) return (int32_t)UINT32_C(0x80070057);
    struct nt_com_guid guid;
    size_t done=0;
    while(done<sizeof(guid)) {
        ssize_t got=getrandom((unsigned char*)&guid+done,sizeof(guid)-done,0);
        if(got<0 && errno==EINTR) continue;
        if(got<=0) return (int32_t)UINT32_C(0x80004005);
        done+=(size_t)got;
    }
    guid.third=(uint16_t)((guid.third&0x0fff)|0x4000);
    guid.tail[0]=(uint8_t)((guid.tail[0]&0x3f)|0x80);
    memcpy(output,&guid,sizeof(guid));
    return 0;
}


static pthread_mutex_t protection_lock = PTHREAD_MUTEX_INITIALIZER;

static uint32_t region_protection(uintptr_t address, uintptr_t end)
{
    FILE *maps = fopen("/proc/self/maps", "r");
    if (maps == NULL)
        return 0;
    uint32_t protection = 0;
    uintptr_t cursor = address;
    char line[4096];
    while (cursor < end && fgets(line, sizeof(line), maps) != NULL) {
        unsigned long start, limit;
        char mode[5];
        if (sscanf(line, "%lx-%lx %4s", &start, &limit, mode) != 3 || limit <= cursor)
            continue;
        if (start > cursor)
            break;
        if (protection == 0)
            protection = mode[2] == 'x' ? (mode[0] == 'r' ? 0x20 : 0x10) :
                         mode[1] == 'w' ? 4 : mode[0] == 'r' ? 2 : 1;
        cursor = limit;
    }
    fclose(maps);
    return cursor >= end ? protection : 0;
}

int32_t NT_MS_ABI nt_VirtualProtect(void *address, size_t size, uint32_t protection, uint32_t *previous)
{
    /* Heap and other reserved pages are governed by the virtual-memory
     * manager. Preserve the existing PE image path for mapped sections. */
    if (previous != NULL) {
        const int managed = nt_virtual_protect_managed(address, size, protection, previous);
        if (managed >= 0)
            return managed;
    }
    const uintptr_t start = (uintptr_t)address;
    if (size == 0 || previous == NULL || size - 1 > UINTPTR_MAX - start ||
        nt_runtime_guest_image_at(start) == 0 || nt_runtime_guest_image_at(start + size - 1) == 0) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    int native;
    switch (protection) {
    case 1: native = PROT_NONE; break;
    case 2: native = PROT_READ; break;
    case 4: native = PROT_READ | PROT_WRITE; break;
    case 0x10: native = PROT_EXEC; break;
    case 0x20: native = PROT_EXEC | PROT_READ; break;
    default:
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    const long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) {
        nt_SetLastError(NT_ERROR_GEN_FAILURE);
        return 0;
    }
    const uintptr_t aligned = start - start % (uintptr_t)page;
    const uintptr_t last = start + size - 1;
    if (nt_runtime_guest_image_at(aligned) == 0 ||
        last - last % (uintptr_t)page > UINTPTR_MAX - (uintptr_t)page) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const uintptr_t end = last - last % (uintptr_t)page + (uintptr_t)page;
    if (nt_runtime_guest_image_at(end - 1) == 0) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    pthread_mutex_lock(&protection_lock);
    const uint32_t old = region_protection(aligned, end);
    const bool ok = old != 0 && mprotect((void *)aligned, end - aligned, native) == 0;
    pthread_mutex_unlock(&protection_lock);
    if (ok)
        *previous = old;
    else
        nt_SetLastError(NT_ERROR_ACCESS_DENIED);
    return ok;
}

uint64_t NT_MS_ABI nt_VerSetConditionMask(uint64_t mask, uint32_t fields, uint8_t condition)
{
    if (condition > 7)
        return mask;
    for (unsigned int i = 0; i < 8; ++i) {
        if ((fields & (1u << i)) != 0)
            mask = (mask & ~(UINT64_C(7) << (3 * i))) | (uint64_t)condition << (3 * i);
    }
    return mask;
}

static bool compare_version(uint32_t current, uint32_t required, uint32_t condition)
{
    switch (condition) {
    case 1: return current == required;
    case 2: return current > required;
    case 3: return current >= required;
    case 4: return current < required;
    case 5: return current <= required;
    case 6: return (current & required) == required;
    case 7: return (current & required) != 0;
    default: return false;
    }
}

int32_t NT_MS_ABI nt_VerifyVersionInfoW(const struct nt_os_version_info *version,
                                       uint32_t fields, uint64_t mask)
{
    _Static_assert(sizeof(struct nt_os_version_info) == 284, "OSVERSIONINFOEXW layout");
    if (version == NULL || version->size != sizeof(*version) || fields == 0 || (fields & ~255u) != 0) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    /* Report the Win32 compatibility profile, independently of the host kernel version. */
    const uint32_t current[] = {0, 10, 19045, 2, 0, 0, 0x100, 1};
    const uint32_t required[] = {version->minor, version->major, version->build, version->platform,
                                 version->sp_minor, version->sp_major, version->suite, version->product};
    const unsigned int order[] = {1, 0, 5, 4, 2, 3, 6, 7};
    bool version_decided = false;
    for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
        const unsigned int bit = order[i];
        if ((fields & (1u << bit)) == 0)
            continue;
        const uint32_t condition = (uint32_t)(mask >> (3 * bit)) & 7;
        if ((bit == 6 && condition < 6) || (bit != 6 && (condition == 0 || condition > 5))) {
            nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
            return 0;
        }
        if (i < 4) {
            if (version_decided || (current[bit] == required[bit] && condition != 1))
                continue;
            version_decided = current[bit] != required[bit];
        }
        if (!compare_version(current[bit], required[bit], condition)) {
            nt_SetLastError(1150); /* ERROR_OLD_WIN_VERSION */
            return 0;
        }
    }
    /* Strict comparisons also fail when all requested hierarchy fields are equal. */
    if (!version_decided) {
        for (size_t i = 0; i < 4; ++i) {
            const unsigned int bit = order[i], condition = (unsigned int)(mask >> (3 * bit)) & 7;
            if ((fields & (1u << bit)) != 0 && (condition == 2 || condition == 4)) {
                nt_SetLastError(1150);
                return 0;
            }
        }
    }
    return 1;
}
