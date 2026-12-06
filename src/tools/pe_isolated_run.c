/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "image.h"
#include "dll_graph.h"
#include "ntnative/guest_thread.h"
#include "ntnative/runtime.h"
#include "compat.h"
#include "desktop.h"
#include "desktop_resources.h"
#include "guest_profile.h"
#include "winbase.h"
#include "winfile.h"
#include "sync.h"
#include "user_folders.h"
#include "dxcompiler_path.h"
#include "child_process.h"
#include "thread_broker_ipc.h"
#include "nt_host_ioprio.h"
#include "nt_host_session.h"
#include "host_profile_policy.h"
#include "provider_lock.h"
#include "ntnative/guest_boundary_runtime.h"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/magic.h>
#include <stdint.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/prctl.h>
#include <sys/vfs.h>
#include <unistd.h>

extern char **environ;

#define NT_USER_SDL_RELATIVE "../lib/nt-native-linux/sdl25/libSDL2-2.0.so.0"
#define NT_USER_WORKER "/ntnative/bin/runner"
#define NT_RPM_SDL_DIR "/usr/lib64/ntnative/sdl25"
#define NT_RPM_SDL NT_RPM_SDL_DIR "/libSDL2-2.0.so.0"
#define NT_USER_SDL_DIR "/ntnative/lib/nt-native-linux/sdl25"
#define NT_USER_SDL_SANDBOX NT_USER_SDL_DIR "/libSDL2-2.0.so.0"
#define NT_BUILD_SDL_RELATIVE "nt-sdl25/libSDL2-2.0.so.0"
static const char *worker_executable = "/runner";

static bool loaded_sdl_path(char *path)
{
    Dl_info info;
    void *symbol = dlsym(RTLD_DEFAULT, "SDL_GetVersion");
    return symbol && dladdr(symbol, &info) && info.dli_fname &&
           realpath(info.dli_fname, path) != NULL;
}

static struct pe_image active;
static struct pe_dll_graph *active_dll_graph;
static const char *active_dos_path, *active_command, *active_directory;
/* The sealed guest environment is loaded before any child PE instructions
 * execute. It is never installed as the Linux process's environ. */
static char **active_child_environment;
static int active_child_manifest = -1;
static uintptr_t active_child_standard_handles[3];
static const char *requested_drives[26];
enum { EXTRA_UNC_LIMIT = NT_GUEST_UNC_LIMIT };
static struct { char server[64], share[64]; const char *directory; } requested_unc[EXTRA_UNC_LIMIT];
static size_t requested_unc_count;

static bool valid_share_label(const char *value)
{
    if (!value || !*value || strlen(value) >= 64)
        return false;
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p)
        if (!( (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
               (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.'))
            return false;
    return true;
}

static bool open_secondary_grants(void)
{
    for (char letter = 'A'; letter <= 'Z'; ++letter) {
        if (letter == 'C')
            continue;
        char directory[48];
        snprintf(directory, sizeof(directory), "/guest-drives/%c", letter);
        if (access(directory, F_OK) == 0 &&
            !nt_runtime_set_drive_root(letter, directory))
            return false;
    }
    DIR *servers = opendir("/guest-unc");
    if (!servers)
        return errno == ENOENT;
    struct dirent *server;
    bool success = true;
    while (success && (server = readdir(servers)) != NULL) {
        if (server->d_name[0] == '.' || !valid_share_label(server->d_name))
            continue;
        char server_directory[192];
        snprintf(server_directory, sizeof(server_directory), "/guest-unc/%.63s", server->d_name);
        DIR *shares = opendir(server_directory);
        if (!shares) {
            success = false;
            break;
        }
        struct dirent *share;
        while (success && (share = readdir(shares)) != NULL) {
            if (share->d_name[0] == '.' || !valid_share_label(share->d_name))
                continue;
            char path[320];
            snprintf(path, sizeof(path), "%s/%.63s", server_directory, share->d_name);
            success = nt_runtime_set_unc_root(server->d_name, share->d_name, path);
        }
        closedir(shares);
    }
    closedir(servers);
    return success;
}

static uintptr_t resolve(const char *module, const char *name, uint16_t ordinal, void *context)
{
    const uintptr_t address = pe_dll_graph_resolve(module, name, ordinal, context);
    if (address == 0) {
        if (name != NULL)
            fprintf(stderr, "Unsupported guest import %s!%s\n", module, name);
        else
            fprintf(stderr, "Unsupported guest import %s!#%u\n", module, ordinal);
    }
    return address;
}

static int NT_MS_ABI guest_entry(void)
{
    nt_runtime_set_guest_environment((const char *const *)(active_child_environment ?
                                                              active_child_environment : environ));
    if (!nt_runtime_set_file_root("/game"))
        return 118;
    /* A PE must never run against an unresolved/crashed C: namespace.
     * This uses the file broker's own root and lock, not ptrace or thread
     * supervision; recovery refuses ambiguous inode identities. */
    if (!nt_runtime_recover_dos83()) {
        perror("DOS 8.3 journal recovery refused");
        return 118;
    }
    if (!open_secondary_grants()) {
        perror("Cannot initialize secondary DOS/UNC roots");
        return 118;
    }
    /* Known Linux folders are independent grants, just like D: and UNC.
     * Map ALL of them before the WAL preflight. Restoring inherited NT
     * handles or running guest code before this check could expose an
     * unrecovered namespace under a redirected Documents/Desktop root. */
    for (size_t i = 0; i < NT_USER_FOLDER_COUNT; ++i) {
        char directory[sizeof(NT_GUEST_FOLDER_MOUNTS) + 32];
        snprintf(directory, sizeof(directory), "%s/%s", NT_GUEST_FOLDER_MOUNTS, nt_user_folders[i].name);
        if (!nt_runtime_set_user_folder_root(i, directory) && errno != ENOENT) {
            perror("Cannot open shared folder in sandbox");
            return 118;
        }
    }
    if (!nt_runtime_recover_all_dos83_grants()) {
        perror("DOS 8.3 WAL recovery refused on a guest drive, UNC or folder");
        return 118;
    }
    if (active_child_manifest >= 0) {
        const bool restored =
            nt_runtime_inherited_standard_handles(active_child_manifest,
                                                  active_child_standard_handles) &&
            nt_runtime_restore_inherited_files(active_child_manifest);
        close(active_child_manifest);
        active_child_manifest = -1;
        if (!restored) {
            fputs("Refusing invalid inherited HANDLE manifest\n", stderr);
            return 118;
        }
    }
    if (active_directory) {
        uint16_t *wide = nt_runtime_utf8_to_wide(active_directory);
        bool changed = wide && nt_SetCurrentDirectoryW(wide);
        free(wide);
        if (!changed)
            return 119;
    }
    if (!nt_runtime_set_guest_image((uintptr_t)active.base, active_dos_path, active_command))
        return 120;
    nt_runtime_set_guest_image_extent(active.size);
    nt_runtime_set_guest_image_entrypoint(active.entry_rva);
    const struct nt_guest_tls initial = {active.base + active.tls.data_rva, active.tls.bytes, active.tls.zero_fill};
    nt_runtime_set_guest_tls(&initial, active.base + active.tls.callbacks_rva, active.tls.callback_count);
    if (!nt_runtime_set_standard_streams(STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO))
        return 121;
    const uint32_t selectors[3] = {(uint32_t)-10, (uint32_t)-11, (uint32_t)-12};
    for (size_t i = 0; i < 3; ++i) {
        if (active_child_standard_handles[i] != 0 &&
            !nt_SetStdHandle(selectors[i], active_child_standard_handles[i]))
            return 121;
    }
    if (!nt_runtime_open_desktop())
        return 122;
    if (active.resource_size &&
        !nt_runtime_set_icon_resources((uintptr_t)active.base, active.resource_rva,
                                       active.base + active.resource_rva, active.resource_size)) {
        nt_runtime_close_desktop();
        return 123;
    }
    if (active.exception_size) {
        if (active.exception_size % sizeof(struct nt_runtime_function) ||
            !nt_runtime_set_runtime_functions((uintptr_t)active.base, active.size,
                (const struct nt_runtime_function *)(const void *)(active.base + active.exception_rva),
                active.exception_size / sizeof(struct nt_runtime_function)) ||
            !nt_runtime_enable_software_seh(active.code_rva, active.code_rva + active.code_size,
                                            pe_image_readable, &active)) {
            fputs("Cannot configure guest AMD64 unwind metadata\n", stderr);
            nt_runtime_close_desktop();
            return 124;
        }
    }
    struct nt_guest_thread guest_thread = {0};
    if (!nt_runtime_enter_guest_thread(&guest_thread, (uintptr_t)active.base, &initial)) {
        nt_runtime_close_desktop();
        return 125;
    }
    if (!pe_dll_graph_attach_all(active_dll_graph)) {
        fputs("Cannot initialize imported DLLs\n", stderr);
        (void)nt_guest_thread_leave(&guest_thread);
        nt_runtime_close_desktop();
        return 128;
    }
    nt_runtime_notify_tls(1); /* DLL_PROCESS_ATTACH */
    const void *address = active.base + active.entry_rva;
    int (NT_MS_ABI *entry)(void);
    memcpy(&entry, &address, sizeof(entry));
    nt_guest_boundary_guest_enter();
    const int status = entry();
    nt_guest_boundary_guest_leave();
    nt_runtime_notify_tls(0); /* DLL_PROCESS_DETACH */
    pe_dll_graph_detach_all(active_dll_graph);
    nt_runtime_run_fls_cleanup();
    if (!nt_guest_thread_leave(&guest_thread)) {
        nt_runtime_close_desktop();
        return 127;
    }
    nt_runtime_close_desktop();
    return status;
}

static bool worker_ready(bool child, bool suspended)
{
    struct statfs root;
    if ((child ? getpid() == 1 || getppid() <= 1 : getpid() != 1) ||
        prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1 ||
        statfs("/", &root) != 0 || root.f_type != TMPFS_MAGIC) {
        fputs("Refusing worker outside sandbox; use pe-isolated-run FILE.exe\n", stderr);
        return false;
    }
    /* The worker must actually resolve its selected provider before guest entry. */
    char sdl_loaded[PATH_MAX];
    const char *expected_provider = getenv("NT_HOST_SDL25_EXPECT");
    if (!loaded_sdl_path(sdl_loaded) ||
        (strcmp(worker_executable, NT_USER_WORKER) == 0 &&
         strcmp(sdl_loaded, NT_USER_SDL_SANDBOX) != 0) ||
        (expected_provider && (strcmp(expected_provider, "rpm") != 0 ||
                               strcmp(sdl_loaded, NT_RPM_SDL) != 0))) {
        fputs("NTSDL25 worker provider missing or unexpected\n", stderr);
        return false;
    }
    fprintf(stderr, "NTSDL25 worker-provider=%s\n", sdl_loaded);
    /* Windows reports a failed pipe write instead of terminating on SIGPIPE. */
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR)
        return false;
    /* Drop setup descriptors before loading guest code. A host directory fd
     * would otherwise retain access beyond the sandbox's filesystem root.
     */
    /* The child must retain only authenticated protocol descriptors and
     * the bounded sequence of file HANDLE FDs explicitly listed by its
     * sealed manifest. Everything else is closed before loading guest PE. */
    size_t inherited_files = 0;
    if (child && !nt_runtime_inherited_file_count(7, &inherited_files))
        return false;
    if (child) {
        for (size_t i = 0; i < inherited_files; ++i) {
            struct stat inherited;
            if (fstat(NT_CHILD_FILE_FD_BASE + (int)i, &inherited) != 0 ||
                fstat(NT_CHILD_LEASE_FD_BASE + (int)i, &inherited) != 0)
                return false;
        }
    }
    if ((child ? (close_range(9u, NT_CHILD_FILE_FD_BASE - 1u, 0) != 0 ||
                  ((unsigned int)inherited_files < NT_CHILD_FILE_LIMIT &&
                   close_range(NT_CHILD_FILE_FD_BASE + (unsigned int)inherited_files,
                               NT_CHILD_LEASE_FD_BASE - 1u, 0) != 0) ||
                  close_range(NT_CHILD_LEASE_FD_BASE + (unsigned int)inherited_files,
                              UINT_MAX, 0) != 0) :
                 close_range(3u, UINT_MAX, 0) != 0)) {
        perror("Cannot close sandbox setup descriptors");
        return false;
    }
    if (child) {
        struct stat pipe;
        if (fstat(4, &pipe) != 0 || !S_ISFIFO(pipe.st_mode) ||
            (suspended && (fstat(5, &pipe) != 0 || !S_ISFIFO(pipe.st_mode))) ||
            fstat(6, &pipe) != 0 || !S_ISREG(pipe.st_mode) ||
            fstat(8, &pipe) != 0 || !S_ISSOCK(pipe.st_mode))
            return false;
    }
    return true;
}

static int execute_pe(int fd, const char *dos_path, const char *command,
                      const char *directory, int status_fd)
{
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_size <= 0 || st.st_size > PE_IMAGE_MAX_BYTES) {
        fputs("Invalid or oversized PE input\n", stderr);
        close(fd);
        return 2;
    }
    const size_t size = (size_t)st.st_size;
    unsigned char *bytes = malloc(size);
    if (bytes == NULL) {
        close(fd);
        return 2;
    }
    size_t count = 0;
    while (count < size) {
        ssize_t n = read(fd, bytes + count, size - count);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        count += (size_t)n;
    }
    close(fd);
    if (count != size) {
        fputs("Could not read PE image\n", stderr);
        free(bytes);
        return 2;
    }
    /* This call is made only after worker_ready confirmed the Linux
     * sandbox; DLLs cannot be read outside the provisioned /game root. */
    /* Gate *all* built-in PE import function pointers before resolving
     * the IAT, not individual hard-coded WIN32 functions. */
    nt_guest_boundary_enable_import_gate();
    active_dll_graph = pe_dll_graph_create("/game");
    if (active_dll_graph == NULL) {
        free(bytes);
        return 126;
    }
    pe_dll_graph_install(active_dll_graph);
    char error[160];
    const bool loaded = pe_image_load(bytes, size, resolve, active_dll_graph,
                                      &active, error, sizeof(error));
    free(bytes);
    if (!loaded) {
        fprintf(stderr, "PE loader: %s\n", error);
        pe_dll_graph_uninstall();
        pe_dll_graph_destroy(active_dll_graph);
        active_dll_graph = NULL;
        return 3;
    }
    /* Parent-owned executable code range is inherited across fork and
     * must match the kernel's RIP during a guarded suspension. */
    if (!active.code_size ||
        !nt_guest_boundary_set_image_range(
            (uintptr_t)active.base + active.code_rva,
            (uintptr_t)active.base + active.code_rva + active.code_size)) {
        pe_image_unload(&active);
        pe_dll_graph_uninstall();
        pe_dll_graph_destroy(active_dll_graph);
        active_dll_graph = NULL;
        return 3;
    }
    /* The pre-fork parent records the startup DLL .text scopes separately
     * from the executable. This list is immutable once the guest begins.
     * Dynamic LoadLibrary and all JIT code remain outside the safe scope. */
    struct nt_guest_code_range startup_ranges[NT_GUEST_ADDITIONAL_CODE_MAX];
    size_t startup_count = 0;
    if (!pe_dll_graph_snapshot_pinned_code(active_dll_graph,
            startup_ranges, NT_GUEST_ADDITIONAL_CODE_MAX, &startup_count) ||
        !nt_guest_boundary_set_startup_code_ranges(startup_ranges,
                                                   startup_count)) {
        pe_image_unload(&active);
        pe_dll_graph_uninstall();
        pe_dll_graph_destroy(active_dll_graph);
        active_dll_graph = NULL;
        return 3;
    }
    active_dos_path = dos_path;
    active_command = command;
    active_directory = directory;
    /* Actual PE entry executes in a forked child: establish the parent's
     * authenticated supervisor endpoint first, including nested PE runs.
     * The private broker is not exposed as a Windows import. */
    nt_runtime_enable_supervisor_ipc();
    uint32_t code = 0;
    const bool ran = nt_runtime_run_fixture(guest_entry, &code);
    pe_image_unload(&active);
    pe_dll_graph_uninstall();
    pe_dll_graph_destroy(active_dll_graph);
    active_dll_graph = NULL;
    if (!ran) {
        fputs("Guest terminated abnormally or worker failed\n", stderr);
        return 5;
    }
    fprintf(stderr, "Guest exited with code %u\n", code);
    if (status_fd >= 0) {
        ssize_t written;
        do {
            written = write(status_fd, &code, sizeof(code));
        } while (written < 0 && errno == EINTR);
        close(status_fd);
        if (written != sizeof(code)) {
            fputs("Could not report guest exit code to the parent\n", stderr);
            return 6;
        }
    }
    return code <= 255 ? (int)code : 1;
}

static int launch_child(int fd, const char *dos_path, const char *command,
                        const char *directory, bool suspended, int environment_fd,
                        const struct nt_child_file_transfer *files, pid_t *pid,
                        int *status_fd, int *start_fd,
                        int *broker_fd, uint8_t broker_secret[16])
{
    /* No paths, host credentials or open host directory FDs reach guest code:
     * only the private authenticated socket and the existing sealed FDs. */
    int broker[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, broker) != 0)
        return errno;
    if (!nt_thread_broker_generate_secret(broker_secret)) {
        close(broker[0]);
        close(broker[1]);
        return EIO;
    }
    const int on = 1;
    if (setsockopt(broker[0], SOL_SOCKET, SO_PASSCRED, &on, sizeof(on)) != 0) {
        const int result = errno;
        close(broker[0]);
        close(broker[1]);
        memset(broker_secret, 0, 16);
        return result;
    }
    int pipe_fds[2];
    if (pipe2(pipe_fds, O_CLOEXEC | O_NONBLOCK) != 0) {
        const int result = errno;
        close(broker[0]);
        close(broker[1]);
        memset(broker_secret, 0, 16);
        return result;
    }
    int gate[2] = {-1, -1};
    if (suspended && pipe2(gate, O_CLOEXEC) != 0) {
        const int error = errno;
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        close(broker[0]);
        close(broker[1]);
        memset(broker_secret, 0, 16);
        return error;
    }
    int image = fcntl(fd, F_DUPFD_CLOEXEC, 7);
    int error = image < 0 ? errno : 0;
    int status = error ? -1 : fcntl(pipe_fds[1], F_DUPFD_CLOEXEC, 7);
    if (!error && status < 0)
        error = errno;
    int start_reader = error || !suspended ? -1 : fcntl(gate[0], F_DUPFD_CLOEXEC, 7);
    if (!error && suspended && start_reader < 0)
        error = errno;
    int environment_reader = error ? -1 : fcntl(environment_fd, F_DUPFD_CLOEXEC, 7);
    if (!error && environment_reader < 0)
        error = errno;
    int manifest_reader = error ? -1 : fcntl(files->manifest_fd, F_DUPFD_CLOEXEC, 128);
    if (!error && manifest_reader < 0)
        error = errno;
    int broker_reader = error ? -1 : fcntl(broker[1], F_DUPFD_CLOEXEC, 128);
    if (!error && broker_reader < 0)
        error = errno;
    if (!error) {
        posix_spawn_file_actions_t actions;
        error = posix_spawn_file_actions_init(&actions);
        if (!error) {
            error = posix_spawn_file_actions_adddup2(&actions, image, 3);
            if (!error)
                error = posix_spawn_file_actions_adddup2(&actions, status, 4);
            if (!error && suspended)
                error = posix_spawn_file_actions_adddup2(&actions, start_reader, 5);
            if (!error)
                error = posix_spawn_file_actions_adddup2(&actions, environment_reader, 6);
            if (!error)
                error = posix_spawn_file_actions_adddup2(&actions, manifest_reader, 7);
            if (!error)
                error = posix_spawn_file_actions_adddup2(&actions, broker_reader, 8);
            for (size_t i = 0; !error && i < files->count; ++i) {
                error = posix_spawn_file_actions_adddup2(&actions, files->source_fds[i],
                                                         NT_CHILD_FILE_FD_BASE + (int)i);
                if (!error)
                    error = posix_spawn_file_actions_adddup2(&actions, files->lease_fds[i],
                                                             NT_CHILD_LEASE_FD_BASE + (int)i);
            }
            if (!error) {
                char *const args[] = {(char *)worker_executable, suspended ? "--child-suspended" : "--child",
                                      (char *)dos_path, (char *)command, (char *)directory, NULL};
                error = posix_spawn(pid, worker_executable, &actions, NULL, args, environ);
            }
            posix_spawn_file_actions_destroy(&actions);
        }
    }
    if (image >= 0)
        close(image);
    if (status >= 0)
        close(status);
    if (start_reader >= 0)
        close(start_reader);
    if (environment_reader >= 0)
        close(environment_reader);
    if (manifest_reader >= 0)
        close(manifest_reader);
    if (broker_reader >= 0)
        close(broker_reader);
    close(broker[1]);
    if (gate[0] >= 0)
        close(gate[0]);
    close(pipe_fds[1]);
    if (error) {
        close(pipe_fds[0]);
        close(broker[0]);
        memset(broker_secret, 0, 16);
        if (gate[1] >= 0)
            close(gate[1]);
    } else {
        *status_fd = pipe_fds[0];
        *start_fd = gate[1];
        *broker_fd = broker[0];
    }
    return error;
}

static int run_worker(const char *name, const char *command)
{
    if (!worker_ready(false, false))
        return 125;
    if (strncmp(name, "/game/", 6) != 0 || strchr(name + 6, '/') != NULL ||
        strchr(name + 6, '\\') != NULL || strstr(name + 6, "..") != NULL)
        return 126;
    char dos_path[PATH_MAX];
    if (snprintf(dos_path, sizeof(dos_path), "C:\\%s", name + 6) >= (int)sizeof(dos_path))
        return 4;
    int fd = open(name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        perror("PE open");
        return 2;
    }
    nt_runtime_set_child_launcher(launch_child);
    return execute_pe(fd, dos_path, command, NULL, -1);
}

static bool add_arg(char **args, size_t *count, size_t max, char *item)
{
    if (*count + 1 >= max)
        return false;
    args[(*count)++] = item;
    return true;
}

static int inherit_mount_descriptor(int fd)
{
    if (fd < 0)
        return -1;
    /* Keep host directory handles out of the worker's standard streams. */
    const int inherited = fcntl(fd, F_DUPFD, STDERR_FILENO + 1);
    const int error = errno;
    close(fd);
    errno = error;
    return inherited;
}

static bool append_guest_argument(char **end, const char *limit, const char *value)
{
    char *out = *end;
    if (limit - out < 3)
        return false;
    *out++ = ' ';
    *out++ = '"';
    for (;;) {
        size_t slashes = strspn(value, "\\");
        value += slashes;
        if (*value == '\0' || *value == '"')
            slashes = 2 * slashes + (*value == '"');
        if (slashes >= (size_t)(limit - out))
            return false;
        memset(out, '\\', slashes);
        out += slashes;
        if (*value == '\0')
            break;
        *out++ = *value++;
    }
    *out++ = '"';
    *out = '\0';
    *end = out;
    return true;
}

static int run_isolated(const char *path, const char *const folders[NT_USER_FOLDER_COUNT],
                        int argument_count, char **arguments)
{
    int host_io_level;
    if (nt_host_io_parse(getenv("NT_HOST_IO_PRIORITY"), &host_io_level) < 0) {
        fputs("NT_HOST_IO_PRIORITY must be an ASCII digit 0..7 (or unset)\n", stderr);
        return 2;
    }
    struct nt_host_session_options host_session;
    if (nt_host_session_parse(getenv("NT_HOST_PERFORMANCE"), getenv("NT_HOST_INHIBIT_IDLE"), &host_session) < 0) {
        fputs("NT_HOST_PERFORMANCE and NT_HOST_INHIBIT_IDLE must be 0 or 1 (or unset)\n", stderr);
        return 2;
    }
    const char *gpu_preference = getenv("NT_HOST_GPU_PREFERENCE");
    const char *present_mode = getenv("NT_HOST_PRESENT_MODE");
    const char *render_node=getenv("NT_HOST_GPU_RENDER_NODE");
    const char *gpu_sync=getenv("NT_HOST_GPU_SYNC");
    const char *experimental_swap=getenv("NT_VULKAN_EXPERIMENTAL_SWAPCHAIN");
    const char *dll_native_only = getenv("NT_HOST_DLL_NATIVE_ONLY");
    const char *dll_external_allow = getenv("NT_HOST_DLL_EXTERNAL_ALLOW");
    const char *provider_lock = getenv("NT_HOST_PROVIDER_LOCK");
    struct nt_provider_lock parsed_lock;
    if ((experimental_swap && strcmp(experimental_swap,"0") && strcmp(experimental_swap,"1")) ||
        (render_node && nt_host_render_minor(render_node)<0) || !nt_host_gpu_sync_valid(gpu_sync) ||
        (render_node && gpu_preference && !strcmp(gpu_preference,"cpu")) ||
        nt_host_present_mode(present_mode)==NT_PRESENT_INVALID || !nt_host_gpu_valid(gpu_preference) || !nt_host_dll_list_valid(dll_native_only) ||
        !nt_host_dll_list_valid(dll_external_allow) ||
        !nt_provider_lock_parse(&parsed_lock, provider_lock)) {
        fputs("Invalid NT host graphics or DLL policy\n", stderr);
        return 2;
    }
    char absolute[PATH_MAX], runner[PATH_MAX], socket_path[PATH_MAX];
    if (realpath(path, absolute) == NULL) {
        perror("Cannot resolve executable paths");
        return 2;
    }
    const ssize_t got = readlink("/proc/self/exe", runner, sizeof(runner) - 1);
    if (got < 0 || got >= (ssize_t)sizeof(runner)) {
        fputs("Invalid runner path\n", stderr);
        return 2;
    }
    runner[got] = '\0';
    char *slash = strrchr(absolute, '/');
    if (slash == NULL || slash[1] == '\0' || strpbrk(slash + 1, "\\\"") ||
        strstr(slash + 1, "..") != NULL) {
        fputs("Invalid executable name\n", stderr);
        return 2;
    }
    struct stat input;
    if (stat(absolute, &input) != 0 || !S_ISREG(input.st_mode)) {
        fputs("Expected a regular PE file\n", stderr);
        return 2;
    }
    char inside[PATH_MAX];
    if (snprintf(inside, sizeof(inside), "/game/%s", slash + 1) >= (int)sizeof(inside))
        return 2;
    char command[32767];
    int length = snprintf(command, sizeof(command), "\"C:\\%s\"", slash + 1);
    if (length < 0 || (size_t)length >= sizeof(command))
        return 2;
    char *end = command + length;
    for (int i = 0; i < argument_count; ++i) {
        if (!append_guest_argument(&end, command + sizeof(command) - 1, arguments[i])) {
            fputs("Guest command line is too long\n", stderr);
            return 2;
        }
    }

    /* PE service mode never opens or binds a physical C: directory.
     * The guest gets an isolated tmpfs for loader/runtime scratch and
     * opens persistence only through the authenticated socket broker. */
    const char *storage_socket = getenv("NT_FS4_PE_SERVICE_SOCKET");
    const char *storage_uid = getenv("NT_FS4_PE_SERVICE_UID");
    const bool service_pe = storage_socket && *storage_socket;
    if ((present_mode || render_node || gpu_sync || experimental_swap) && (service_pe || getenv("NT_FS_SUPERVISED") || getenv("NT_FS_SERVICE"))) {
        fputs("Presentation override requires ordinary unsupervised PE launch\n", stderr);
        return 2;
    }
    if (provider_lock && (service_pe || getenv("NT_FS_SUPERVISED") || getenv("NT_FS_SERVICE"))) {
        fputs("Provider lock requires ordinary unsupervised PE launch\n", stderr);
        return 2;
    }
    if (service_pe) {
        struct stat info;
        char *end_uid = NULL;
        unsigned long uid = storage_uid ? strtoul(storage_uid, &end_uid, 10) : 0;
        if (!storage_uid || !end_uid || *end_uid || uid == 0 ||
            uid > UINT32_MAX || uid == (unsigned long)geteuid() ||
            storage_socket[0] != '/' ||
            lstat(storage_socket, &info) != 0 || !S_ISSOCK(info.st_mode) ||
            !getenv("NT_FS_SERVICE") || strcmp(getenv("NT_FS_SERVICE"), "1") ||
            !getenv("NT_FS_SUPERVISED") || strcmp(getenv("NT_FS_SUPERVISED"), "1") ||
            getenv("NT_FS_LOWER") != NULL) {
            fputs("Refusing untrusted PE storage IPC configuration\n", stderr);
            return 2;
        }
        for (size_t i = 0; i < NT_USER_FOLDER_COUNT; ++i)
            if (folders[i] != NULL) {
                fputs("PE storage IPC forbids direct shared folder grants\n", stderr);
                return 2;
            }
        for (size_t i = 0; i < 26; ++i)
            if (requested_drives[i] != NULL) {
                fputs("PE storage IPC forbids direct DOS drive grants\n", stderr);
                return 2;
            }
        if (requested_unc_count) {
            fputs("PE storage IPC forbids direct UNC grants\n", stderr);
            return 2;
        }
    }
    const char *home = getenv("HOME");
    int raw_profile = service_pe ? -1 : nt_open_guest_profile(getenv("XDG_STATE_HOME"), home);
    if (!service_pe && raw_profile < 0) {
        perror("Cannot prepare guest profile");
        return 2;
    }
    /* Tighten, never broaden, an explicit FileSystem supervisor launch:
     * the PE's actual C: grant must be the exact inode supervised by FUSE.
     * This is NOT authentication solely from environment variables. */
    if (!service_pe && getenv("NT_FS_SUPERVISED") &&
        strcmp(getenv("NT_FS_SUPERVISED"), "1") == 0) {
        const char *lower = getenv("NT_FS_LOWER");
        struct stat expected, actual;
        const int lower_fd = lower && lower[0] == '/' ?
            open(lower, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) : -1;
        const bool consistent = lower_fd >= 0 &&
            fstat(lower_fd, &expected) == 0 &&
            fstat(raw_profile, &actual) == 0 &&
            expected.st_dev == actual.st_dev &&
            expected.st_ino == actual.st_ino;
        if (lower_fd >= 0)
            close(lower_fd);
        if (!consistent) {
            fputs("Refusing PE supervisor session: C: backing identity mismatch\n", stderr);
            close(raw_profile);
            return 2;
        }
    }
    const int profile = service_pe ? -1 : inherit_mount_descriptor(raw_profile);
    if (!service_pe && profile < 0) {
        perror("Cannot prepare guest profile descriptor");
        return 2;
    }
    char profile_source[64] = {0};
    if (!service_pe)
        snprintf(profile_source, sizeof(profile_source), "/proc/self/fd/%d", profile);
    /* Pin and validate exactly one explicitly requested render node. The
     * only additional sysfs information is its own read-only device tree.
     * SELinux, normal Unix device permissions and bwrap remain in force. */
    char render_path[64]={0},render_source[64]={0},sys_path[PATH_MAX]={0},sys_source[64]={0},
         sys_render[PATH_MAX]={0},sys_char[64]={0},sys_class[64]={0},sync_source[64]={0};
    if(render_node) {
        struct stat st,sys_st;
        char link[128];
        snprintf(render_path,sizeof(render_path),"/dev/dri/%s",render_node);
        int fd=open(render_path,O_RDWR|O_CLOEXEC|O_NOFOLLOW);
        if(fd<0 || fstat(fd,&st) || !S_ISCHR(st.st_mode) || st.st_uid!=0 ||
           major(st.st_rdev)!=226 || minor(st.st_rdev)!=(unsigned)nt_host_render_minor(render_node)) {
            if(fd>=0) close(fd);
            fputs("Requested DRM render node unavailable or not authorized\n",stderr);return 2;
        }
        snprintf(link,sizeof(link),"/sys/class/drm/%s/device",render_node);
        if(!realpath(link,sys_path) || strncmp(sys_path,"/sys/devices/",13) ||
           stat(sys_path,&sys_st) || !S_ISDIR(sys_st.st_mode) || sys_st.st_uid ||
           snprintf(sys_render,sizeof(sys_render),"%s/drm/%s",sys_path,render_node)>=(int)sizeof(sys_render)) {
            close(fd);fputs("Cannot validate selected DRM device sysfs\n",stderr);return 2;
        }
        int sysfd=open(sys_path,O_PATH|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
        if(sysfd<0 || fstat(sysfd,&sys_st) || !S_ISDIR(sys_st.st_mode) || sys_st.st_uid) {
            if(sysfd>=0) close(sysfd);
            close(fd);return 2;
        }
        struct statfs fs;
        if(fstatfs(sysfd,&fs) || fs.f_type!=SYSFS_MAGIC) {
            close(sysfd);close(fd);fputs("Selected render node is not backed by sysfs\n",stderr);return 2;
        }
        if(gpu_preference && strcmp(gpu_preference,"auto")) {
            int vendor_fd=openat(sysfd,"vendor",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
            char vendor[16];
            ssize_t bytes=vendor_fd>=0?read(vendor_fd,vendor,sizeof(vendor)):-1;
            if(vendor_fd>=0) close(vendor_fd);
            if(bytes<0 || !nt_host_render_vendor_matches(gpu_preference,vendor,(size_t)bytes)) {
                close(sysfd);close(fd);
                fputs("Selected DRM render node does not match the requested GPU vendor\n",stderr);return 2;
            }
        }
        int inherited=inherit_mount_descriptor(fd),sys_inherited=inherit_mount_descriptor(sysfd);
        if(inherited<0 || sys_inherited<0) return 2;
        snprintf(render_source,sizeof(render_source),"/proc/self/fd/%d",inherited);
        snprintf(sys_source,sizeof(sys_source),"/proc/self/fd/%d",sys_inherited);
        snprintf(sys_char,sizeof(sys_char),"/sys/dev/char/226:%u",minor(st.st_rdev));
        snprintf(sys_class,sizeof(sys_class),"/sys/class/drm/%s",render_node);
    }
    if(gpu_sync && !strcmp(gpu_sync,"ntsync")) {
        struct stat st;
        int fd=open("/dev/ntsync",O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
        if(fd<0 || fstat(fd,&st) || !S_ISCHR(st.st_mode) || st.st_uid!=0) {
            if(fd>=0) close(fd);
            fputs("Explicit NTSYNC device unavailable or not authorized\n",stderr);return 2;
        }
        int inherited=inherit_mount_descriptor(fd);
        if(inherited<0) return 2;
        snprintf(sync_source,sizeof(sync_source),"/proc/self/fd/%d",inherited);
    }
    char *args[256];
    size_t n = 0;
#define ADD(x) do { if (!add_arg(args, &n, 256, (char *)(x))) return 2; } while (0)
    ADD("bwrap");
    ADD("--die-with-parent"); ADD("--unshare-all"); ADD("--new-session"); ADD("--as-pid-1");
    ADD("--clearenv"); ADD("--setenv"); ADD("PATH"); ADD("/usr/bin:/bin");
    if (present_mode != NULL) { ADD("--setenv"); ADD("NT_HOST_PRESENT_MODE"); ADD(present_mode); }
    if(gpu_sync) {ADD("--setenv");ADD("NT_HOST_GPU_SYNC");ADD(gpu_sync);}
    if(experimental_swap) {ADD("--setenv");ADD("NT_VULKAN_EXPERIMENTAL_SWAPCHAIN");ADD(experimental_swap);}
    if (gpu_preference != NULL) { ADD("--setenv"); ADD("NT_HOST_GPU_PREFERENCE"); ADD(gpu_preference); }
    if (dll_native_only != NULL) { ADD("--setenv"); ADD("NT_HOST_DLL_NATIVE_ONLY"); ADD(dll_native_only); }
    if (dll_external_allow != NULL) { ADD("--setenv"); ADD("NT_HOST_DLL_EXTERNAL_ALLOW"); ADD(dll_external_allow); }
    if (provider_lock != NULL) { ADD("--setenv"); ADD("NT_HOST_PROVIDER_LOCK"); ADD(provider_lock); }
    ADD("--setenv"); ADD("HOME"); ADD("/game");
    ADD("--setenv"); ADD("USERPROFILE"); ADD(NT_GUEST_USER_PROFILE);
    ADD("--setenv"); ADD("APPDATA"); ADD(NT_GUEST_USER_PROFILE "\\AppData\\Roaming");
    ADD("--setenv"); ADD("LOCALAPPDATA"); ADD(NT_GUEST_USER_PROFILE "\\AppData\\Local");
    ADD("--setenv"); ADD("TEMP"); ADD("C:\\Temp");
    ADD("--setenv"); ADD("TMP"); ADD("C:\\Temp");
    ADD("--ro-bind"); ADD("/usr"); ADD("/usr");
    if (access("/lib", F_OK) == 0) { ADD("--ro-bind"); ADD("/lib"); ADD("/lib"); }
    if (access("/lib64", F_OK) == 0) { ADD("--ro-bind"); ADD("/lib64"); ADD("/lib64"); }
    ADD("--ro-bind-try"); ADD("/etc/fonts"); ADD("/etc/fonts");
    ADD("--proc"); ADD("/proc"); ADD("--dev"); ADD("/dev");
    if(render_node) {
        ADD("--dir");ADD("/dev/dri");
        ADD("--dev-bind");ADD(render_source);ADD(render_path);
        ADD("--ro-bind");ADD(sys_source);ADD(sys_path);
        ADD("--dir");ADD("/sys/dev/char");
        ADD("--dir");ADD("/sys/class/drm");
        ADD("--symlink");ADD(sys_render);ADD(sys_char);
        ADD("--symlink");ADD(sys_render);ADD(sys_class);
    }
    if(*sync_source) {ADD("--dev-bind");ADD(sync_source);ADD("/dev/ntsync");}
    ADD("--tmpfs"); ADD("/tmp");
    if (service_pe) {
        ADD("--tmpfs"); ADD("/game");
        ADD("--dir"); ADD("/run/ntnative-storage");
        ADD("--ro-bind"); ADD(storage_socket); ADD("/run/ntnative-storage/socket");
        ADD("--setenv"); ADD("NT_FS4_HANDLE_SOCKET"); ADD("/run/ntnative-storage/socket");
        ADD("--setenv"); ADD("NT_FS4_SERVICE_UID"); ADD(storage_uid);
    } else {
        ADD("--bind"); ADD(profile_source); ADD("/game");
    }
    ADD("--ro-bind"); ADD(absolute); ADD(inside);
    /* The per-user install has a fixed relative dependency; the offline
     * lab has an equally fixed build-local provider beside its runner.
     * Admit only the exact file already loaded by the parent, never a
     * caller-provided arbitrary search path. */
    const char *runner_slash = strrchr(runner, '/');
    char private_path[PATH_MAX], private_source[64], actual_sdl[PATH_MAX];
    if (!runner_slash || !loaded_sdl_path(actual_sdl) ||
        snprintf(private_path, sizeof(private_path), "%.*s/" NT_USER_SDL_RELATIVE,
                 (int)(runner_slash - runner), runner) >= (int)sizeof(private_path))
        return 2;
    int private_fd = open(private_path, O_PATH | O_NOFOLLOW | O_CLOEXEC);
    bool build_provider = false;
    if (private_fd < 0 && (errno == ENOENT || errno == ENOTDIR)) {
        if (snprintf(private_path, sizeof(private_path), "%.*s/" NT_BUILD_SDL_RELATIVE,
                     (int)(runner_slash - runner), runner) >= (int)sizeof(private_path))
            return 2;
        private_fd = open(private_path, O_PATH | O_NOFOLLOW | O_CLOEXEC);
        build_provider = private_fd >= 0;
    }
    const bool mounted_provider = private_fd >= 0;
    if (mounted_provider) {
        struct stat st, loaded_st;
        char expected_sdl[PATH_MAX];
        if (fstat(private_fd, &st) || !S_ISREG(st.st_mode) ||
            (st.st_uid != 0 && st.st_uid != geteuid()) || (st.st_mode & 022) ||
            !realpath(private_path, expected_sdl) ||
            strcmp(expected_sdl, actual_sdl) != 0 ||
            stat(actual_sdl, &loaded_st) ||
            st.st_dev != loaded_st.st_dev || st.st_ino != loaded_st.st_ino) {
            close(private_fd);
            fputs("NTSDL25 untrusted or mismatched private provider\n", stderr);
            return 2;
        }
        int inherited = inherit_mount_descriptor(private_fd);
        if (inherited < 0)
            return 2;
        snprintf(private_source, sizeof(private_source), "/proc/self/fd/%d", inherited);
        worker_executable = NT_USER_WORKER;
        ADD("--ro-bind"); ADD(private_source); ADD(NT_USER_SDL_SANDBOX);
        fprintf(stderr, "NTSDL25 host-provider=%s mode=%s\n", actual_sdl,
                build_provider ? "offline-build" : "user-install");
    } else if (errno != ENOENT && errno != ENOTDIR) {
        perror("NTSDL25 private provider");
        return 2;
    }
    ADD("--ro-bind"); ADD(runner); ADD(worker_executable);
    /* The guest receives only the private Unix socket, never the host
     * broker directory or an arbitrary NT_NATIVE_BROKER_SOCKET path.
     * When opted in, an unavailable socket aborts launch rather than
     * downgrading named objects to process-local state. */
    const char *broker_socket = getenv("NT_NATIVE_BROKER_SOCKET");
    if (broker_socket && *broker_socket) {
        struct stat broker_info;
        if (broker_socket[0] != '/' ||
            lstat(broker_socket, &broker_info) != 0 ||
            !S_ISSOCK(broker_info.st_mode) ||
            broker_info.st_uid != geteuid()) {
            fputs("Invalid or unavailable NT object broker socket\n", stderr);
            return 2;
        }
        ADD("--dir"); ADD("/run/ntnative-broker");
        ADD("--ro-bind"); ADD(broker_socket); ADD("/run/ntnative-broker/socket");
        ADD("--setenv"); ADD("NT_NATIVE_BROKER_SOCKET");
        ADD("/run/ntnative-broker/socket");
    }
    /* A source-built lab runner may have resolved the root-owned RPM
     * provider. Reuse that exact path under the existing /usr mount.
     * Do not pass the caller's arbitrary LD_LIBRARY_PATH into the guest. */
    const bool rpm_provider = strcmp(actual_sdl, NT_RPM_SDL) == 0;
    if (rpm_provider) {
        ADD("--setenv"); ADD("NT_HOST_SDL25_EXPECT"); ADD("rpm");
        fprintf(stderr, "NTSDL25 host-provider=%s\n", actual_sdl);
    }
    char dxc_directory[PATH_MAX];
    struct stat dxc_info;
    if (nt_dxc_install_path(runner, dxc_directory, sizeof(dxc_directory)) &&
        stat(dxc_directory, &dxc_info) == 0 && S_ISDIR(dxc_info.st_mode)) {
        ADD("--ro-bind"); ADD(dxc_directory); ADD(NT_DXC_SANDBOX_DIRECTORY);
        ADD("--setenv"); ADD("LD_LIBRARY_PATH");
        ADD(mounted_provider ? NT_USER_SDL_DIR ":" NT_DXC_SANDBOX_DIRECTORY :
            (rpm_provider ? NT_RPM_SDL_DIR ":" NT_DXC_SANDBOX_DIRECTORY : NT_DXC_SANDBOX_DIRECTORY));
    } else if (mounted_provider || rpm_provider) {
        ADD("--setenv"); ADD("LD_LIBRARY_PATH");
        ADD(mounted_provider ? NT_USER_SDL_DIR : NT_RPM_SDL_DIR);
    }
    ADD("--chdir"); ADD("/game");

    const char *video = getenv("SDL_VIDEODRIVER");
    if (video != NULL && strcmp(video, "offscreen") == 0) {
        ADD("--setenv"); ADD("SDL_VIDEODRIVER"); ADD("offscreen");
        ADD("--setenv"); ADD("SDL_FRAMEBUFFER_ACCELERATION"); ADD("0");
    } else {
        const char *runtime = getenv("XDG_RUNTIME_DIR");
        const char *wayland = getenv("WAYLAND_DISPLAY");
        if (runtime == NULL || wayland == NULL || strchr(wayland, '/') != NULL ||
            *wayland == '\0' || strlen(wayland) > 64) {
            fputs("Wayland session required (or SDL_VIDEODRIVER=offscreen for tests)\n", stderr);
            return 2;
        }
        struct stat socket_info;
        if (runtime[0] != '/' ||
            snprintf(socket_path, sizeof(socket_path), "%s/%s", runtime, wayland) >= (int)sizeof(socket_path) ||
            lstat(socket_path, &socket_info) != 0 || !S_ISSOCK(socket_info.st_mode)) {
            fputs("Wayland socket unavailable\n", stderr);
            return 2;
        }
        ADD("--dir"); ADD("/run/ntnative");
        ADD("--ro-bind"); ADD(socket_path); ADD("/run/ntnative/wayland");
        ADD("--setenv"); ADD("XDG_RUNTIME_DIR"); ADD("/run/ntnative");
        ADD("--setenv"); ADD("WAYLAND_DISPLAY"); ADD("wayland");
        ADD("--setenv"); ADD("SDL_VIDEODRIVER"); ADD("wayland");
    }
    char folder_sources[NT_USER_FOLDER_COUNT][64];
    char folder_targets[NT_USER_FOLDER_COUNT][sizeof(NT_GUEST_FOLDER_MOUNTS) + 32];
    for (size_t i = 0; i < NT_USER_FOLDER_COUNT; ++i) {
        if (folders[i] == NULL)
            continue;
        const int fd = inherit_mount_descriptor(nt_open_shared_folder(folders[i], home));
        if (fd < 0) {
            fprintf(stderr, "Cannot share %s=%s: %s\n", nt_user_folders[i].name, folders[i], strerror(errno));
            return 2;
        }
        snprintf(folder_sources[i], sizeof(folder_sources[i]), "/proc/self/fd/%d", fd);
        snprintf(folder_targets[i], sizeof(folder_targets[i]), "%s/%s", NT_GUEST_FOLDER_MOUNTS, nt_user_folders[i].name);
        ADD("--bind"); ADD(folder_sources[i]); ADD(folder_targets[i]);
    }
    /* Each extra DOS root is mapped directly from its authorized Linux
     * descriptor. The guest sees only its dedicated /guest-drives or
     * /guest-unc mount, never the original host directory pathname. */
    char drive_sources[26][64], drive_targets[26][48];
    for (size_t i = 0; i < 26; ++i) {
        if (requested_drives[i] == NULL)
            continue;
        const int fd = inherit_mount_descriptor(nt_open_shared_folder(requested_drives[i], home));
        if (fd < 0) {
            fprintf(stderr, "Cannot authorize drive %c: %s\n", (int)('A' + i), strerror(errno));
            return 2;
        }
        snprintf(drive_sources[i], sizeof(drive_sources[i]), "/proc/self/fd/%d", fd);
        snprintf(drive_targets[i], sizeof(drive_targets[i]), "/guest-drives/%c", (int)('A' + i));
        ADD("--bind"); ADD(drive_sources[i]); ADD(drive_targets[i]);
    }
    char unc_sources[EXTRA_UNC_LIMIT][64], unc_targets[EXTRA_UNC_LIMIT][320];
    for (size_t i = 0; i < requested_unc_count; ++i) {
        const int fd = inherit_mount_descriptor(nt_open_shared_folder(requested_unc[i].directory, home));
        if (fd < 0) {
            fprintf(stderr, "Cannot authorize UNC %s/%s: %s\n",
                    requested_unc[i].server, requested_unc[i].share, strerror(errno));
            return 2;
        }
        snprintf(unc_sources[i], sizeof(unc_sources[i]), "/proc/self/fd/%d", fd);
        snprintf(unc_targets[i], sizeof(unc_targets[i]), "/guest-unc/%.63s/%.63s",
                 requested_unc[i].server, requested_unc[i].share);
        ADD("--bind"); ADD(unc_sources[i]); ADD(unc_targets[i]);
    }
    ADD("--"); ADD(worker_executable); ADD("--worker"); ADD(inside); ADD(command);
    args[n] = NULL;
#undef ADD
    /* Acquire optional owner-bound host leases before exec. Guardian closes
     * inherited grants and never exposes the host bus to the guest. */
    const int lease_mask = nt_host_session_start(&host_session);
    if (lease_mask < 0)
        fprintf(stderr, "NT host session hints unavailable: %s\n", strerror(errno));
    else {
        if (host_session.performance && !(lease_mask & NT_HOST_POWER_HELD))
            fputs("NT host performance profile unavailable\n", stderr);
        if (host_session.idle_inhibit && !(lease_mask & NT_HOST_IDLE_HELD))
            fputs("NT host idle inhibit unavailable\n", stderr);
    }
    /* Trusted pre-exec resource hint; never exported to the guest. */
    const int io_result = nt_host_io_apply(host_io_level);
    if (io_result == NT_HOST_IO_ERROR)
        fprintf(stderr, "NT host I/O priority not verified: %s\n", strerror(errno));
    else if (io_result == NT_HOST_IO_PRESERVED)
        fputs("NT host I/O priority: existing policy preserved\n", stderr);
    execv("/usr/bin/bwrap", args);
    const int error = errno;
    close(profile);
    errno = error;
    perror("bubblewrap unavailable; install bubblewrap and enable user namespaces");
    return 127;
}

static void usage(const char *command)
{
    fprintf(stderr,
            "Usage: %s [--share Folder=/absolute/linux/path]... [--drive D=/absolute/linux/path]\n"
            "          [--unc server/share=/absolute/linux/path]... [--] program.exe [arguments...]\n"
            "       %s --remember-share Folder=/absolute/linux/path\n"
            "       %s --forget-share Folder\n"
            "Mappings: Desktop, Documents, Downloads, Music, Pictures, Videos.\n"
            "Remembered grants are stored in private $XDG_CONFIG_HOME/nt-native-linux/shares.conf\n"
            "(or $HOME/.config/nt-native-linux/shares.conf) and apply to every launch.\n"
            "A per-launch --share overrides a remembered mapping for that folder.\n"
            "--drive and --unc are explicit per-launch Linux directory grants, never automatic mounts.\n"
            "Requires bubblewrap + Wayland. For headless smoke tests use SDL_VIDEODRIVER=offscreen.\n",
            command, command, command);
    fputs("       --remember-drive D=/absolute/linux/path (one-time grant)\n"
          "       --forget-drive D (revoke remembered drive)\n"
          "Drive mappings D:-Z: persist in private drives.conf; --drive overrides them per launch.\n"
          "       --remember-unc server/share=/absolute/linux/path\n"
          "       --forget-unc server/share\n"
          "UNC grants persist in private unc.conf; --unc overrides them per launch.\n",
          stderr);
}

int main(int argc, char **argv)
{
    if (argc > 0 && strcmp(argv[0], NT_USER_WORKER) == 0)
        worker_executable = NT_USER_WORKER;
    if (argc > 1 && strcmp(argv[1], "--worker") == 0)
        return argc == 4 ? run_worker(argv[2], argv[3]) : 125;
    if (argc == 5 &&
        (strcmp(argv[1], "--child") == 0 || strcmp(argv[1], "--child-suspended") == 0)) {
        const bool suspended = strcmp(argv[1], "--child-suspended") == 0;
        if (!worker_ready(true, suspended))
            return 125;
        /* Parent handshake must complete before guest PE instructions. */
        if (!nt_broker_client_attach(8))
            return 125;
        if (suspended) {
            /* A trusted parent must release the startup gate. EOF must
             * not accidentally execute the guest, even if the parent dies. */
            unsigned char token = 0;
            ssize_t count;
            do {
                count = read(5, &token, 1);
            } while (count < 0 && errno == EINTR);
            close(5);
            if (count != 1 || token != 'G')
                return 125;
        }
        char **entries = NULL;
        char *storage = NULL;
        const bool valid = nt_runtime_read_child_environment(6, &entries, &storage);
        close(6);
        if (!valid) {
            fputs("Refusing unsealed or invalid child environment snapshot\n", stderr);
            return 125;
        }
        active_child_environment = entries;
        active_child_manifest = 7;
        const int result = execute_pe(3, argv[2], argv[3], argv[4], 4);
        nt_broker_client_detach();
        if (active_child_manifest >= 0)
            close(active_child_manifest);
        active_child_manifest = -1;
        active_child_environment = NULL;
        free(entries);
        free(storage);
        return result;
    }
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        usage(argv[0]);
        return 0;
    }
    const char *names[NT_USER_FOLDER_COUNT];
    for (size_t i = 0; i < NT_USER_FOLDER_COUNT; ++i)
        names[i] = nt_user_folders[i].name;
    const char *home = getenv("HOME");
    const char *config_home = getenv("XDG_CONFIG_HOME");
    if (argc >= 2 && (strcmp(argv[1], "--remember-share") == 0 ||
                      strcmp(argv[1], "--forget-share") == 0)) {
        const bool remember = strcmp(argv[1], "--remember-share") == 0;
        if (argc != 3) {
            usage(argv[0]);
            return 2;
        }
        const char *folder = argv[2];
        const char *directory = NULL;
        char name[64];
        if (remember) {
            const char *equals = strchr(argv[2], '=');
            const size_t length = equals != NULL ? (size_t)(equals - argv[2]) : 0;
            if (length == 0 || length >= sizeof(name) || equals[1] != '/') {
                usage(argv[0]);
                return 2;
            }
            memcpy(name, folder, length);
            name[length] = '\0';
            folder = name;
            directory = equals + 1;
        }
        if (nt_guest_share_update(config_home, home, names, NT_USER_FOLDER_COUNT,
                                  folder, directory) != 0) {
            fprintf(stderr, "Cannot update native folder grant: %s\n", strerror(errno));
            return 2;
        }
        fprintf(stderr, "%s native folder grant: %s\n", remember ? "Remembered" : "Removed",
                folder);
        return 0;
    }

    /* Drive grants are independent of known folders: they refer to an
     * existing, explicitly approved Linux directory, not an auto-discovered
     * partition or to the user's full HOME. */
    if (argc >= 2 && (strcmp(argv[1], "--remember-drive") == 0 ||
                      strcmp(argv[1], "--forget-drive") == 0)) {
        const bool remember = strcmp(argv[1], "--remember-drive") == 0;
        if (argc != 3 || strlen(argv[2]) < 1 ||
            (remember && (argv[2][1] != '=' || argv[2][2] != '/')) ||
            (!remember && argv[2][1] != '\0')) {
            usage(argv[0]);
            return 2;
        }
        const char letter = argv[2][0];
        const char *directory = remember ? argv[2] + 2 : NULL;
        if (nt_guest_drive_update(config_home, home, letter, directory) != 0) {
            fprintf(stderr, "Cannot update DOS drive grant: %s\n", strerror(errno));
            return 2;
        }
        fprintf(stderr, "%s DOS drive %c: grant\n",
                remember ? "Remembered" : "Removed", letter);
        return 0;
    }

    if (argc >= 2 && (strcmp(argv[1], "--remember-unc") == 0 ||
                      strcmp(argv[1], "--forget-unc") == 0)) {
        const bool remember = strcmp(argv[1], "--remember-unc") == 0;
        if (argc != 3) {
            usage(argv[0]);
            return 2;
        }
        const char *mapping = argv[2];
        const char *slash = strchr(mapping, '/');
        const char *equals = strchr(mapping, '=');
        const size_t server_len = slash ? (size_t)(slash - mapping) : 0;
        const size_t share_len = slash ?
            (size_t)((remember && equals && equals > slash ? equals : mapping + strlen(mapping)) - slash - 1) : 0;
        if (!slash || server_len == 0 || server_len >= 64 || share_len == 0 ||
            share_len >= 64 || (remember && (!equals || equals[1] != '/' || equals < slash)) ||
            (!remember && equals != NULL)) {
            usage(argv[0]);
            return 2;
        }
        char server[64], share[64];
        memcpy(server, mapping, server_len);
        server[server_len] = '\0';
        memcpy(share, slash + 1, share_len);
        share[share_len] = '\0';
        if (!valid_share_label(server) || !valid_share_label(share) ||
            server[0] == '.' || share[0] == '.') {
            usage(argv[0]);
            return 2;
        }
        if (nt_guest_unc_update(config_home, home, server, share,
                                remember ? equals + 1 : NULL) != 0) {
            fprintf(stderr, "Cannot update UNC grant: %s\n", strerror(errno));
            return 2;
        }
        fprintf(stderr, "%s UNC grant: %s/%s\n",
                remember ? "Remembered" : "Removed", server, share);
        return 0;
    }

    const char *folders[NT_USER_FOLDER_COUNT] = {0};
    int arg = 1;
    while (arg + 1 < argc) {
        const char *option = argv[arg], *mapping = argv[arg + 1];
        const char *equals = strchr(mapping, '=');
        if (strcmp(option, "--share") == 0) {
            size_t folder = 0;
            if (equals != NULL && equals[1] == '/') {
                const size_t length = (size_t)(equals - mapping);
                for (; folder < NT_USER_FOLDER_COUNT; ++folder) {
                    const char *name = nt_user_folders[folder].name;
                    if (strlen(name) == length && memcmp(mapping, name, length) == 0)
                        break;
                }
            } else {
                folder = NT_USER_FOLDER_COUNT;
            }
            if (folder == NT_USER_FOLDER_COUNT || folders[folder] != NULL) {
                fprintf(stderr, "Invalid or duplicate folder mapping: %s\n", mapping);
                usage(argv[0]);
                return 2;
            }
            folders[folder] = equals + 1;
        } else if (strcmp(option, "--drive") == 0) {
            char letter = mapping[0];
            if (letter >= 'a' && letter <= 'z')
                letter -= 'a' - 'A';
            if (!equals || equals != mapping + 1 || equals[1] != '/' ||
                letter < 'A' || letter > 'Z' || letter == 'C' ||
                requested_drives[letter - 'A'] != NULL) {
                fprintf(stderr, "Invalid or duplicate drive grant: %s\n", mapping);
                return 2;
            }
            requested_drives[letter - 'A'] = equals + 1;
        } else if (strcmp(option, "--unc") == 0) {
            const char *slash = strchr(mapping, '/');
            char server[64], share[64];
            const size_t server_length = slash ? (size_t)(slash - mapping) : 0;
            const size_t share_length = equals && slash && equals > slash ?
                                        (size_t)(equals - slash - 1) : 0;
            if (!equals || equals[1] != '/' || server_length == 0 ||
                server_length >= sizeof(server) || share_length == 0 ||
                share_length >= sizeof(share) || requested_unc_count == EXTRA_UNC_LIMIT ||
                memchr(slash + 1, '/', share_length) != NULL) {
                fprintf(stderr, "Invalid UNC grant: %s\n", mapping);
                return 2;
            }
            memcpy(server, mapping, server_length);
            server[server_length] = '\0';
            memcpy(share, slash + 1, share_length);
            share[share_length] = '\0';
            if (!valid_share_label(server) || !valid_share_label(share) ||
                server[0] == '.' || share[0] == '.') {
                fprintf(stderr, "Invalid UNC server/share: %s\n", mapping);
                return 2;
            }
            for (size_t i = 0; i < requested_unc_count; ++i)
                if (strcasecmp(requested_unc[i].server, server) == 0 &&
                    strcasecmp(requested_unc[i].share, share) == 0) {
                    fprintf(stderr, "Duplicate UNC grant: %s\n", mapping);
                    return 2;
                }
            strcpy(requested_unc[requested_unc_count].server, server);
            strcpy(requested_unc[requested_unc_count].share, share);
            requested_unc[requested_unc_count++].directory = equals + 1;
        } else {
            break;
        }
        arg += 2;
    }
    const bool end_options = arg < argc && strcmp(argv[arg], "--") == 0;
    if (end_options)
        ++arg;
    if (arg >= argc || (!end_options && argv[arg][0] == '-')) {
        usage(argv[0]);
        return 2;
    }
    char *remembered[NT_USER_FOLDER_COUNT] = {0};
    if (nt_guest_share_load(config_home, home, names, NT_USER_FOLDER_COUNT, remembered) != 0) {
        fprintf(stderr, "Cannot load native folder grants: %s\n", strerror(errno));
        return 2;
    }
    for (size_t i = 0; i < NT_USER_FOLDER_COUNT; ++i)
        if (folders[i] == NULL)
            folders[i] = remembered[i];
    char *remembered_drives[NT_GUEST_EXTRA_DRIVES] = {0};
    if (nt_guest_drive_load(config_home, home, remembered_drives) != 0) {
        fprintf(stderr, "Cannot load DOS drive grants: %s\n", strerror(errno));
        nt_guest_share_free(remembered, NT_USER_FOLDER_COUNT);
        return 2;
    }
    for (size_t i = 0; i < NT_GUEST_EXTRA_DRIVES; ++i) {
        /* Explicit --drive for this launch takes precedence. */
        if (requested_drives[i + ('D' - 'A')] == NULL)
            requested_drives[i + ('D' - 'A')] = remembered_drives[i];
    }
    struct nt_guest_unc_grant remembered_unc[NT_GUEST_UNC_LIMIT] = {0};
    size_t remembered_unc_count = 0;
    if (nt_guest_unc_load(config_home, home, remembered_unc, &remembered_unc_count) != 0) {
        fprintf(stderr, "Cannot load UNC grants: %s\n", strerror(errno));
        nt_guest_share_free(remembered, NT_USER_FOLDER_COUNT);
        nt_guest_share_free(remembered_drives, NT_GUEST_EXTRA_DRIVES);
        return 2;
    }
    for (size_t i = 0; i < remembered_unc_count; ++i) {
        bool overridden = false;
        for (size_t j = 0; j < requested_unc_count; ++j)
            if (strcasecmp(remembered_unc[i].server, requested_unc[j].server) == 0 &&
                strcasecmp(remembered_unc[i].share, requested_unc[j].share) == 0)
                overridden = true;
        if (overridden)
            continue;
        if (requested_unc_count == EXTRA_UNC_LIMIT) {
            fputs("Too many authorized UNC shares (maximum 8)\n", stderr);
            nt_guest_unc_free(remembered_unc, remembered_unc_count);
            nt_guest_share_free(remembered, NT_USER_FOLDER_COUNT);
            nt_guest_share_free(remembered_drives, NT_GUEST_EXTRA_DRIVES);
            return 2;
        }
        strcpy(requested_unc[requested_unc_count].server, remembered_unc[i].server);
        strcpy(requested_unc[requested_unc_count].share, remembered_unc[i].share);
        requested_unc[requested_unc_count++].directory = remembered_unc[i].directory;
    }
    const int result = run_isolated(argv[arg], folders, argc - arg - 1, argv + arg + 1);
    nt_guest_unc_free(remembered_unc, remembered_unc_count);
    nt_guest_share_free(remembered, NT_USER_FOLDER_COUNT);
    nt_guest_share_free(remembered_drives, NT_GUEST_EXTRA_DRIVES);
    return result;
}
