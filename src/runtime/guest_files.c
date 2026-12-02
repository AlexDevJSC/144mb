/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "console.h"
#include "nt_services.h"
#include "winbase.h"
#include "winfile.h"
#include "fs4_remote.h"
#include "nt_acl_engine.h"
#include "guest_security.h"
#include "nt_acl_storage.h"
#include "section_memory.h"
#include "sync.h"
#include "user_folders.h"

#include <dirent.h>
#include <errno.h>
#include <unicode/uchar.h>
#include <unicode/utf8.h>
#include <fcntl.h>
#include <limits.h>
#include <inttypes.h>
#include <linux/fs.h>
#include <linux/openat2.h>
#include <sys/mman.h>
#include <sys/file.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/xattr.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t root_lock = PTHREAD_MUTEX_INITIALIZER;
static int drive_root = -1;
static char guest_cwd[PATH_MAX];
/* An open O_RDONLY directory fd carries a shared flock for the current
 * Windows directory. Unlike a string-only CWD, it blocks another NT
 * worker's exclusive DeleteFile/MoveFileEx guard on the same Linux inode. */
static int guest_cwd_fd = -1;
/* DOS keeps a separate current directory for each mounted drive. The
 * visible process CWD may be D:, but C:relative must still resolve
 * against the last C: directory, and vice versa. */
static char guest_drive_cwds[26][PATH_MAX];
static struct { int fd; bool active; } drive_roots[26];
enum { UNC_LIMIT = 8, UNC_PART_MAX = 63 };
static struct {
    int fd;
    char server[UNC_PART_MAX + 1], share[UNC_PART_MAX + 1];
    bool active;
} unc_roots[UNC_LIMIT];

/* Each drive/share requires an explicit host root grant; no host drive,
 * /mnt share or network resource is exposed by inference. */
static bool unc_part(const char *text)
{
    const size_t n = strnlen(text, UNC_PART_MAX + 2);
    if (!n || n > UNC_PART_MAX || strcmp(text, ".") == 0 || strcmp(text, "..") == 0)
        return false;
    for (size_t i = 0; i < n; ++i)
        if (!((text[i] >= 'a' && text[i] <= 'z') ||
              (text[i] >= 'A' && text[i] <= 'Z') ||
              (text[i] >= '0' && text[i] <= '9') ||
              text[i] == '-' || text[i] == '_' || text[i] == '.'))
            return false;
    return true;
}

bool nt_runtime_set_drive_root(char letter, const char *directory)
{
    if (letter >= 'a' && letter <= 'z')
        letter = (char)(letter - 'a' + 'A');
    if (letter <= 'C' || letter > 'Z') {
        errno = EINVAL;
        return false;
    }
    const int fd = directory ? open(directory, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) : -1;
    if (directory && fd < 0)
        return false;
    pthread_mutex_lock(&root_lock);
    const size_t index = (size_t)(letter - 'A');
    const int previous_cwd = guest_cwd[0] == letter && guest_cwd[1] == ':' ?
                             guest_cwd_fd : -1;
    if (previous_cwd >= 0) {
        guest_cwd_fd = -1;
        guest_cwd[0] = '\0';
    }
    /* A revoked/replaced grant must not keep the previous drive's CWD. */
    guest_drive_cwds[index][0] = '\0';
    if (drive_roots[index].active)
        close(drive_roots[index].fd);
    drive_roots[index].fd = fd;
    drive_roots[index].active = fd >= 0;
    pthread_mutex_unlock(&root_lock);
    if (previous_cwd >= 0)
        close(previous_cwd);
    return true;
}

bool nt_runtime_set_unc_root(const char *server, const char *share, const char *directory)
{
    if (!server || !share || !unc_part(server) || !unc_part(share)) {
        errno = EINVAL;
        return false;
    }
    const int fd = directory ? open(directory, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) : -1;
    if (directory && fd < 0)
        return false;
    pthread_mutex_lock(&root_lock);
    size_t index = UNC_LIMIT;
    size_t empty = UNC_LIMIT;
    for (size_t i = 0; i < UNC_LIMIT; ++i) {
        if (unc_roots[i].active && strcasecmp(unc_roots[i].server, server) == 0 &&
            strcasecmp(unc_roots[i].share, share) == 0) {
            index = i;
            break;
        }
        if (!unc_roots[i].active && empty == UNC_LIMIT)
            empty = i;
    }
    if (index == UNC_LIMIT)
        index = empty;
    if (index == UNC_LIMIT) {
        pthread_mutex_unlock(&root_lock);
        if (fd >= 0)
            close(fd);
        errno = ENOSPC;
        return false;
    }
    if (unc_roots[index].active)
        close(unc_roots[index].fd);
    unc_roots[index].fd = fd;
    unc_roots[index].active = fd >= 0;
    snprintf(unc_roots[index].server, sizeof(unc_roots[index].server), "%s", server);
    snprintf(unc_roots[index].share, sizeof(unc_roots[index].share), "%s", share);
    pthread_mutex_unlock(&root_lock);
    return true;
}
static struct { int fd; bool active; } folder_roots[NT_USER_FOLDER_COUNT];

bool nt_runtime_set_file_root(const char *directory)
{
    const int next = directory != NULL ? open(directory, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) : -1;
    if (directory != NULL && next < 0)
        return false;
    pthread_mutex_lock(&root_lock);
    const int previous = drive_root;
    const int previous_cwd = guest_cwd_fd;
    guest_cwd_fd = -1;
    drive_root = next;
    for (size_t i = 0; i < 26; ++i)
        if (drive_roots[i].active) {
            close(drive_roots[i].fd);
            drive_roots[i].active = false;
        }
    for (size_t i = 0; i < UNC_LIMIT; ++i)
        if (unc_roots[i].active) {
            close(unc_roots[i].fd);
            unc_roots[i].active = false;
        }
    guest_cwd[0] = '\0';
    memset(guest_drive_cwds, 0, sizeof(guest_drive_cwds));
    for (size_t i = 0; i < NT_USER_FOLDER_COUNT; ++i) {
        if (folder_roots[i].active) {
            close(folder_roots[i].fd);
            folder_roots[i].active = false;
        }
    }
    pthread_mutex_unlock(&root_lock);
    if (previous >= 0)
        close(previous);
    if (previous_cwd >= 0)
        close(previous_cwd);
    return true;
}

bool nt_runtime_set_user_folder_root(size_t folder, const char *directory)
{
    if (folder >= NT_USER_FOLDER_COUNT) {
        errno = EINVAL;
        return false;
    }
    const int fd = directory != NULL ? open(directory, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) : -1;
    if (directory != NULL && fd < 0)
        return false;
    pthread_mutex_lock(&root_lock);
    if (folder_roots[folder].active)
        close(folder_roots[folder].fd);
    folder_roots[folder].active = fd >= 0;
    folder_roots[folder].fd = fd;
    pthread_mutex_unlock(&root_lock);
    return true;
}

unsigned int nt_runtime_shared_user_folders(void)
{
    unsigned int folders = 0;
    pthread_mutex_lock(&root_lock);
    for (size_t i = 0; i < NT_USER_FOLDER_COUNT; ++i) {
        if (folder_roots[i].active)
            folders |= 1u << i;
    }
    pthread_mutex_unlock(&root_lock);
    return folders;
}

/* The caller holds root_lock while resolving paths and duplicating the root. */
static int path_root(const char **path)
{
    if ((*path)[0] >= 'D' && (*path)[0] <= 'Z' && (*path)[1] == ':' &&
        ((*path)[2] == '/' || (*path)[2] == '\0')) {
        const int drive = (*path)[0] - 'A';
        if (!drive_roots[drive].active) {
            errno = EACCES;
            return -1;
        }
        *path = (*path)[2] == '/' ? *path + 3 : ".";
        if (**path == '\0')
            *path = ".";
        return drive_roots[drive].fd;
    }
    if (strncmp(*path, "@UNC:/", 6) == 0) {
        const char *name = *path + 6;
        const char *slash = strchr(name, '/');
        if (!slash) {
            errno = EACCES;
            return -1;
        }
        const char *end = strchr(slash + 1, '/');
        if (!end)
            end = slash + strlen(slash);
        for (size_t i = 0; i < UNC_LIMIT; ++i) {
            if (unc_roots[i].active &&
                strlen(unc_roots[i].server) == (size_t)(slash - name) &&
                strlen(unc_roots[i].share) == (size_t)(end - slash - 1) &&
                strncasecmp(unc_roots[i].server, name, (size_t)(slash - name)) == 0 &&
                strncasecmp(unc_roots[i].share, slash + 1, (size_t)(end - slash - 1)) == 0) {
                *path = *end == '/' ? end + 1 : ".";
                if (**path == '\0')
                    *path = ".";
                return unc_roots[i].fd;
            }
        }
        errno = EACCES;
        return -1;
    }
    for (size_t i = 0; i < NT_USER_FOLDER_COUNT; ++i) {
        if (!folder_roots[i].active)
            continue;
        const char *prefix = nt_user_folders[i].relative;
        const size_t length = strlen(prefix);
        if (strncasecmp(*path, prefix, length) == 0 && ((*path)[length] == '/' || (*path)[length] == '\0')) {
            *path = (*path)[length] == '/' ? *path + length + 1 : ".";
            return folder_roots[i].fd;
        }
    }
    if (drive_root < 0)
        errno = ENOENT;
    return drive_root;
}

static int duplicate_root(const char **path)
{
    pthread_mutex_lock(&root_lock);
    const int root = path_root(path);
    int result = -1;
    if (root >= 0)
        result = fcntl(root, F_DUPFD_CLOEXEC, 0);
    else if (errno == 0)
        errno = ENOENT;
    const int error = errno;
    pthread_mutex_unlock(&root_lock);
    errno = error;
    return result;
}

static bool separator(char byte)
{
    return byte == '\\' || byte == '/';
}

static bool device_name(const char *name, size_t size)
{
    char stem[5];
    size_t length = 0;
    while (length < size && name[length] != '.' && length < sizeof(stem) - 1) {
        const char byte = name[length];
        stem[length++] = byte >= 'a' && byte <= 'z' ? (char)(byte - ('a' - 'A')) : byte;
    }
    if (length < size && name[length] != '.')
        return false;
    stem[length] = '\0';
    return strcmp(stem, "CON") == 0 || strcmp(stem, "PRN") == 0 ||
           strcmp(stem, "AUX") == 0 || strcmp(stem, "NUL") == 0 ||
           (length == 4 && stem[3] >= '1' && stem[3] <= '9' &&
            (memcmp(stem, "COM", 3) == 0 || memcmp(stem, "LPT", 3) == 0));
}

/* Internal DOS root markers use names impossible to type as ordinary
 * Windows path components, so a C: directory cannot impersonate a grant. */
static size_t root_boundary(const char *path)
{
    if (path[0] >= 'D' && path[0] <= 'Z' && path[1] == ':')
        return 2;
    if (strncmp(path, "@UNC:/", 6) == 0) {
        const char *share = strchr(path + 6, '/');
        if (!share)
            return 0;
        const char *end = strchr(share + 1, '/');
        return end ? (size_t)(end - path) : strlen(path);
    }
    return 0;
}

static bool normalize_path(const char *input, char output[PATH_MAX], bool allow_root)
{
    if (input == NULL || *input == '\0') {
        errno = EINVAL;
        return false;
    }
    if (strnlen(input, PATH_MAX) == PATH_MAX) {
        errno = ENAMETOOLONG;
        return false;
    }
    /* Normalized host-side paths are UTF-8 only. Win32 A and CRT ANSI
     * entrypoints must decode ACP *before* calling this internal resolver.
     * Never guess a second encoding for malformed UTF-8: that can select
     * a different object in an already-granted Linux directory. */
    if (nt_MultiByteToWideChar(65001, 8, input, -1, NULL, 0) == 0) {
        errno = EILSEQ;
        return false;
    }
    /* Plain \\\\server\\share and extended \\\\?\\UNC\\server\\share
     * resolve only through an explicit descriptor-backed UNC grant. */
    bool extended = false, network = false;
    if (input[0] == '\\' && input[1] == '\\' &&
        input[2] == '?' && input[3] == '\\') {
        extended = true;
        input += 4;
        if (strncasecmp(input, "UNC\\", 4) == 0) {
            network = true;
            input += 4;
        }
    } else if (separator(input[0]) && separator(input[1])) {
        network = true;
        input += 2;
    }
    const bool has_drive = !network && input[1] == ':';
    const bool absolute = network || (has_drive ? separator(input[2]) : separator(input[0]));
    size_t used = 0;
    if (network) {
        const char *server = input;
        while (*input && !separator(*input))
            ++input;
        const size_t server_len = (size_t)(input - server);
        if (!separator(*input) || server_len == 0 || server_len > UNC_PART_MAX) {
            errno = EACCES;
            return false;
        }
        ++input;
        const char *share = input;
        while (*input && !separator(*input))
            ++input;
        const size_t share_len = (size_t)(input - share);
        if (share_len == 0 || share_len > UNC_PART_MAX) {
            errno = EACCES;
            return false;
        }
        char host[UNC_PART_MAX + 1], volume[UNC_PART_MAX + 1];
        memcpy(host, server, server_len);
        host[server_len] = '\0';
        memcpy(volume, share, share_len);
        volume[share_len] = '\0';
        if (!unc_part(host) || !unc_part(volume)) {
            errno = EINVAL;
            return false;
        }
        pthread_mutex_lock(&root_lock);
        bool granted = false;
        for (size_t i = 0; i < UNC_LIMIT; ++i)
            if (unc_roots[i].active && strcasecmp(unc_roots[i].server, host) == 0 &&
                strcasecmp(unc_roots[i].share, volume) == 0)
                granted = true;
        pthread_mutex_unlock(&root_lock);
        if (!granted) {
            errno = EACCES;
            return false;
        }
        used = (size_t)snprintf(output, PATH_MAX, "@UNC:/%s/%s", host, volume);
    } else if (has_drive) {
        char drive = *input;
        if (drive >= 'a' && drive <= 'z')
            drive = (char)(drive - 'a' + 'A');
        if (drive < 'C' || drive > 'Z' || (extended && !absolute)) {
            errno = EINVAL;
            return false;
        }
        if (drive != 'C') {
            pthread_mutex_lock(&root_lock);
            const bool granted = drive_roots[drive - 'A'].active;
            pthread_mutex_unlock(&root_lock);
            if (!granted) {
                errno = EACCES;
                return false;
            }
            output[0] = drive;
            output[1] = ':';
            used = 2;
            if (!absolute) {
                pthread_mutex_lock(&root_lock);
                const char *remembered = guest_drive_cwds[drive - 'A'];
                if (remembered[0] != '\0') {
                    used = strlen(remembered);
                    memcpy(output, remembered, used);
                }
                pthread_mutex_unlock(&root_lock);
            }
        } else if (!absolute) {
            pthread_mutex_lock(&root_lock);
            used = strlen(guest_drive_cwds['C' - 'A']);
            memcpy(output, guest_drive_cwds['C' - 'A'], used);
            pthread_mutex_unlock(&root_lock);
        }
        input += 2;
    } else if (extended) {
        errno = EACCES;
        return false;
    } else if (!absolute) {
        pthread_mutex_lock(&root_lock);
        used = strlen(guest_cwd);
        memcpy(output, guest_cwd, used);
        pthread_mutex_unlock(&root_lock);
    } else {
        /* A single slash is relative to the current drive's root. */
        pthread_mutex_lock(&root_lock);
        if (guest_cwd[0] >= 'D' && guest_cwd[0] <= 'Z' && guest_cwd[1] == ':') {
            output[0] = guest_cwd[0];
            output[1] = ':';
            used = 2;
        } else if (strncmp(guest_cwd, "@UNC:/", 6) == 0) {
            used = root_boundary(guest_cwd);
            memcpy(output, guest_cwd, used);
        }
        pthread_mutex_unlock(&root_lock);
    }
    while (*input != '\0') {
        while (separator(*input))
            ++input;
        const char *component = input;
        while (*input != '\0' && !separator(*input)) {
            const unsigned char byte = (unsigned char)*input;
            if (byte < 0x20 || byte == 0x7f || strchr("<>:\"|?*", byte) != NULL) {
                errno = EINVAL;
                return false;
            }
            ++input;
        }
        const size_t length = (size_t)(input - component);
        if (length == 0 || (length == 1 && component[0] == '.'))
            continue;
        if (length == 2 && memcmp(component, "..", 2) == 0) {
            output[used] = '\0';
            /* A shared known-folder root is a separate security grant.
             * Do not turn Documents/../secret into an unshared C: path. */
            bool at_share_boundary = false;
            pthread_mutex_lock(&root_lock);
            for (size_t i = 0; i < NT_USER_FOLDER_COUNT; ++i) {
                const char *prefix = nt_user_folders[i].relative;
                if (folder_roots[i].active && strlen(prefix) == used &&
                    strncasecmp(output, prefix, used) == 0) {
                    at_share_boundary = true;
                    break;
                }
            }
            pthread_mutex_unlock(&root_lock);
            if (used <= root_boundary(output) || at_share_boundary) {
                errno = EACCES;
                return false;
            }
            const size_t boundary = root_boundary(output);
            while (used > boundary && output[used - 1] != '/')
                --used;
            if (used > boundary)
                --used;
            continue;
        }
        if (component[length - 1] == '.' || component[length - 1] == ' ' ||
            device_name(component, length)) {
            errno = EINVAL;
            return false;
        }
        if (length + (used != 0) >= PATH_MAX - used) {
            errno = ENAMETOOLONG;
            return false;
        }
        if (used != 0)
            output[used++] = '/';
        memcpy(output + used, component, length);
        used += length;
    }
    if (used == 0 && !allow_root) {
        errno = EINVAL;
        return false;
    }
    output[used] = '\0';
    return true;
}

static bool guest_path(const char *input, char output[PATH_MAX])
{
    return normalize_path(input, output, false);
}

/* Unicode simple case fold, one code point at a time, independent of
 * the host's locale. NT filenames are ordinal UTF-16 comparisons: do not
 * apply NFC/NFD normalization or multi-codepoint folds implicitly.
 * Invalid UTF-8 host names are accessible only through exact byte matches. */
static int32_t next_folded(const char **cursor, const char *end)
{
    if (*cursor >= end)
        return -1;
    int32_t offset = 0;
    UChar32 codepoint;
    U8_NEXT(*cursor, offset, (int32_t)(end - *cursor), codepoint);
    if (codepoint < 0)
        return -1;
    *cursor += offset;
    return u_foldCase(codepoint, U_FOLD_CASE_DEFAULT);
}

static bool case_prefix(const char *path, const char *prefix, size_t *consumed)
{
    const char *start = path, *p_end = path + strlen(path);
    const char *q_end = prefix + strlen(prefix);
    while (prefix < q_end) {
        if (path >= p_end)
            return false;
        const int32_t p = next_folded(&path, p_end);
        const int32_t q = next_folded(&prefix, q_end);
        if (p < 0 || q < 0 || p != q)
            return false;
    }
    if (consumed)
        *consumed = (size_t)(path - start);
    return path == p_end || *path == '/';
}

static bool same_unicode_name(const char *left, const char *right)
{
    size_t consumed = 0;
    return case_prefix(left, right, &consumed) &&
           left[consumed] == '\0';
}

/* '*' and '?' operate on Unicode scalars, not UTF-8 bytes. DOS '*.*'
 * is handled by the caller; all comparisons share the path fold table.
 * An iterative backtracker bounds stack use with untrusted names. */
static bool unicode_wildcard(const char *pattern, const char *name)
{
    const char *p_end = pattern + strlen(pattern), *n_end = name + strlen(name);
    const char *retry_pattern = NULL, *retry_name = NULL;
    while (name < n_end) {
        if (pattern < p_end && *pattern == '*') {
            do { ++pattern; } while (pattern < p_end && *pattern == '*');
            retry_pattern = pattern;
            retry_name = name;
            continue;
        }
        const char *before_p = pattern, *before_n = name;
        const bool any = pattern < p_end && *pattern == '?';
        if (any)
            ++pattern;
        const int32_t needle = any ? 0 : next_folded(&pattern, p_end);
        const int32_t scalar = next_folded(&name, n_end);
        if (scalar >= 0 && (any || (needle >= 0 && scalar == needle)))
            continue;
        if (retry_pattern == NULL || retry_name >= n_end)
            return false;
        pattern = retry_pattern;
        name = retry_name;
        if (next_folded(&name, n_end) < 0)
            return false;
        retry_name = name;
        (void)before_p;
        (void)before_n;
    }
    while (pattern < p_end && *pattern == '*')
        ++pattern;
    return pattern == p_end;
}

static int confined_open_raw(int root, const char *path, int flags, unsigned int mode)
{
    const struct open_how how = {
        .flags = (uint64_t)(flags | O_CLOEXEC),
        .mode = mode,
        .resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_XDEV
    };
    return (int)syscall(SYS_openat2, root, path, &how, sizeof(how));
}

/* Crash hooks exist ONLY in a dedicated CI binary built from a separate
 * guest_files object, never in a production PE runner or mediator. They
 * simulate SIGKILL at durable syscall boundaries (NOT power failure). */
#ifdef NTNATIVE_TEST_DOS83_CRASH_HOOKS
#include <signal.h>
static void dos83_test_crash(const char *phase)
{
    const char *requested = getenv("NT_DOS83_TEST_CRASH");
    if (requested && strcmp(requested, phase) == 0) {
        (void)raise(SIGKILL);
        _exit(137);
    }
}
/* Test-only fsync failure, once per process. Production has NO environment
 * controlled storage failure path. This specifically exercises the unsafe
 * truncate-success/fsync-error window on a WAL that appears empty. */
static bool dos83_test_io_error(const char *phase)
{
    static _Atomic bool injected;
    const char *requested = getenv("NT_DOS83_TEST_IO_ERROR");
    if (requested && strcmp(requested, phase) == 0 &&
        !atomic_exchange(&injected, true)) {
        errno = EIO;
        return true;
    }
    return false;
}
#else
#define dos83_test_crash(phase) ((void)0)
#define dos83_test_io_error(phase) (false)
#endif

/* An admitted FUSE namespace callback already owns the physical WAL
 * exclusive lock. It must not attempt to acquire dos83_lock after WAL:
 * rename acquires the locks in the opposite order. The per-directory
 * registry flock still serializes alias assignment across processes. */
static _Thread_local unsigned int fs4_wal_guard_depth;
#include "dos83_alias.inc"

/* Exact spelling wins, including a symlink (the actual open rejects it).
 * Two differently-cased alternatives without an exact match are ambiguous. */
static int resolve_name(int parent, const char *asked, char actual[NAME_MAX + 1])
{
    const size_t length = strlen(asked);
    if (!length || length > NAME_MAX) {
        errno = length ? ENAMETOOLONG : EINVAL;
        return -1;
    }
    struct stat stat_info;
    if (fstatat(parent, asked, &stat_info, AT_SYMLINK_NOFOLLOW) == 0) {
        memcpy(actual, asked, length + 1);
        return 1;
    }
    if (errno != ENOENT)
        return -1;
    const int scan_fd = confined_open_raw(parent, ".", O_RDONLY | O_DIRECTORY, 0);
    if (scan_fd < 0)
        return -1;
    DIR *dir = fdopendir(scan_fd);
    if (!dir) {
        int error = errno;
        close(scan_fd);
        errno = error;
        return -1;
    }
    int matches = 0, error = 0;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) {
            error = errno;
            break;
        }
        char alias[14] = {0};
        const bool short_match = strchr(asked, '~') != NULL &&
                                 dos83_read_at(parent, entry->d_name, alias) &&
                                 strcasecmp(asked, alias) == 0;
        if (same_unicode_name(asked, entry->d_name) || short_match) {
            if (++matches > 1) {
                error = EEXIST;
                break;
            }
            strcpy(actual, entry->d_name);
        }
    }
    if (closedir(dir) != 0 && !error)
        error = errno;
    if (error) {
        errno = error;
        return -1;
    }
    if (!matches)
        memcpy(actual, asked, length + 1);
    return matches;
}

#include "junctions.inc"

/* Walk under verified directory FDs; intermediates must exist and cannot
 * escape the allowed root through symlinks, mounts or textual traversal.
 * A marked directory junction is resolved to a separate pinned directory
 * under the same granted root, never via a host symlink. */
static int open_parent(int root, const char *path, char leaf[NAME_MAX + 1])
{
    if (!path || !*path || strcmp(path, ".") == 0) {
        errno = EINVAL;
        return -1;
    }
    int parent = fcntl(root, F_DUPFD_CLOEXEC, 0);
    if (parent < 0)
        return -1;
    const char *cursor = path;
    for (;;) {
        const char *slash = strchr(cursor, '/');
        const size_t length = slash ? (size_t)(slash - cursor) : strlen(cursor);
        if (!length || length > NAME_MAX) {
            const int error = length ? ENAMETOOLONG : EINVAL;
            close(parent);
            errno = error;
            return -1;
        }
        char asked[NAME_MAX + 1], actual[NAME_MAX + 1];
        memcpy(asked, cursor, length);
        asked[length] = '\0';
        const int found = resolve_name(parent, asked, actual);
        if (found < 0) {
            const int error = errno;
            close(parent);
            errno = error;
            return -1;
        }
        if (!slash) {
            strcpy(leaf, actual);
            return parent;
        }
        if (!found) {
            close(parent);
            errno = ENOENT;
            return -1;
        }
        const int child = confined_open_raw(parent, actual, O_PATH | O_DIRECTORY, 0);
        const int error = errno;
        close(parent);
        if (child < 0) {
            errno = error;
            return -1;
        }
        parent = nt_junction_follow(root, child);
        if (parent < 0)
            return -1;
        cursor = slash + 1;
    }
}

static int confined_open(int root, const char *path, int flags, unsigned int mode)
{
    if (strcmp(path, ".") == 0)
        return confined_open_raw(root, ".", flags, mode);
    char leaf[NAME_MAX + 1];
    const int parent = open_parent(root, path, leaf);
    if (parent < 0)
        return -1;
    int fd;
    if ((flags & O_DIRECTORY) != 0 && (flags & O_CREAT) == 0) {
        /* A directory opened by FindFirstFile/CWD may itself be a
         * junction leaf. Reopen only its pinned FD for data operations:
         * there is no text-based host path or symlink traversal. */
        const int physical = confined_open_raw(parent, leaf,
                                               O_PATH | O_DIRECTORY, 0);
        if (physical < 0) {
            fd = -1;
        } else {
            const int selected = nt_junction_follow(root, physical);
            if (selected < 0) {
                fd = -1;
            } else if ((flags & O_PATH) != 0) {
                fd = selected;
            } else {
                char pinned_path[64];
                snprintf(pinned_path, sizeof(pinned_path), "/proc/self/fd/%d", selected);
                fd = open(pinned_path, flags | O_CLOEXEC);
                const int open_error = errno;
                close(selected);
                errno = open_error;
            }
        }
    } else {
        fd = confined_open_raw(parent, leaf, flags, mode);
    }
    const int error = errno;
    close(parent);
    errno = error;
    return fd;
}

/* Host-only entrypoints: enforce the same granted-root descriptor
 * confinement as Win32 APIs. The watcher passes UTF-8 DOS paths; it must
 * never feed arbitrary absolute Linux paths through these functions. */
/* Deny direct FUSE namespace mutations before their first POSIX syscall
 * when a grant's WAL remains uncertain. Does not replace a process-wide
 * transaction lock or protect direct outside writers. */
bool nt_runtime_namespace_mutation_admissible(const char *input)
{
    char normalized[PATH_MAX];
    if (!guest_path(input, normalized))
        return false;
    const char *relative = normalized;
    int root = duplicate_root(&relative);
    if (root < 0)
        return false;
    bool ok = wal_namespace_ready(root);
    int saved = errno;
    close(root);
    if (!ok)
        errno = saved ? saved : EUCLEAN;
    return ok;
}

/* Hold the same WAL flock used by MoveFileEx while a FUSE callback changes
 * a directory entry. Without a retained lock, the admission test and the
 * POSIX syscall are a TOCTOU window across processes. */
int nt_runtime_begin_namespace_mutation(const char *input)
{
    char normalized[PATH_MAX];
    if (!guest_path(input, normalized))
        return -1;
    const char *relative = normalized;
    int root = duplicate_root(&relative);
    if (root < 0)
        return -1;
    struct dos83_wal wal;
    bool admitted = wal_open(root, &wal);
    int error = errno;
    close(root);
    if (!admitted) {
        errno = error;
        return -1;
    }
    if (!wal_empty(&wal)) {
        error = errno;
        wal_close(&wal);
        errno = error;
        return -1;
    }
    close(wal.directory);
    ++fs4_wal_guard_depth;
    return wal.fd; /* LOCK_EX remains held until end() */
}

void nt_runtime_end_namespace_mutation(int guard)
{
    if (guard >= 0) {
        close(guard);
        if (fs4_wal_guard_depth > 0)
            --fs4_wal_guard_depth;
    }
}

bool nt_runtime_refresh_dos83_path(const char *input)
{
    char normalized[PATH_MAX], leaf[NAME_MAX + 1], alias[14];
    if (!guest_path(input, normalized))
        return false;
    const char *relative = normalized;
    int root = duplicate_root(&relative);
    if (root < 0)
        return false;
    if (!wal_namespace_ready(root)) {
        const int cause = errno;
        close(root);
        errno = cause;
        return false;
    }
    int parent = open_parent(root, relative, leaf);
    const int opened_error = errno;
    close(root);
    if (parent < 0) {
        errno = opened_error;
        return false;
    }
    bool ok = dos83_assign_at(parent, leaf, alias);
    const int saved = errno;
    close(parent);
    errno = saved;
    return ok;
}

bool nt_runtime_reconcile_host_rename(const char *old_path,
                                      const char *new_path)
{
    char old_normal[PATH_MAX], new_normal[PATH_MAX];
    if (!guest_path(old_path, old_normal) ||
        !guest_path(new_path, new_normal))
        return false;
    const char *from = old_normal, *to = new_normal;
    int source_root = duplicate_root(&from);
    if (source_root < 0)
        return false;
    int dest_root = duplicate_root(&to);
    if (dest_root < 0) {
        const int error = errno;
        close(source_root);
        errno = error;
        return false;
    }
    struct stat source_grant, dest_grant;
    bool same_grant = fstat(source_root, &source_grant) == 0 &&
                      fstat(dest_root, &dest_grant) == 0 &&
                      source_grant.st_dev == dest_grant.st_dev &&
                      source_grant.st_ino == dest_grant.st_ino;
    if (!same_grant) {
        close(source_root);
        close(dest_root);
        errno = EXDEV;
        return false;
    }
    char source_leaf[NAME_MAX + 1], dest_leaf[NAME_MAX + 1];
    int source_parent = open_parent(source_root, from, source_leaf);
    const int source_error = errno;
    int dest_parent = open_parent(dest_root, to, dest_leaf);
    const int dest_error = errno;
    close(source_root);
    close(dest_root);
    if (source_parent < 0 || dest_parent < 0) {
        if (source_parent >= 0)
            close(source_parent);
        if (dest_parent >= 0)
            close(dest_parent);
        errno = source_parent < 0 ? source_error : dest_error;
        return false;
    }
    const bool ok = dos83_adopt_host_move(source_parent, source_leaf,
                                          dest_parent, dest_leaf);
    const int error = errno;
    close(source_parent);
    close(dest_parent);
    errno = error;
    return ok;
}

static int open_regular(int root, const char *path, int flags, bool *created)
{
    *created = false;
    if ((flags & O_EXCL) != 0) {
        const int fd = confined_open(root, path, flags, 0666);
        *created = fd >= 0;
        return fd;
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        const int pinned = confined_open(root, path, O_PATH, 0);
        if (pinned >= 0) {
            struct stat info;
            int fd = -1;
            if (fstat(pinned, &info) == 0) {
                if (S_ISREG(info.st_mode)) {
                    /* Reopen the checked inode, even if its pathname changed. */
                    char fd_path[64];
                    snprintf(fd_path, sizeof(fd_path), "/proc/self/fd/%d", pinned);
                    fd = open(fd_path, (flags & ~(O_CREAT | O_TRUNC)) | O_CLOEXEC);
                } else {
                    errno = EACCES;
                }
            }
            const int error = errno;
            close(pinned);
            errno = error;
            return fd;
        }
        if (errno != ENOENT || (flags & O_CREAT) == 0)
            return -1;

        const int fd = confined_open(root, path, flags | O_EXCL, 0666);
        *created = fd >= 0;
        if (fd >= 0 || errno != EEXIST)
            return fd;
    }
    return -1;
}

int nt_runtime_open_guest_file_readonly(const char *input)
{
    char path[PATH_MAX];
    if (!guest_path(input, path))
        return -1;
    const char *relative = path;
    const int root = duplicate_root(&relative);
    if (root < 0)
        return -1;
    bool created;
    const int fd = open_regular(root, relative, O_RDONLY, &created);
    const int error = errno;
    close(root);
    errno = error;
    return fd;
}

int nt_runtime_read_guest_file(const char *path, size_t limit, void **data, size_t *size)
{
    *data = NULL;
    *size = 0;
    const int fd = nt_runtime_open_guest_file_readonly(path);
    if (fd < 0)
        return errno;
    struct stat info;
    int error = fstat(fd, &info) != 0 ? errno : 0;
    if (error == 0 && (info.st_size < 0 || (uintmax_t)info.st_size > limit))
        error = EFBIG;
    if (error) {
        close(fd);
        return error;
    }
    size_t length = (size_t)info.st_size;
    unsigned char *bytes = malloc(length ? length : 1);
    if (!bytes) {
        close(fd);
        return ENOMEM;
    }
    size_t done = 0;
    while (done < length) {
        ssize_t got = read(fd, bytes + done, length - done);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0) {
            error = got == 0 ? EIO : errno;
            break;
        }
        done += (size_t)got;
    }
    close(fd);
    if (error) {
        free(bytes);
        return error;
    }
    *data = bytes;
    *size = length;
    return 0;
}

static bool copy_dos_path(const char *relative, char *output, size_t capacity)
{
    const char *remainder = relative;
    size_t used = 0;
    if (strncmp(relative, "@UNC:/", 6) == 0) {
        /* Canonical UNC namespace is \\\\server\\share\\path. */
        if (capacity < 3) {
            errno = ENAMETOOLONG;
            return false;
        }
        output[used++] = '\\';
        output[used++] = '\\';
        remainder += 6;
    } else {
        const char letter = relative[1] == ':' && relative[0] >= 'D' &&
                            relative[0] <= 'Z' ? relative[0] : 'C';
        if (capacity < 4) {
            errno = ENAMETOOLONG;
            return false;
        }
        output[used++] = letter;
        output[used++] = ':';
        output[used++] = '\\';
        if (letter != 'C')
            remainder += 2 + (relative[2] == '/');
    }
    const size_t length = strlen(remainder);
    if (length >= capacity - used) {
        errno = ENAMETOOLONG;
        return false;
    }
    for (size_t i = 0; i <= length; ++i)
        output[used + i] = remainder[i] == '/' ? '\\' : remainder[i];
    return true;
}

int nt_runtime_open_guest_directory(const char *path, char *output, size_t capacity)
{
    char relative[PATH_MAX];
    if (!normalize_path(path != NULL ? path : "C:\\", relative, true))
        return -1;
    const char *resolved = relative[0] != '\0' ? relative : ".";
    const int root = duplicate_root(&resolved);
    if (root < 0)
        return -1;
    int directory = confined_open(root, resolved, O_RDONLY | O_DIRECTORY, 0);
    int error = errno;
    if (directory >= 0 && !copy_dos_path(relative, output, capacity)) {
        error = errno;
        close(directory);
        directory = -1;
    }
    close(root);
    errno = error;
    return directory;
}

bool nt_runtime_guest_directory_entry(int directory, const char *name, bool *is_directory)
{
    char relative[PATH_MAX], rooted[PATH_MAX];
    if (snprintf(rooted, sizeof(rooted), "/%s", name) >= (int)sizeof(rooted) ||
        !guest_path(rooted, relative) || strcmp(name, relative) != 0 || strchr(relative, '/') != NULL)
        return false;
    const int fd = confined_open(directory, relative, O_PATH, 0);
    if (fd < 0)
        return false;
    struct stat info;
    const bool valid = fstat(fd, &info) == 0 && (S_ISDIR(info.st_mode) || S_ISREG(info.st_mode));
    if (valid)
        *is_directory = S_ISDIR(info.st_mode);
    close(fd);
    return valid;
}

bool nt_runtime_check_guest_file(const char *path, char *output, size_t capacity, bool *exists)
{
    char relative[PATH_MAX];
    if (!guest_path(path, relative))
        return false;
    const char *resolved = relative;
    const int root = duplicate_root(&resolved);
    if (root < 0)
        return false;
    int fd = confined_open(root, resolved, O_PATH, 0);
    bool valid = false, found = false;
    if (fd >= 0) {
        struct stat info;
        valid = fstat(fd, &info) == 0 && S_ISREG(info.st_mode);
        found = valid;
        close(fd);
    } else if (errno == ENOENT) {
        char leaf[NAME_MAX + 1];
        fd = open_parent(root, resolved, leaf);
        if (fd >= 0) {
            valid = true;
            close(fd);
        }
    }
    close(root);
    if (!valid || !copy_dos_path(relative, output, capacity))
        return false;
    *exists = found;
    return true;
}

/* Persist Windows-only metadata on the actual Linux inode, never in
 * a parallel Windows filesystem. An O_PATH metadata query uses its pinned
 * /proc/self/fd reference when fgetxattr rejects O_PATH (EBADF). */
#define WIN_ATTR_XATTR "user.ntnative.winattrs"
#define WIN_BIRTH_XATTR "user.ntnative.birthtime"
enum { WIN_READONLY = 1, WIN_HIDDEN = 2, WIN_SYSTEM = 4,
       WIN_DIRECTORY = 16, WIN_ARCHIVE = 32, WIN_NORMAL = 128,
       WIN_EXTENDED = WIN_HIDDEN | WIN_SYSTEM | WIN_ARCHIVE };

static void descriptor_path(int fd, char path[64])
{
    snprintf(path, 64, "/proc/self/fd/%d", fd);
}

static ssize_t read_guest_xattr(int fd, const char *name, void *value, size_t size)
{
    ssize_t result = fgetxattr(fd, name, value, size);
    if (result < 0 && errno == EBADF) {
        char path[64];
        descriptor_path(fd, path);
        result = getxattr(path, name, value, size);
    }
    return result;
}

static int write_guest_xattr(int fd, const char *name, const void *value, size_t size)
{
    int result = fsetxattr(fd, name, value, size, 0);
    if (result < 0 && errno == EBADF) {
        char path[64];
        descriptor_path(fd, path);
        result = setxattr(path, name, value, size, 0);
    }
    return result;
}

static int clear_guest_xattr(int fd, const char *name)
{
    /* Remove by name directly. Probing the value in a fixed 8-byte buffer
     * fails with ERANGE for larger xattrs such as junction reparse records,
     * even when removal is otherwise permitted. */
    int result = fremovexattr(fd, name);
    if (result < 0 && errno == EBADF) {
        char path[64];
        descriptor_path(fd, path);
        result = removexattr(path, name);
    }
    return result == 0 || errno == ENODATA || errno == ENOTSUP ? 0 : -1;
}

static bool copy_guest_xattr(int source, int destination, const char *name,
                             size_t expected)
{
    unsigned char bytes[sizeof(uint64_t)];
    const ssize_t count = read_guest_xattr(source, name, bytes, expected);
    if (count == (ssize_t)expected)
        return write_guest_xattr(destination, name, bytes, expected) == 0;
    if (count < 0 && (errno == ENODATA || errno == ENOTSUP))
        return clear_guest_xattr(destination, name) == 0;
    if (count >= 0)
        errno = EINVAL;
    return false;
}

static uint32_t path_error(int error, bool parent)
{
    switch (error) {
    case ENOENT:
        return parent ? NT_ERROR_PATH_NOT_FOUND : NT_ERROR_FILE_NOT_FOUND;
    case ENOTDIR:
        return NT_ERROR_PATH_NOT_FOUND;
    case EACCES: case EPERM: case ELOOP: case EXDEV: case EROFS: case EISDIR:
        return NT_ERROR_ACCESS_DENIED;
    case EEXIST:
        return NT_ERROR_ALREADY_EXISTS;
    case ENOTEMPTY:
        return NT_ERROR_DIR_NOT_EMPTY;
    case EINVAL: case ENAMETOOLONG:
        return NT_ERROR_INVALID_PARAMETER;
    case ENOTSUP:
        return NT_ERROR_NOT_SUPPORTED;
    case EBADF:
        return NT_ERROR_INVALID_HANDLE;
    case EPIPE:
        return NT_ERROR_BROKEN_PIPE;
    case ENOMEM:
        return NT_ERROR_NOT_ENOUGH_MEMORY;
    case EBUSY:
        return NT_ERROR_SHARING_VIOLATION;
    default:
        return NT_ERROR_GEN_FAILURE;
    }
}

/* Windows A file entrypoints are byte strings in the process ACP (1252
 * today), not opportunistic UTF-8. Host/internal paths and W entrypoints
 * use UTF-8 and must bypass this converter. Keep the two contracts apart. */
static bool file_ansi_to_utf8(const char *source, char target[PATH_MAX])
{
    if (!source) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return false;
    }
    uint16_t wide[PATH_MAX];
    if (nt_MultiByteToWideChar(nt_GetACP(), 0, source, -1,
                                wide, PATH_MAX) == 0)
        return false;
    return nt_WideCharToMultiByte(65001, 0, wide, -1, target,
                                  PATH_MAX, NULL, NULL) != 0;
}

enum {
    FILE_READ = 1, FILE_WRITE = 2, FILE_DELETE = 4, FILE_TABLE_SIZE = 256,
    HANDLE_FLAG_INHERIT = 1, HANDLE_FLAG_PROTECT_FROM_CLOSE = 2,
    CREATE_NEW = 1, CREATE_ALWAYS = 2, OPEN_EXISTING = 3, OPEN_ALWAYS = 4,
    TRUNCATE_EXISTING = 5, FILE_ATTRIBUTE_NORMAL = 0x80,
    FILE_FLAG_OVERLAPPED = 0x40000000, FILE_FLAG_DELETE_ON_CLOSE = 0x04000000,
    FILE_FLAG_OPEN_REPARSE_POINT = 0x00200000, FILE_FLAG_BACKUP_SEMANTICS = 0x02000000
};

enum file_owner { FREE_FILE, WIN_HANDLE, CRT_DESCRIPTOR, CRT_STREAM };

struct guest_file {
    enum file_owner owner;
    uintptr_t handle;
    int fd;
    unsigned int access, share;
    /* Sidecar OFD lock. A dup shares one lease lifetime with its NT HANDLE. */
    int share_lease_fd;
    uint32_t handle_flags;
    dev_t device;
    ino_t inode;
    bool text;
    bool delete_disposition;
    bool overlapped_io;
    bool reparse_handle; /* Final symlink or directory junction metadata handle. */
    bool junction_handle; /* O_PATH directory FD, never redirected by CreateFile. */
    uintptr_t completion_port, completion_key;
    char *path;
};

static pthread_mutex_t file_lock = PTHREAD_MUTEX_INITIALIZER;
static struct guest_file files[FILE_TABLE_SIZE];
static uintptr_t next_handle = 0x24000004;
static uintptr_t standard_handles[3], initial_handles[3];

static bool same_file(const struct guest_file *file, const struct stat *info)
{
    return file->owner != FREE_FILE && file->device == info->st_dev &&
           file->inode == info->st_ino;
}

/* File-sharing leases complement the per-process table. All NT workers
 * bind the same private C: profile; each regular file's (device,inode)
 * identifies one per-user registry file. flock serializes registry edits,
 * and an OFD byte-range lock pins each live record. A crash releases the
 * OFD lock without needing PID tracking or a privileged NT service.
 *
 * The registry is only coordination between participants in this bridge.
 * It does not enforce access controls on external Linux applications.
 * Deny access to the namespace from DOS paths in normalize_path so PE
 * guests cannot accidentally overwrite its metadata through Win32.
 */
enum { SHARE_LEASE_LIMIT = 512, SHARE_LEASE_OFFSET = 4096 };
struct share_lease_record { uint32_t access, share; };
_Static_assert(sizeof(struct share_lease_record) == 8, "share lease record layout");

static int open_share_registry(const struct stat *info)
{
    pthread_mutex_lock(&root_lock);
    const int root = drive_root >= 0 ?
                     fcntl(drive_root, F_DUPFD_CLOEXEC, 3) : -1;
    pthread_mutex_unlock(&root_lock);
    if (root < 0) {
        errno = EACCES;
        return -1;
    }
    if (mkdirat(root, ":ntnative-file-leases", 0700) < 0 &&
        errno != EEXIST) {
        const int error = errno;
        close(root);
        errno = error;
        return -1;
    }
    const int directory = confined_open_raw(root, ":ntnative-file-leases",
                                             O_RDONLY | O_DIRECTORY, 0);
    if (directory < 0) {
        const int error = errno;
        close(root);
        errno = error;
        return -1;
    }
    struct stat dir_stat;
    if (fstat(directory, &dir_stat) != 0 ||
        !S_ISDIR(dir_stat.st_mode) ||
        dir_stat.st_uid != geteuid() ||
        (dir_stat.st_mode & 077u) != 0) {
        const int error = errno ? errno : EACCES;
        close(directory);
        close(root);
        errno = error;
        return -1;
    }
    char filename[64];
    const int n = snprintf(filename, sizeof(filename), "%jx-%jx",
                           (uintmax_t)info->st_dev, (uintmax_t)info->st_ino);
    if (n < 0 || (size_t)n >= sizeof(filename)) {
        close(directory);
        close(root);
        errno = ENAMETOOLONG;
        return -1;
    }
    int fd = confined_open_raw(directory, filename, O_RDWR | O_CREAT, 0600);
    if (fd < 0) {
        const int error = errno;
        close(directory);
        close(root);
        errno = error;
        return -1;
    }
    struct stat lock_stat;
    if (fstat(fd, &lock_stat) != 0 || !S_ISREG(lock_stat.st_mode) ||
        lock_stat.st_nlink != 1 || lock_stat.st_uid != geteuid() ||
        (lock_stat.st_mode & 077u) != 0) {
        const int error = errno ? errno : EACCES;
        close(fd);
        close(directory);
        close(root);
        errno = error;
        return -1;
    }
    /* The per-inode marker's filename AND the containing registry must
     * survive power failure before a delete-pending bit can be committed.
     * fsync(fd) happens when the marker is written; the two directory
     * barriers here make first-time creation of both names durable. */
    if (fsync(directory) != 0 || !wal_sync_pinned(root, true)) {
        const int error = errno;
        close(fd);
        close(directory);
        close(root);
        (void)wal_poison(error);
        return -1;
    }
    close(directory);
    close(root);
    return fd;
}

/* Deletion disposition for the private C: namespace. The record is
 * durable per inode and protected by the exact same per-inode registry
 * flock as FILE_SHARE_* leases. A pending name remains in Linux until
 * the final cooperating HANDLE drops its OFD lease; reopens through
 * CreateFile are rejected in the meantime. No privileged broker, no
 * direct chmod and no host-wide pathname authority.
 *
 * Other DOS roots need a cross-process mount identity protocol first:
 * treating a different process' D: alias as this process' D: would risk
 * unlinking an unrelated Linux file, so they deliberately retain the
 * older eager-delete contract. */
/* The runtime's canonical C: spelling omits a drive prefix entirely;
 * D:-Z: and UNC paths retain their reserved root marker. */
static bool private_c_path(const char *path)
{
    return path != NULL && *path != '\0' &&
           strncmp(path, "@UNC:/", 6) != 0 && root_boundary(path) == 0;
}

enum { SHARE_PENDING_OFFSET = 8192, SHARE_PENDING_MAGIC = 0x44504e54u };
struct share_pending_record {
    uint32_t magic, pending;
    uint64_t dev, ino;
    char path[PATH_MAX];
};

static bool read_share_pending(int gate, struct share_pending_record *record)
{
    memset(record, 0, sizeof(*record));
    ssize_t received;
    do {
        received = pread(gate, record, sizeof(*record), SHARE_PENDING_OFFSET);
    } while (received < 0 && errno == EINTR);
    if (received == 0)
        return true;
    if (received != (ssize_t)sizeof(*record) ||
        record->magic != SHARE_PENDING_MAGIC || record->pending > 1u ||
        memchr(record->path, '\0', sizeof(record->path)) == NULL) {
        errno = EIO; /* Fail closed on partially-written/private state. */
        return false;
    }
    return true;
}

static bool set_share_pending(int gate, const struct stat *file, const char *path)
{
    if (!wal_healthy())
        return false;
    struct share_pending_record record;
    if (!read_share_pending(gate, &record))
        return false;
    if (record.pending) {
        errno = EACCES;
        return false;
    }
    if (!path || strlen(path) >= sizeof(record.path)) {
        errno = EINVAL;
        return false;
    }
    /* Persist an authorized root's physical identity, not the DOS letter
     * or UNC alias. An unrelated process may map D: to another directory.
     * A pending file can only be unlinked using an equal (dev,ino) root. */
    const char *relative = path;
    const int root = duplicate_root(&relative);
    if (root < 0)
        return false;
    struct stat root_info;
    const int stat_result = fstat(root, &root_info);
    const int stat_error = errno;
    close(root);
    if (stat_result < 0) {
        errno = stat_error;
        return false;
    }
    memset(&record, 0, sizeof(record));
    record.magic = SHARE_PENDING_MAGIC;
    record.dev = (uint64_t)file->st_dev;
    record.ino = (uint64_t)file->st_ino;
    const int written_path = snprintf(record.path, sizeof(record.path),
        "@ROOT:%jx:%jx|%s", (uintmax_t)root_info.st_dev,
        (uintmax_t)root_info.st_ino, path);
    if (written_path < 0 || (size_t)written_path >= sizeof(record.path)) {
        errno = ENAMETOOLONG;
        return false;
    }
    /* Commit the fully written name and inode *before* marking pending.
     * A crash prior to the last four-byte write cannot expose an
     * incomplete path as an active disposition. */
    struct share_pending_record staged = record;
    staged.pending = 0;
    ssize_t written;
    do {
        written = pwrite(gate, &staged, sizeof(staged), SHARE_PENDING_OFFSET);
    } while (written < 0 && errno == EINTR);
    if (written != (ssize_t)sizeof(staged))
        return wal_poison(written < 0 ? errno : EIO);
    if (fsync(gate) != 0)
        return wal_poison(errno);
    const uint32_t pending = 1;
    do {
        written = pwrite(gate, &pending, sizeof(pending),
                         SHARE_PENDING_OFFSET + offsetof(struct share_pending_record, pending));
    } while (written < 0 && errno == EINTR);
    if (written != (ssize_t)sizeof(pending))
        return wal_poison(written < 0 ? errno : EIO);
    if (fsync(gate) != 0)
        return wal_poison(errno);
    return true;
}

static bool clear_share_pending(int gate)
{
    const uint32_t zero = 0;
    ssize_t written;
    do {
        written = pwrite(gate, &zero, sizeof(zero),
                         SHARE_PENDING_OFFSET + offsetof(struct share_pending_record, pending));
    } while (written < 0 && errno == EINTR);
    if (written != (ssize_t)sizeof(zero))
        return wal_poison(written < 0 ? errno : EIO);
    if (fsync(gate) != 0)
        return wal_poison(errno);
    return true;
}

static bool share_registry_has_leases(int gate, bool *active)
{
    *active = false;
    for (int i = 0; i < SHARE_LEASE_LIMIT; ++i) {
        struct flock query = {.l_type = F_WRLCK, .l_whence = SEEK_SET,
                              .l_start = SHARE_LEASE_OFFSET + i, .l_len = 1};
        if (fcntl(gate, F_OFD_GETLK, &query) < 0)
            return false;
        if (query.l_type != F_UNLCK) {
            *active = true;
            return true;
        }
    }
    return true;
}

/* Called under flock(LOCK_EX) after the final lease is closed. All
 * guest pathname traversal stays within the authorized C: descriptor.
 * The inode check prevents removal of a replacement name supplied by a
 * concurrent Linux user or a renamed/moved guest file. */
static bool finalize_share_pending_locked(int gate,
                                          const struct share_pending_record *pending)
{
    if (!wal_healthy())
        return false;
    if (!pending->pending)
        return true;
    const char *relative = pending->path;
    uintmax_t root_device = 0, root_inode = 0;
    bool volume_bound = false;
    if (strncmp(relative, "@ROOT:", 6) == 0) {
        /* Preserve old C: records while requiring all new records to bind
         * to a stable host root identity before any unlink is attempted. */
        const char *cursor = relative + 6;
        char *end;
        errno = 0;
        root_device = strtoumax(cursor, &end, 16);
        if (errno != 0 || end == cursor || *end != ':') {
            errno = EIO;
            return false;
        }
        cursor = end + 1;
        errno = 0;
        root_inode = strtoumax(cursor, &end, 16);
        if (errno != 0 || end == cursor || *end != '|' || end[1] == '\0') {
            errno = EIO;
            return false;
        }
        relative = end + 1;
        volume_bound = true;
    } else if (!private_c_path(relative)) {
        /* Legacy records may only contain old-style C: relative names. */
        errno = EIO;
        return false;
    }
    const int root = duplicate_root(&relative);
    if (root < 0)
        return false;
    if (volume_bound) {
        struct stat actual_root;
        const int valid = fstat(root, &actual_root) == 0 &&
            (uintmax_t)actual_root.st_dev == root_device &&
            (uintmax_t)actual_root.st_ino == root_inode;
        if (!valid) {
            const int failure = errno;
            close(root);
            /* Alias changed or grant revoked: fail closed. Never delete a
             * similarly named file through a different granted root. */
            errno = failure == 0 ? EACCES : failure;
            return false;
        }
    }
    char leaf[NAME_MAX + 1];
    int parent = open_parent(root, relative, leaf);
    const int opened_error = errno;
    close(root);
    if (parent < 0) {
        /* A vanished parent cannot be fsynced: we cannot prove that its
         * disappearance will survive a power interruption. Retain the
         * pending marker rather than silently authorizing a new open. */
        errno = opened_error ? opened_error : EUCLEAN;
        return false;
    }
    struct stat actual;
    if (fstatat(parent, leaf, &actual, AT_SYMLINK_NOFOLLOW) == 0) {
        if (!S_ISREG(actual.st_mode) ||
            (uint64_t)actual.st_dev != pending->dev ||
            (uint64_t)actual.st_ino != pending->ino) {
            /* Host writer bypassed the cooperative namespace and replaced
             * this spelling. We MUST NOT delete the replacement inode. The
             * old pending disposition no longer binds to this path: sync
             * the observed parent first, then release its obsolete marker.
             * Existing hardlinks to the old inode remain untouched. */
            if (!wal_sync_pinned(parent, true)) {
                const int cause = errno;
                close(parent);
                errno = cause;
                return false;
            }
            close(parent);
            return clear_share_pending(gate);
        }
        int pinned = confined_open_raw(parent, leaf, O_PATH | O_NOFOLLOW, 0);
        struct stat identity;
        char entry_key[112];
        if (pinned < 0 || fstat(pinned, &identity) != 0 ||
            identity.st_dev != actual.st_dev ||
            identity.st_ino != actual.st_ino ||
            !dos83_entry_key(parent, leaf, entry_key) ||
            clear_guest_xattr(pinned, entry_key) != 0 ||
            !wal_sync_pinned(pinned, false)) {
            const int failure = errno;
            if (pinned >= 0)
                close(pinned);
            close(parent);
            errno = failure ? failure : EUCLEAN;
            return false;
        }
        close(pinned);
        dos83_test_crash("after-pending-xattr-cleanup");
        /* Do not use the untrusted name if it changed while we synced
         * metadata; the marker is still durable and can be retried. */
        struct stat verify;
        if (fstatat(parent, leaf, &verify, AT_SYMLINK_NOFOLLOW) != 0 ||
            verify.st_dev != actual.st_dev ||
            verify.st_ino != actual.st_ino ||
            unlinkat(parent, leaf, 0) != 0) {
            const int failure = errno;
            close(parent);
            errno = failure ? failure : EUCLEAN;
            return false;
        }
        dos83_test_crash("after-pending-unlink");
    } else if (errno != ENOENT) {
        const int error = errno;
        close(parent);
        errno = error;
        return false;
    }
    /* The pending record MUST remain durable until the physical unlink
     * and the parent directory entry are synced. A failure here cannot
     * turn into a successful marker clear or new filename admission. */
    if (dos83_test_io_error("pending-parent-fsync") ||
        !wal_sync_pinned(parent, true)) {
        const int failure = errno;
        close(parent);
        (void)wal_poison(failure);
        return false;
    }
    close(parent);
    dos83_test_crash("after-pending-parent-fsync");
    const bool cleared = clear_share_pending(gate);
    if (cleared)
        dos83_test_crash("after-pending-clear");
    return cleared;
}

static bool reap_share_pending_locked(int gate)
{
    struct share_pending_record pending;
    if (!read_share_pending(gate, &pending))
        return false;
    if (!pending.pending)
        return true;
    bool active = true;
    if (!share_registry_has_leases(gate, &active))
        return false;
    return active || finalize_share_pending_locked(gate, &pending);
}

/* Scan durable C: delete-pending records BEFORE admitting new clients.
 * After SIGKILL the final owner has no live OFD lease; unlike a normal
 * open, it cannot discover a deleted inode's registry by pathname.
 * Therefore startup must iterate the trusted, private per-inode files.
 * Corruption/foreign identity fails closed and leaves the marker intact. */
static bool fs4_recover_pending_deletes(int c_root)
{
    int registry = confined_open_raw(c_root, ":ntnative-file-leases",
                                     O_RDONLY | O_DIRECTORY, 0);
    if (registry < 0)
        return errno == ENOENT;
    struct stat registry_info;
    if (fstat(registry, &registry_info) != 0 ||
        !S_ISDIR(registry_info.st_mode) ||
        registry_info.st_uid != geteuid() ||
        (registry_info.st_mode & 077u) != 0) {
        const int cause = errno ? errno : EACCES;
        close(registry);
        errno = cause;
        return false;
    }
    int iter = fcntl(registry, F_DUPFD_CLOEXEC, 0);
    DIR *dir = iter < 0 ? NULL : fdopendir(iter);
    if (!dir) {
        const int cause = errno;
        if (iter >= 0)
            close(iter);
        close(registry);
        errno = cause;
        return false;
    }
    bool ok = true;
    int failure = 0;
    for (;;) {
        errno = 0;
        const struct dirent *ent = readdir(dir);
        if (!ent) {
            if (errno) {
                ok = false;
                failure = errno;
            }
            break;
        }
        const char *dash = strchr(ent->d_name, '-');
        if (!dash || dash == ent->d_name || !dash[1])
            continue;
        char *end = NULL;
        errno = 0;
        const uintmax_t dev = strtoumax(ent->d_name, &end, 16);
        if (errno || end != dash)
            continue;
        const uintmax_t ino = strtoumax(dash + 1, &end, 16);
        if (errno || end == dash + 1 || *end)
            continue; /* Not a per-inode lease record. */
        int gate = confined_open_raw(registry, ent->d_name, O_RDWR, 0);
        struct stat gate_stat;
        if (gate < 0 || fstat(gate, &gate_stat) != 0 ||
            !S_ISREG(gate_stat.st_mode) || gate_stat.st_nlink != 1 ||
            gate_stat.st_uid != geteuid() || (gate_stat.st_mode & 077u)) {
            failure = gate < 0 ? errno : EUCLEAN;
            if (gate >= 0)
                close(gate);
            ok = false;
            break;
        }
        int locked;
        do {
            locked = flock(gate, LOCK_EX);
        } while (locked < 0 && errno == EINTR);
        struct share_pending_record pending;
        bool active = false;
        if (locked != 0 ||
            !read_share_pending(gate, &pending) ||
            (pending.pending && ((uintmax_t)pending.dev != dev ||
                                 (uintmax_t)pending.ino != ino)) ||
            (pending.pending && !share_registry_has_leases(gate, &active)) ||
            (pending.pending && !active &&
             !finalize_share_pending_locked(gate, &pending))) {
            failure = errno ? errno : EUCLEAN;
            ok = false;
        }
        close(gate);
        if (!ok)
            break;
    }
    closedir(dir);
    close(registry);
    if (!ok)
        errno = failure ? failure : EUCLEAN;
    return ok;
}

/* Obtain a fresh open description of an existing lease registry. dup()
 * would share its OFD lock with the handle; an independent description
 * is essential to observe that lock when deciding whether to reap. */
static int reopen_share_gate(int lease)
{
    if (lease < 0) {
        errno = EBADF;
        return -1;
    }
    char proc_path[64];
    snprintf(proc_path, sizeof(proc_path), "/proc/self/fd/%d", lease);
    return open(proc_path, O_RDWR | O_CLOEXEC);
}

static void release_share_lease(int *lease)
{
    if (*lease <= 0)
        return;
    int gate = reopen_share_gate(*lease);
    if (gate < 0) {
        close(*lease);
        *lease = 0;
        return;
    }
    int locked;
    do {
        locked = flock(gate, LOCK_EX);
    } while (locked < 0 && errno == EINTR);
    close(*lease);
    *lease = 0;
    if (locked == 0) {
        /* A failed final unlink is retained as pending, never retried
         * against an unchecked inode. The next cooperating access will
         * attempt safe reaping again if no handles remain. */
        (void)reap_share_pending_locked(gate);
        (void)flock(gate, LOCK_UN);
    }
    close(gate);
}

static int acquire_share_registry_lease(const struct stat *info,
                                        uint32_t access, uint32_t share)
{
    const int gate = open_share_registry(info);
    if (gate < 0)
        return -1;
    int error = 0, lease = -1;
    while (flock(gate, LOCK_EX) < 0) {
        if (errno == EINTR)
            continue;
        error = errno;
        break;
    }
    struct share_pending_record pending;
    if (error == 0 && !read_share_pending(gate, &pending))
        error = errno;
    if (error == 0 && pending.pending) {
        /* A crashed final holder may leave a durable disposition.
         * Reap it only after proving that every OFD lease is gone.
         * The current open attempt never receives a stale inode. */
        if (!reap_share_pending_locked(gate))
            error = errno;
        else
            error = EACCES;
    }
    int free_slot = -1;
    for (int i = 0; error == 0 && i < SHARE_LEASE_LIMIT; ++i) {
        struct flock query = {
            .l_type = F_WRLCK, .l_whence = SEEK_SET,
            .l_start = SHARE_LEASE_OFFSET + i, .l_len = 1
        };
        if (fcntl(gate, F_OFD_GETLK, &query) < 0) {
            error = errno;
            break;
        }
        if (query.l_type == F_UNLCK) {
            if (free_slot < 0)
                free_slot = i;
            continue;
        }
        struct share_lease_record record;
        const ssize_t count = pread(gate, &record, sizeof(record),
                                    (off_t)i * sizeof(record));
        if (count != sizeof(record)) {
            error = EIO;
            break;
        }
        if ((access & ~record.share) != 0 || (record.access & ~share) != 0) {
            error = EBUSY;
            break;
        }
    }
    if (error == 0 && free_slot < 0)
        error = ENOSPC;
    if (error == 0) {
        char file_path[64];
        snprintf(file_path, sizeof(file_path), "/proc/self/fd/%d", gate);
        lease = open(file_path, O_RDWR | O_CLOEXEC);
        if (lease < 0)
            error = errno;
        struct flock hold = {
            .l_type = F_WRLCK, .l_whence = SEEK_SET,
            .l_start = SHARE_LEASE_OFFSET + free_slot, .l_len = 1
        };
        if (!error && fcntl(lease, F_OFD_SETLK, &hold) < 0)
            error = errno;
        const struct share_lease_record record = {access, share};
        if (!error && pwrite(gate, &record, sizeof(record),
                             (off_t)free_slot * sizeof(record)) != sizeof(record))
            error = errno ? errno : EIO;
    }
    if (flock(gate, LOCK_UN) < 0 && error == 0)
        error = errno;
    close(gate);
    if (error != 0) {
        if (lease >= 0)
            close(lease);
        errno = error;
        return -1;
    }
    return lease;
}

static bool acquire_open_delete_lease(int fd, unsigned int share);

/* FUSE's opt-in NT-compatible inode bridge. Reuse the same on-disk OFD
 * registry as CreateFileW instead of inventing a POSIX-only lock table.
 * A missing marker is not an error; unreadable/malformed metadata is. */
int nt_runtime_nt_file_marker(int fd)
{
    char marker[2];
    ssize_t length = fgetxattr(fd, NT_FS_COMPAT_MARKER, marker, sizeof(marker));
    if (length < 0) {
        if (errno == ENODATA || errno == ENOTSUP)
            return 0;
        /* A marker longer than two bytes produces ERANGE from fgetxattr.
         * Treat this as malformed metadata, never an unmarked file. */
        if (errno == ERANGE)
            errno = EINVAL;
        return -1;
    }
    if (length != 1 || marker[0] != '1') {
        errno = EINVAL;
        return -1;
    }
    return 1;
}

int nt_runtime_acquire_linux_nt_lease(int fd, uint32_t access, uint32_t share)
{
    if ((access | share) & ~NT_FS_SHARE_ALL) {
        errno = EINVAL;
        return -1;
    }
    struct stat info;
    if (fstat(fd, &info) != 0)
        return -1;
    if (!S_ISREG(info.st_mode)) {
        errno = EINVAL;
        return -1;
    }
    /* The transient flock serializes an open against NT deletion; the
     * durable OFD lease models the lifetime of the Linux open handle. */
    if (!acquire_open_delete_lease(fd, share))
        return -1;
    return acquire_share_registry_lease(&info, access, share);
}

void nt_runtime_release_linux_nt_lease(int *lease)
{
    if (lease)
        release_share_lease(lease);
}

/* Windows permits rename/unlink of an open file only when every existing
 * handle explicitly grants FILE_SHARE_DELETE. Native Linux keeps its inode
 * alive until the final descriptor is closed. A full NT delete-pending
 * namespace broker is still outside this subsystem's current scope. */
static bool file_blocks_delete(const struct stat *info)
{
    for (size_t i = 0; i < FILE_TABLE_SIZE; ++i) {
        if (same_file(&files[i], info) && (files[i].share & FILE_DELETE) == 0)
            return true;
    }
    return false;
}

/* Each NT file HANDLE without FILE_SHARE_DELETE holds a Linux shared flock
 * on the real inode. A separate fd obtained for DeleteFile/MoveFileEx takes
 * an exclusive flock. Kernel lifetime tracking works across unrelated
 * sandboxed PE processes, fork/exec, and duplicated/inherited file FDs;
 * closing the final reference releases the lease even after a crash.
 *
 * All participating opens take the shared lock first, including opens that
 * allow delete, so a concurrent in-progress unlink cannot be bypassed.
 * Those allowing delete immediately unlock: Windows permits deleting an
 * inode while such handles remain valid. This does NOT implement the other
 * FILE_SHARE_READ/WRITE modes or Windows delete-pending name visibility.
 * Host Linux writers not using this protocol remain outside its scope. */
static bool acquire_open_delete_lease(int fd, unsigned int share)
{
    if (flock(fd, LOCK_SH | LOCK_NB) < 0) {
        if (errno == EWOULDBLOCK || errno == EAGAIN)
            errno = EBUSY;
        return false;
    }
    if ((share & FILE_DELETE) != 0 && flock(fd, LOCK_UN) < 0)
        return false;
    return true;
}

/* Open a distinct description rather than dup() of an existing HANDLE:
 * flock locks are per open-file description, so dup would bypass conflicts.
 * Revalidate the inode while the exclusive lock is held. Never follow
 * symlinks or cross an ungranted mount in order to obtain the guard.
 *
 * Linux does not allow flock() on O_PATH. Removal of an unreadable AND
 * unwritable inode may therefore fail conservatively with EACCES even if
 * its parent directory is writable; the broker-based NT ACL contract is
 * still pending. */
static int lock_delete_target(int parent, const char *leaf, const struct stat *expected)
{
    const int mode = S_ISDIR(expected->st_mode) ? O_RDONLY | O_DIRECTORY :
                     S_ISREG(expected->st_mode) ? O_RDONLY : -1;
    if (mode < 0) {
        errno = EACCES;
        return -1;
    }
    int fd = confined_open_raw(parent, leaf, mode | O_NONBLOCK, 0);
    if (fd < 0 && errno == EACCES && S_ISREG(expected->st_mode))
        fd = confined_open_raw(parent, leaf, O_WRONLY | O_NONBLOCK, 0);
    if (fd < 0)
        return -1;
    int error = 0;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0)
        error = errno == EWOULDBLOCK || errno == EAGAIN ? EBUSY : errno;
    struct stat current;
    if (error == 0 && fstatat(parent, leaf, &current, AT_SYMLINK_NOFOLLOW) != 0)
        error = errno;
    if (error == 0 &&
        (current.st_dev != expected->st_dev || current.st_ino != expected->st_ino))
        error = EBUSY;
    if (error != 0) {
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

/* Existing file handles continue to reference their Linux inode after a
 * rename. Their reported Windows pathname must also follow the move,
 * including files inside a directory being renamed. Prepare every string
 * before the syscall so allocation failure cannot leave stale paths. */
static bool guest_path_prefix(const char *path, const char *prefix)
{
    return case_prefix(path, prefix, NULL);
}

static bool prepare_renamed_paths(const char *from, const char *to,
                                  char *updated[FILE_TABLE_SIZE])
{
    const size_t to_length = strlen(to);
    for (size_t i = 0; i < FILE_TABLE_SIZE; ++i) {
        const char *old = files[i].path;
        size_t matched = 0;
        if (files[i].owner == FREE_FILE || !old || !case_prefix(old, from, &matched))
            continue;
        const size_t suffix = strlen(old + matched);
        if (to_length + suffix >= PATH_MAX) {
            errno = ENAMETOOLONG;
            return false;
        }
        updated[i] = malloc(to_length + suffix + 1);
        if (!updated[i])
            return false;
        memcpy(updated[i], to, to_length);
        memcpy(updated[i] + to_length, old + matched, suffix + 1);
    }
    return true;
}

static void finish_renamed_paths(char *updated[FILE_TABLE_SIZE], bool committed)
{
    for (size_t i = 0; i < FILE_TABLE_SIZE; ++i) {
        if (!updated[i])
            continue;
        if (committed) {
            free(files[i].path);
            files[i].path = updated[i];
        } else {
            free(updated[i]);
        }
    }
}

static struct guest_file *new_file(void)
{
    for (size_t i = 0; i < FILE_TABLE_SIZE; ++i) {
        if (files[i].owner == FREE_FILE)
            return &files[i];
    }
    errno = ENOMEM;
    return NULL;
}

static struct guest_file *find_handle(uintptr_t handle)
{
    for (size_t i = 0; i < FILE_TABLE_SIZE; ++i) {
        if (files[i].owner == WIN_HANDLE && files[i].handle == handle)
            return &files[i];
    }
    return NULL;
}

uintptr_t nt_runtime_fs4_adopt_preleased_file(int fd,int lease,
                const char *dos_path,uint32_t desired,uint32_t share)
{
    if (fd<0 || lease<0 || !dos_path ||
        strncmp(dos_path,"C:/",3)!=0 ||
        (desired & ~(UINT32_C(0xc0010000)))!=0 ||
        (share & ~7u)!=0) {
        errno=EINVAL;
        return UINTPTR_MAX;
    }
    struct stat inode={0};
    if (fstat(fd,&inode)!=0 || !S_ISREG(inode.st_mode)) {
        errno=EINVAL;
        return UINTPTR_MAX;
    }
    char normalized[PATH_MAX];
    if (!guest_path(dos_path,normalized) ||
        !private_c_path(normalized)) {
        errno=EACCES;
        return UINTPTR_MAX;
    }
    char *owned=strdup(normalized);
    if (!owned) {errno=ENOMEM;return UINTPTR_MAX;}
    pthread_mutex_lock(&file_lock);
    struct guest_file *slot=new_file();
    uintptr_t result=UINTPTR_MAX;
    if (slot && next_handle<=UINTPTR_MAX-16) {
        result=next_handle;
        next_handle+=16;
        *slot=(struct guest_file){
            .owner=WIN_HANDLE,.handle=result,.fd=fd,
            .access=((desired&UINT32_C(0x80000000)) ? FILE_READ : 0u) |
                    ((desired&UINT32_C(0x40000000)) ? FILE_WRITE : 0u) |
                    ((desired&UINT32_C(0x00010000)) ? FILE_DELETE : 0u),
            .share=share,.share_lease_fd=lease,
            .device=inode.st_dev,.inode=inode.st_ino,.path=owned
        };
        owned=NULL; /* fd and lease transferred only after success */
    }
    pthread_mutex_unlock(&file_lock);
    free(owned);
    if (result==UINTPTR_MAX) errno=ENOMEM;
    return result;
}

int nt_runtime_fs4_pin_security_handle(uintptr_t handle,
                                       char *path,size_t capacity)
{
    if (!path || capacity<4) {errno=EINVAL;return -1;}
    pthread_mutex_lock(&file_lock);
    const struct guest_file *file=find_handle(handle);
    int fd=-1;
    int error=0;
    if (!file || !file->path || file->reparse_handle) {
        error=EBADF;
    } else {
        const size_t n=strnlen(file->path,capacity);
        if (n>=capacity)
            error=ENAMETOOLONG;
        else {
            memcpy(path,file->path,n+1);
            fd=fcntl(file->fd,F_DUPFD_CLOEXEC,3);
            if (fd<0)
                error=errno;
        }
    }
    pthread_mutex_unlock(&file_lock);
    if (error) errno=error;
    return fd;
}

/* A user-mode completion port is a per-process queue, never a Linux root
 * capability or a handle to an arbitrary host process. This initial API
 * covers file OVERLAPPED completions and manually posted packets. */
enum { IOCP_PORT_LIMIT = 16, IOCP_PACKETS = 256 };
struct iocp_packet {
    uint32_t bytes, status;
    uintptr_t key;
    struct nt_overlapped *overlap;
};
struct iocp_port {
    bool active;
    uintptr_t handle;
    size_t head, count;
    struct iocp_packet packets[IOCP_PACKETS];
};
static struct iocp_port iocp_ports[IOCP_PORT_LIMIT];
static uintptr_t next_iocp_handle = UINT32_C(0x66000004);
static pthread_mutex_t iocp_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t iocp_changed = PTHREAD_COND_INITIALIZER;

/* Caller holds iocp_lock. */
static struct iocp_port *find_iocp_port(uintptr_t handle)
{
    for (size_t i = 0; i < IOCP_PORT_LIMIT; ++i)
        if (iocp_ports[i].active && iocp_ports[i].handle == handle)
            return &iocp_ports[i];
    return NULL;
}

static uintptr_t create_iocp_port(void)
{
    uintptr_t result = 0;
    pthread_mutex_lock(&iocp_lock);
    for (size_t i = 0; i < IOCP_PORT_LIMIT && !result; ++i)
        if (!iocp_ports[i].active && next_iocp_handle <= UINTPTR_MAX - 16) {
            struct iocp_port *port = &iocp_ports[i];
            port->active = true;
            port->handle = next_iocp_handle;
            port->head = port->count = 0;
            result = next_iocp_handle;
            next_iocp_handle += 16;
        }
    pthread_mutex_unlock(&iocp_lock);
    if (!result)
        nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
    return result;
}

static bool close_iocp_port(uintptr_t handle)
{
    pthread_mutex_lock(&iocp_lock);
    struct iocp_port *port = find_iocp_port(handle);
    const bool found = port != NULL;
    if (found) {
        port->active = false;
        port->count = 0;
        pthread_cond_broadcast(&iocp_changed);
    }
    pthread_mutex_unlock(&iocp_lock);
    return found;
}

static size_t active_iocp_count(void)
{
    size_t result = 0;
    pthread_mutex_lock(&iocp_lock);
    for (size_t i = 0; i < IOCP_PORT_LIMIT; ++i)
        if (iocp_ports[i].active)
            ++result;
    pthread_mutex_unlock(&iocp_lock);
    return result;
}

static bool post_iocp_packet(uintptr_t port_handle, uint32_t bytes,
                             uintptr_t key, struct nt_overlapped *overlap,
                             uint32_t status)
{
    if (!port_handle)
        return true;
    pthread_mutex_lock(&iocp_lock);
    struct iocp_port *port = find_iocp_port(port_handle);
    bool success = port != NULL && port->count < IOCP_PACKETS;
    if (success) {
        const size_t index = (port->head + port->count) % IOCP_PACKETS;
        port->packets[index] = (struct iocp_packet) {
            .bytes = bytes, .key = key, .overlap = overlap, .status = status
        };
        ++port->count;
        pthread_cond_broadcast(&iocp_changed);
    }
    pthread_mutex_unlock(&iocp_lock);
    if (!success)
        errno = port == NULL ? EBADF : ENOSPC;
    return success;
}

uintptr_t NT_MS_ABI nt_CreateIoCompletionPort(uintptr_t file, uintptr_t existing,
                                               uintptr_t completion_key, uint32_t concurrency)
{
    (void)concurrency; /* Native host scheduling, not Windows IOCP throttling. */
    if (file == UINTPTR_MAX) {
        if (existing) {
            nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
            return 0;
        }
        return create_iocp_port();
    }
    if (file == 0) {
        nt_SetLastError(NT_ERROR_INVALID_HANDLE);
        return 0;
    }
    const bool created = existing == 0;
    const uintptr_t port = created ? create_iocp_port() : existing;
    if (!port)
        return 0;

    if (nt_fs4_remote_handle(file)) {
        pthread_mutex_lock(&iocp_lock);
        const bool port_valid=find_iocp_port(port)!=NULL;
        pthread_mutex_unlock(&iocp_lock);
        const bool accepted=port_valid &&
            nt_fs4_remote_associate_iocp(file,port,completion_key);
        if (!accepted) {
            if (created)
                (void)close_iocp_port(port);
            if (!port_valid)
                nt_SetLastError(NT_ERROR_INVALID_HANDLE);
            return 0;
        }
        return port;
    }
    pthread_mutex_lock(&file_lock);
    pthread_mutex_lock(&iocp_lock);
    struct guest_file *entry = find_handle(file);
    const bool port_valid = find_iocp_port(port) != NULL;
    const bool suitable = entry && entry->overlapped_io;
    const bool already_associated = suitable && entry->completion_port != 0;
    if (port_valid && suitable && !already_associated) {
        entry->completion_port = port;
        entry->completion_key = completion_key;
    }
    pthread_mutex_unlock(&iocp_lock);
    pthread_mutex_unlock(&file_lock);
    if (!port_valid || !suitable || already_associated) {
        if (created)
            (void)close_iocp_port(port);
        nt_SetLastError(!port_valid || !entry ? NT_ERROR_INVALID_HANDLE :
                        !suitable ? NT_ERROR_NOT_SUPPORTED : NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    return port;
}

int32_t NT_MS_ABI nt_PostQueuedCompletionStatus(uintptr_t port, uint32_t bytes,
                                                uintptr_t completion_key,
                                                struct nt_overlapped *overlap)
{
    if (port == 0) {
        nt_SetLastError(NT_ERROR_INVALID_HANDLE);
        return 0;
    }
    if (!post_iocp_packet(port, bytes, completion_key, overlap, NT_ERROR_SUCCESS)) {
        nt_SetLastError(errno == ENOSPC ? NT_ERROR_NOT_ENOUGH_MEMORY : NT_ERROR_INVALID_HANDLE);
        return 0;
    }
    return 1;
}

int32_t NT_MS_ABI nt_GetQueuedCompletionStatus(uintptr_t port_handle, uint32_t *bytes,
                                               uintptr_t *completion_key,
                                               struct nt_overlapped **overlap,
                                               uint32_t milliseconds)
{
    if (!bytes || !completion_key || !overlap) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    *overlap = NULL;
    struct timespec until = {0};
    const bool timed = milliseconds != 0 && milliseconds != UINT32_MAX;
    if (timed) {
        if (syscall(SYS_clock_gettime, CLOCK_REALTIME, &until) != 0) {
            nt_SetLastError(NT_ERROR_GEN_FAILURE);
            return 0;
        }
        until.tv_sec += (time_t)(milliseconds / 1000);
        until.tv_nsec += (long)(milliseconds % 1000) * 1000000L;
        if (until.tv_nsec >= 1000000000L) {
            until.tv_nsec -= 1000000000L;
            ++until.tv_sec;
        }
    }
    pthread_mutex_lock(&iocp_lock);
    struct iocp_port *port = find_iocp_port(port_handle);
    if (!port) {
        pthread_mutex_unlock(&iocp_lock);
        nt_SetLastError(NT_ERROR_INVALID_HANDLE);
        return 0;
    }
    int wait_error = 0;
    while (port->active && port->handle == port_handle &&
           port->count == 0 && milliseconds != 0) {
        wait_error = timed ? pthread_cond_timedwait(&iocp_changed, &iocp_lock,
                                                     &until) :
                             pthread_cond_wait(&iocp_changed, &iocp_lock);
        if (wait_error != 0)
            break;
    }
    if (!port->active || port->handle != port_handle) {
        pthread_mutex_unlock(&iocp_lock);
        nt_SetLastError(NT_ERROR_ABANDONED_WAIT_0);
        return 0;
    }
    if (port->count == 0) {
        pthread_mutex_unlock(&iocp_lock);
        nt_SetLastError(wait_error != 0 && wait_error != ETIMEDOUT ?
                        NT_ERROR_GEN_FAILURE : NT_ERROR_WAIT_TIMEOUT);
        return 0;
    }
    struct iocp_packet packet = port->packets[port->head];
    port->head = (port->head + 1) % IOCP_PACKETS;
    --port->count;
    pthread_mutex_unlock(&iocp_lock);
    *bytes = packet.bytes;
    *completion_key = packet.key;
    *overlap = packet.overlap;
    if (packet.status != NT_ERROR_SUCCESS) {
        nt_SetLastError(packet.status);
        return 0;
    }
    return 1;
}

/* GetQueuedCompletionStatusEx consumes consecutive packets in FIFO order.
 * OVERLAPPED_ENTRY.Internal is an NTSTATUS (not Win32 GetLastError).
 * Only a documented subset of NTSTATUS mappings is available in this
 * user-mode runtime; never report a failed request as STATUS_SUCCESS. */
static uintptr_t iocp_packet_ntstatus(uint32_t status)
{
    switch (status) {
    case NT_ERROR_SUCCESS: return 0;
    case NT_ERROR_OPERATION_ABORTED: return UINT32_C(0xc0000120); /* STATUS_CANCELLED */
    case NT_ERROR_ACCESS_DENIED: return UINT32_C(0xc0000022);
    case NT_ERROR_LOCK_VIOLATION: return UINT32_C(0xc0000054);
    case NT_ERROR_INVALID_PARAMETER: return UINT32_C(0xc000000d);
    case NT_ERROR_FILE_NOT_FOUND: return UINT32_C(0xc0000034);
    case NT_ERROR_PATH_NOT_FOUND: return UINT32_C(0xc000003a);
    default: return UINT32_C(0xc0000001); /* STATUS_UNSUCCESSFUL */
    }
}

int32_t NT_MS_ABI nt_GetQueuedCompletionStatusEx(uintptr_t port_handle,
                                                 struct nt_overlapped_entry *entries,
                                                 uint32_t capacity, uint32_t *removed,
                                                 uint32_t milliseconds, int32_t alertable)
{
    if (entries == NULL || removed == NULL || capacity == 0) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    *removed = 0;
    /* The runtime does not implement alertable NT APC delivery, so it
     * must reject, not silently ignore, an alertable wait. */
    if (alertable) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }

    struct timespec until = {0};
    const bool timed = milliseconds != 0 && milliseconds != UINT32_MAX;
    if (timed) {
        if (syscall(SYS_clock_gettime, CLOCK_REALTIME, &until) != 0) {
            nt_SetLastError(NT_ERROR_GEN_FAILURE);
            return 0;
        }
        until.tv_sec += (time_t)(milliseconds / 1000);
        until.tv_nsec += (long)(milliseconds % 1000) * 1000000L;
        if (until.tv_nsec >= 1000000000L) {
            until.tv_nsec -= 1000000000L;
            ++until.tv_sec;
        }
    }
    pthread_mutex_lock(&iocp_lock);
    struct iocp_port *port = find_iocp_port(port_handle);
    if (port == NULL) {
        pthread_mutex_unlock(&iocp_lock);
        nt_SetLastError(NT_ERROR_INVALID_HANDLE);
        return 0;
    }
    int waited = 0;
    while (port->active && port->handle == port_handle &&
           port->count == 0 && milliseconds != 0) {
        waited = timed ? pthread_cond_timedwait(&iocp_changed, &iocp_lock, &until) :
                         pthread_cond_wait(&iocp_changed, &iocp_lock);
        if (waited != 0)
            break;
    }
    if (!port->active || port->handle != port_handle) {
        pthread_mutex_unlock(&iocp_lock);
        nt_SetLastError(NT_ERROR_ABANDONED_WAIT_0);
        return 0;
    }
    if (port->count == 0) {
        pthread_mutex_unlock(&iocp_lock);
        nt_SetLastError(waited != 0 && waited != ETIMEDOUT ?
                        NT_ERROR_GEN_FAILURE : NT_ERROR_WAIT_TIMEOUT);
        return 0;
    }
    const size_t take = capacity < port->count ? capacity : port->count;
    for (size_t i = 0; i < take; ++i) {
        const struct iocp_packet packet = port->packets[(port->head + i) % IOCP_PACKETS];
        entries[i] = (struct nt_overlapped_entry) {
            .completion_key = packet.key, .overlap = packet.overlap,
            .internal = iocp_packet_ntstatus(packet.status), .bytes = packet.bytes
        };
    }
    port->head = (port->head + take) % IOCP_PACKETS;
    port->count -= take;
    pthread_mutex_unlock(&iocp_lock);
    *removed = (uint32_t)take;
    return 1;
}

static int open_shared(struct guest_file *slot, int parent, const char *path,
                       int flags, unsigned int access, unsigned int share, bool *created)
{
    const int fd = open_regular(parent, path, flags & ~O_TRUNC, created);
    if (fd < 0)
        return -1;
    struct stat info;
    int error = fstat(fd, &info) != 0 ? errno : 0;
    for (size_t i = 0; error == 0 && i < FILE_TABLE_SIZE; ++i) {
        const struct guest_file *other = &files[i];
        if (same_file(other, &info) && ((access & ~other->share) != 0 ||
                                      (other->access & ~share) != 0))
            error = EBUSY;
    }
    if (error == 0 && !acquire_open_delete_lease(fd, share))
        error = errno;
    int share_lease = -1;
    if (error == 0) {
        share_lease = acquire_share_registry_lease(&info, access, share);
        if (share_lease < 0)
            error = errno;
    }
    /* The host may unlink/replace an entry between open() and the
     * registry admission. Never hand an unlinked or replaced inode
     * back to the guest as a successful new CreateFile. */
    struct stat current;
    char verified_leaf[NAME_MAX + 1];
    if (error == 0) {
        /* open_shared also serves CRT fopen of nested paths, so verify
         * the complete case-insensitive directory walk, not just a
         * single root-level leaf. */
        const int verified_parent = open_parent(parent, path, verified_leaf);
        if (verified_parent < 0) {
            error = errno;
        } else {
            if (fstatat(verified_parent, verified_leaf, &current, AT_SYMLINK_NOFOLLOW) != 0)
                error = errno;
            else if (current.st_dev != info.st_dev || current.st_ino != info.st_ino)
                error = EBUSY;
            close(verified_parent);
        }
    }
    if (error != 0) {
        if (share_lease >= 0)
            release_share_lease(&share_lease);
        close(fd);
        errno = error;
        return -1;
    }
    *slot = (struct guest_file){.fd = fd, .access = access, .share = share,
                               .share_lease_fd = share_lease,
                               .device = info.st_dev, .inode = info.st_ino};
    return fd;
}

struct security_attributes {
    uint32_t size;
    const void *descriptor;
    int32_t inherit;
};

_Static_assert(sizeof(struct security_attributes) == 24, "SECURITY_ATTRIBUTES layout");

static uintptr_t create_file_common(const char *input, uint32_t desired,
                                    uint32_t share, const void *security,
                                    uint32_t disposition, uint32_t flags,
                                    uintptr_t template_file)
{
    const uint32_t generic_read = UINT32_C(0x80000000), generic_write = UINT32_C(0x40000000);
    const struct security_attributes *attributes = security;
    if (disposition != OPEN_EXISTING && !wal_healthy()) {
        nt_SetLastError(NT_ERROR_ACCESS_DENIED);
        return UINTPTR_MAX;
    }
    const bool read_access = (desired & generic_read) != 0, write_access = (desired & generic_write) != 0;
    if (disposition < CREATE_NEW || disposition > TRUNCATE_EXISTING ||
        (attributes != NULL && attributes->size != sizeof(*attributes))) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return UINTPTR_MAX;
    }
    if ((desired & ~(generic_read | generic_write |
                     UINT32_C(0x000f0000))) != 0 ||
        (desired == 0 && disposition != OPEN_EXISTING) ||
        (share & ~(FILE_READ | FILE_WRITE | FILE_DELETE)) != 0 ||
        (flags & ~(FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED |
                   FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OPEN_REPARSE_POINT |
                   FILE_FLAG_BACKUP_SEMANTICS)) != 0 ||
        ((flags & FILE_FLAG_BACKUP_SEMANTICS) != 0 &&
         (flags & FILE_FLAG_OPEN_REPARSE_POINT) == 0) ||
        template_file != 0 || (attributes != NULL && attributes->descriptor != NULL)) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return UINTPTR_MAX;
    }
    if ((flags & FILE_FLAG_DELETE_ON_CLOSE) != 0 &&
        (desired & UINT32_C(0x00010000)) == 0) {
        /* Do not request a guest deletion disposition without explicit
         * NT DELETE access on the same object. */
        nt_SetLastError(NT_ERROR_ACCESS_DENIED);
        return UINTPTR_MAX;
    }
    const bool truncate = disposition == CREATE_ALWAYS || disposition == TRUNCATE_EXISTING;
    if (truncate && !write_access) {
        nt_SetLastError(NT_ERROR_ACCESS_DENIED);
        return UINTPTR_MAX;
    }
    char path[PATH_MAX];
    if (!guest_path(input, path)) {
        nt_SetLastError(path_error(errno, true));
        return UINTPTR_MAX;
    }
    if ((desired & UINT32_C(0x000e0000)) && !nt_fs4_remote_mode()) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return UINTPTR_MAX; /* no unauthenticated local ACL bypass */
    }
    /* In PE service mode, the HANDLE never opens the Linux backing here.
     * The dedicated-UID Win32 broker owns its real FD and share leases. */
    if (nt_fs4_remote_mode()) {
        if ((flags & (FILE_FLAG_OPEN_REPARSE_POINT |
                      FILE_FLAG_BACKUP_SEMANTICS)) != 0 ||
            (attributes != NULL && attributes->inherit)) {
            nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
            return UINTPTR_MAX;
        }
        return nt_fs4_remote_open(path, desired, share, disposition, flags);
    }
    const char *resolved = path;
    const int root = duplicate_root(&resolved);
    if (root < 0) {
        nt_SetLastError(path_error(errno, true));
        return UINTPTR_MAX;
    }
    if (disposition != OPEN_EXISTING && !wal_namespace_ready(root)) {
        const int cause = errno;
        close(root);
        nt_SetLastError(path_error(cause ? cause : EUCLEAN, true));
        return UINTPTR_MAX;
    }
    char leaf[NAME_MAX + 1];
    const int parent = open_parent(root, resolved, leaf);
    const int parent_error = errno;
    close(root);
    if (parent < 0) {
        nt_SetLastError(path_error(parent_error, true));
        return UINTPTR_MAX;
    }

    char *saved_path = strdup(path);
    if (saved_path == NULL) {
        close(parent);
        nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
        return UINTPTR_MAX;
    }
    /* OPEN_REPARSE_POINT is deliberately a metadata-only entrypoint for a
     * final Linux symlink. Intermediate components remain forbidden by
     * open_parent/openat2. This handle cannot read, write or follow target
     * data and does not imply Windows reparse ACL, share or junction support. */
    if ((flags & FILE_FLAG_OPEN_REPARSE_POINT) != 0) {
        struct stat link_info;
        if (fstatat(parent, leaf, &link_info, AT_SYMLINK_NOFOLLOW) == 0 &&
            S_ISLNK(link_info.st_mode)) {
            if (desired != 0 || disposition != OPEN_EXISTING ||
                (flags & (FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OVERLAPPED)) != 0) {
                close(parent);
                free(saved_path);
                nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
                return UINTPTR_MAX;
            }
            const int symlink_fd = confined_open_raw(parent, leaf, O_PATH | O_NOFOLLOW, 0);
            const int open_error = errno;
            close(parent);
            if (symlink_fd < 0) {
                free(saved_path);
                nt_SetLastError(path_error(open_error, false));
                return UINTPTR_MAX;
            }
            struct stat pinned;
            if (fstat(symlink_fd, &pinned) != 0 || !S_ISLNK(pinned.st_mode)) {
                close(symlink_fd);
                free(saved_path);
                nt_SetLastError(NT_ERROR_ACCESS_DENIED);
                return UINTPTR_MAX;
            }
            uintptr_t link_handle = UINTPTR_MAX;
            pthread_mutex_lock(&file_lock);
            struct guest_file *link_slot = new_file();
            if (link_slot != NULL && next_handle <= UINTPTR_MAX - 16) {
                link_handle = next_handle;
                next_handle += 16;
                *link_slot = (struct guest_file){
                    .owner = WIN_HANDLE, .handle = link_handle, .fd = symlink_fd,
                    .share_lease_fd = -1, .share = share,
                    .device = pinned.st_dev, .inode = pinned.st_ino,
                    .handle_flags = attributes && attributes->inherit ?
                                    HANDLE_FLAG_INHERIT : 0,
                    .reparse_handle = true, .path = saved_path
                };
                saved_path = NULL;
            }
            pthread_mutex_unlock(&file_lock);
            free(saved_path);
            if (link_handle == UINTPTR_MAX) {
                close(symlink_fd);
                nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
            }
            return link_handle;
        }
    }

    if ((flags & (FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS)) ==
        (FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS)) {
        if (disposition != OPEN_EXISTING || read_access ||
            (flags & (FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OVERLAPPED)) != 0) {
            close(parent);
            free(saved_path);
            nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
            return UINTPTR_MAX;
        }
        /* Physical directory metadata HANDLE, not a handle to the redirected
         * junction target. Writes are limited to the xattr owned by Linux. */
        const int dirfd = confined_open_raw(parent, leaf,
                                            O_PATH | O_NOFOLLOW | O_DIRECTORY, 0);
        const int open_error = errno;
        close(parent);
        if (dirfd < 0) {
            free(saved_path);
            nt_SetLastError(path_error(open_error, false));
            return UINTPTR_MAX;
        }
        struct stat pinned;
        if (fstat(dirfd, &pinned) != 0 || !S_ISDIR(pinned.st_mode)) {
            close(dirfd);
            free(saved_path);
            nt_SetLastError(NT_ERROR_ACCESS_DENIED);
            return UINTPTR_MAX;
        }
        uintptr_t meta_handle = UINTPTR_MAX;
        pthread_mutex_lock(&file_lock);
        struct guest_file *slot = new_file();
        if (slot != NULL && next_handle <= UINTPTR_MAX - 16) {
            meta_handle = next_handle;
            next_handle += 16;
            *slot = (struct guest_file){
                .owner = WIN_HANDLE, .handle = meta_handle,
                .fd = dirfd, .share_lease_fd = -1, .share = share,
                .access = write_access ? FILE_WRITE : 0,
                .device = pinned.st_dev, .inode = pinned.st_ino,
                .handle_flags = attributes && attributes->inherit ?
                                HANDLE_FLAG_INHERIT : 0,
                .reparse_handle = true, .junction_handle = true,
                .path = saved_path
            };
            saved_path = NULL;
        }
        pthread_mutex_unlock(&file_lock);
        free(saved_path);
        if (meta_handle == UINTPTR_MAX) {
            close(dirfd);
            nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
        }
        return meta_handle;
    }

    int options = write_access ? (read_access ? O_RDWR : O_WRONLY) : O_RDONLY;
    if (disposition == CREATE_NEW || disposition == CREATE_ALWAYS || disposition == OPEN_ALWAYS)
        options |= O_CREAT;
    if (disposition == CREATE_NEW)
        options |= O_EXCL;
    const unsigned int access = (read_access ? FILE_READ : 0) |
                                (write_access ? FILE_WRITE : 0) |
                                ((desired & UINT32_C(0x00010000)) ? FILE_DELETE : 0);
    pthread_mutex_lock(&file_lock);
    /* Shared lock ordering: local file_lock, then physical WAL, then
     * per-inode lease. Rename uses the same order and cannot publish an
     * intermediate name while create/truncate is acquiring its lease. */
    int mutation_guard = -1;
    /* The dedicated-UID WAL is currently an authority for C: only.
     * Creating private registry state on an unrelated D:/UNC grant is
     * unsafe and breaks its existing cleanup/lifecycle contract. */
    if (disposition != OPEN_EXISTING && private_c_path(path)) {
        mutation_guard = nt_runtime_begin_namespace_mutation(path);
        if (mutation_guard < 0) {
            const int denied = errno ? errno : EUCLEAN;
            pthread_mutex_unlock(&file_lock);
            close(parent);
            free(saved_path);
            nt_SetLastError(path_error(denied, false));
            return UINTPTR_MAX;
        }
    }
    if (!wal_healthy() && disposition != OPEN_EXISTING) {
        nt_runtime_end_namespace_mutation(mutation_guard);
        pthread_mutex_unlock(&file_lock);
        close(parent);
        free(saved_path);
        nt_SetLastError(NT_ERROR_ACCESS_DENIED);
        return UINTPTR_MAX;
    }
    struct guest_file *slot = new_file();
    bool created = false;
    uintptr_t result = UINTPTR_MAX;
    int error = ENOMEM;
    if (slot != NULL && next_handle <= UINTPTR_MAX - 16) {
        const int fd = open_shared(slot, parent, leaf, options, access, share, &created);
        error = errno;
        if (fd >= 0) {
            bool committed = true;
            if (created)
                dos83_test_crash("after-file-create");
            if (truncate && !created) {
                if (ftruncate(fd, 0) != 0)
                    committed = false;
                else
                    dos83_test_crash("after-file-truncate");
            }
            int sync_error = committed ? 0 : errno;
            if (committed && (created || truncate)) {
                if (!wal_sync_pinned(fd, false)) {
                    committed = false;
                    sync_error = errno;
                } else if (created) {
                    dos83_test_crash("after-file-create-fsync");
                } else {
                    dos83_test_crash("after-file-truncate-fsync");
                }
            }
            if (committed && created) {
                if (!wal_sync_pinned(parent, true)) {
                    committed = false;
                    sync_error = errno;
                } else {
                    dos83_test_crash("after-file-parent-fsync");
                }
            }
            if (!committed) {
                /* Create/truncate may already have physically taken effect
                 * after a failed fsync. Never return a successful HANDLE,
                 * and latch storage EIO to forbid additional mutations. */
                error = sync_error ? sync_error : EIO;
                (void)wal_poison(error);
                close(fd);
                release_share_lease(&slot->share_lease_fd);
            } else {
                result = next_handle;
                next_handle += 16;
                slot->owner = WIN_HANDLE;
                slot->handle = result;
                slot->handle_flags = attributes && attributes->inherit ? HANDLE_FLAG_INHERIT : 0;
                slot->overlapped_io = (flags & FILE_FLAG_OVERLAPPED) != 0;
                slot->path = saved_path;
                saved_path = NULL;
            }
        }
    }
    nt_runtime_end_namespace_mutation(mutation_guard);
    pthread_mutex_unlock(&file_lock);
    close(parent);
    free(saved_path);
    if (result == UINTPTR_MAX) {
        nt_SetLastError(error == EEXIST ? NT_ERROR_FILE_EXISTS : path_error(error, false));
    } else {
        if ((flags & FILE_FLAG_DELETE_ON_CLOSE) != 0) {
            const uint8_t deleting = 1;
            if (!nt_SetFileInformationByHandle(result, 4, &deleting, 1)) {
                const uint32_t failure = nt_GetLastError();
                (void)nt_CloseHandle(result);
                nt_SetLastError(failure);
                return UINTPTR_MAX;
            }
        }
        if (disposition == CREATE_ALWAYS || disposition == OPEN_ALWAYS)
            nt_SetLastError(created ? NT_ERROR_SUCCESS : NT_ERROR_ALREADY_EXISTS);
    }
    return result;
}

uintptr_t NT_MS_ABI nt_CreateFileA(const char *input, uint32_t desired, uint32_t share,
                                  const void *security, uint32_t disposition, uint32_t flags,
                                  uintptr_t template_file)
{
    char utf8[PATH_MAX];
    if (!file_ansi_to_utf8(input, utf8))
        return UINTPTR_MAX;
    return create_file_common(utf8, desired, share, security, disposition,
                              flags, template_file);
}

static int close_file(struct guest_file *file)
{
    const int result = close(file->fd);
    release_share_lease(&file->share_lease_fd);
    free(file->path);
    file->path = NULL;
    file->owner = FREE_FILE;
    return result;
}

/* Duplicated descriptors share a Linux open-file description (and therefore
 * the seek offset), as a duplicated Windows file HANDLE does. They remain
 * independent entries in the guest handle table. Restrict explicit rights
 * to the already-normalized FILE_READ/WRITE/DELETE model: a guest must not
 * turn a read-only source into a writable duplicate. */
static nt_status duplicate_file_handle(uintptr_t source, uint32_t access,
                                       uint32_t attributes, uint32_t options,
                                       uintptr_t *target)
{
    pthread_mutex_lock(&file_lock);
    const struct guest_file *original = find_handle(source);
    nt_status status = NT_STATUS_SUCCESS;
    if (!original) {
        status = NT_STATUS_INVALID_HANDLE;
    } else if (!(options & 2u) &&
               (access == 0 || (access & ~(FILE_READ | FILE_WRITE | FILE_DELETE)))) {
        /* Other NT ACCESS_MASK forms need a dedicated generic mapping. */
        status = NT_STATUS_INVALID_PARAMETER;
    } else if (!(options & 2u) && (access & ~original->access)) {
        status = NT_STATUS_ACCESS_DENIED;
    } else {
        struct guest_file *copy = new_file();
        if (!copy || next_handle == UINTPTR_MAX) {
            status = NT_STATUS_NO_MEMORY;
        } else {
            const int fd = fcntl(original->fd, F_DUPFD_CLOEXEC, 0);
            const int lease = fd >= 0 && original->share_lease_fd > 0 ?
                fcntl(original->share_lease_fd, F_DUPFD_CLOEXEC, 3) : 0;
            char *path = original->path ? strdup(original->path) : NULL;
            if (fd < 0 || lease < 0 || (original->path && !path)) {
                if (fd >= 0)
                    close(fd);
                if (lease > 0)
                    close(lease);
                free(path);
                status = NT_STATUS_NO_MEMORY;
            } else {
                *copy = *original;
                copy->fd = fd;
                if (!(options & 2u))
                    copy->access = access;
                copy->share_lease_fd = lease;
                copy->path = path;
                copy->handle = next_handle++;
                copy->handle_flags = (options & 4u) ? original->handle_flags :
                                     (attributes & 2u) ? HANDLE_FLAG_INHERIT : 0;
                *target = copy->handle;
            }
        }
    }
    pthread_mutex_unlock(&file_lock);
    return status;
}

/* A bounded child-process file-handle snapshot. The manifest is sealed
 * against mutation while posix_spawn duplicates the corresponding host FDs.
 * Each inherited guest HANDLE retains its numerical identity, open-file
 * description, rights and per-HANDLE flags. NT objects still require a
 * separate broker; inheritable waitables are explicitly rejected. */
enum { INHERITED_FILE_MAGIC = 0x3434464eu }; /* "NF44" */
struct child_file_record {
    uintptr_t handle;
    uint32_t access, share, flags, lease_present;
    char path[PATH_MAX];
};
struct child_file_manifest {
    uint32_t magic, count;
    uintptr_t standard_handles[3]; /* 0 means no STARTF_USESTDHANDLES */
    struct child_file_record files[NT_CHILD_FILE_LIMIT];
};

void nt_runtime_release_inherited_files(struct nt_child_file_transfer *transfer)
{
    if (transfer == NULL)
        return;
    if (transfer->manifest_fd >= 0)
        close(transfer->manifest_fd);
    for (size_t i = 0; i < NT_CHILD_FILE_LIMIT; ++i) {
        if (transfer->source_fds[i] >= 0)
            close(transfer->source_fds[i]);
        if (transfer->lease_fds[i] >= 0)
            close(transfer->lease_fds[i]);
    }
    transfer->manifest_fd = -1;
    transfer->count = 0;
    for (size_t i = 0; i < NT_CHILD_FILE_LIMIT; ++i) {
        transfer->source_fds[i] = -1;
        transfer->lease_fds[i] = -1;
    }
}

uint32_t nt_runtime_snapshot_inherited_files(bool enabled, struct nt_child_file_transfer *transfer,
                                             const uintptr_t standard_handles[3])
{
    if (transfer == NULL)
        return NT_ERROR_INVALID_PARAMETER;
    transfer->manifest_fd = -1;
    transfer->count = 0;
    for (size_t i = 0; i < NT_CHILD_FILE_LIMIT; ++i) {
        transfer->source_fds[i] = -1;
        transfer->lease_fds[i] = -1;
    }
    /* Events/semaphores/threads cannot be serialized as Linux file FDs:
     * fail the process creation, don't silently lose an inherited HANDLE. */
    if (enabled && nt_fs4_remote_mode())
        return NT_ERROR_NOT_SUPPORTED; /* no physical FD inheritance from service */
    if (enabled && nt_runtime_has_inheritable_waitables())
        return NT_ERROR_NOT_SUPPORTED;
    struct child_file_manifest *manifest = calloc(1, sizeof(*manifest));
    if (manifest == NULL)
        return NT_ERROR_NOT_ENOUGH_MEMORY;
    manifest->magic = INHERITED_FILE_MAGIC;
    uint32_t error = NT_ERROR_SUCCESS;
    pthread_mutex_lock(&file_lock);
    if (enabled) {
        for (size_t i = 0; i < FILE_TABLE_SIZE; ++i) {
            const struct guest_file *entry = &files[i];
            if (entry->owner != WIN_HANDLE || (entry->handle_flags & HANDLE_FLAG_INHERIT) == 0)
                continue;
            if (transfer->count == NT_CHILD_FILE_LIMIT) {
                error = NT_ERROR_NOT_SUPPORTED;
                break;
            }
            const size_t index = transfer->count;
            const int copy = fcntl(entry->fd, F_DUPFD_CLOEXEC, 128);
            if (copy < 0) {
                error = errno == EMFILE || errno == ENFILE ? NT_ERROR_NOT_ENOUGH_MEMORY :
                        NT_ERROR_GEN_FAILURE;
                break;
            }
            transfer->source_fds[index] = copy;
            /* Retain the precise OFD lock description across exec. Reopening
             * the registry would be a new file open and might conflict with
             * a handle whose own parent denies its requested access. */
            const int lease_copy = entry->share_lease_fd > 0 ?
                fcntl(entry->share_lease_fd, F_DUPFD_CLOEXEC, 128) :
                open("/dev/null", O_RDONLY | O_CLOEXEC);
            if (lease_copy < 0) {
                error = NT_ERROR_NOT_ENOUGH_MEMORY;
                break;
            }
            transfer->lease_fds[index] = lease_copy;
            struct child_file_record *out = &manifest->files[index];
            out->handle = entry->handle;
            out->lease_present = entry->share_lease_fd > 0;
            out->access = entry->access;
            out->share = entry->share;
            out->flags = entry->handle_flags;
            if (entry->path != NULL) {
                const size_t len = strnlen(entry->path, PATH_MAX);
                if (len == PATH_MAX) {
                    error = NT_ERROR_INVALID_PARAMETER;
                    break;
                }
                memcpy(out->path, entry->path, len + 1);
            }
            ++transfer->count;
        }
    }
    if (error == NT_ERROR_SUCCESS && standard_handles != NULL) {
        if (!enabled) {
            error = NT_ERROR_NOT_SUPPORTED;
        } else {
            for (size_t stream = 0; stream < 3; ++stream) {
                bool found = false;
                const uint32_t required = stream == 0 ? FILE_READ : FILE_WRITE;
                for (size_t i = 0; i < transfer->count; ++i)
                    if (manifest->files[i].handle == standard_handles[stream] &&
                        (manifest->files[i].access & required)) {
                        found = true;
                        break;
                    }
                if (!found) {
                    error = NT_ERROR_ACCESS_DENIED;
                    break;
                }
                manifest->standard_handles[stream] = standard_handles[stream];
            }
        }
    }
    pthread_mutex_unlock(&file_lock);
    if (error != NT_ERROR_SUCCESS)
        goto fail;
    manifest->count = (uint32_t)transfer->count;
    int fd = memfd_create("nt-inherited-files", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0) {
        error = errno == ENOSYS ? NT_ERROR_NOT_SUPPORTED : NT_ERROR_GEN_FAILURE;
        goto fail;
    }
    size_t done = 0;
    const size_t size = sizeof(*manifest);
    const char *bytes = (const char *)manifest;
    while (done < size) {
        ssize_t written = write(fd, bytes + done, size - done);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0) {
            error = NT_ERROR_GEN_FAILURE;
            close(fd);
            goto fail;
        }
        done += (size_t)written;
    }
    if (fcntl(fd, F_ADD_SEALS, F_SEAL_WRITE | F_SEAL_GROW |
                                F_SEAL_SHRINK | F_SEAL_SEAL) != 0) {
        error = NT_ERROR_GEN_FAILURE;
        close(fd);
        goto fail;
    }
    free(manifest);
    transfer->manifest_fd = fd;
    return NT_ERROR_SUCCESS;
fail:
    free(manifest);
    nt_runtime_release_inherited_files(transfer);
    return error;
}

static struct child_file_manifest *read_inherited_file_manifest(int fd)
{
    struct stat info;
    const int required = F_SEAL_WRITE | F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_SEAL;
    const int seals = fd >= 0 ? fcntl(fd, F_GET_SEALS) : -1;
    if (seals < 0 || (seals & required) != required ||
        fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) ||
        info.st_size != (off_t)sizeof(struct child_file_manifest))
        return NULL;
    struct child_file_manifest *manifest = malloc(sizeof(*manifest));
    if (manifest == NULL)
        return NULL;
    size_t done = 0;
    const size_t size = sizeof(*manifest);
    while (done < size) {
        ssize_t n = pread(fd, (char *)manifest + done, size - done, (off_t)done);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            free(manifest);
            return NULL;
        }
        done += (size_t)n;
    }
    if (manifest->magic != INHERITED_FILE_MAGIC ||
        manifest->count > NT_CHILD_FILE_LIMIT) {
        free(manifest);
        return NULL;
    }
    for (size_t i = 0; i < manifest->count; ++i) {
        const struct child_file_record *entry = &manifest->files[i];
        if (entry->handle == 0 || entry->handle == UINTPTR_MAX ||
            memchr(entry->path, '\0', sizeof(entry->path)) == NULL ||
            (entry->flags & ~(HANDLE_FLAG_INHERIT | HANDLE_FLAG_PROTECT_FROM_CLOSE)) != 0 ||
            (entry->access & ~(FILE_READ | FILE_WRITE | FILE_DELETE)) != 0 ||
            (entry->share & ~(FILE_READ | FILE_WRITE | FILE_DELETE)) != 0 ||
            entry->lease_present > 1) {
            free(manifest);
            return NULL;
        }
        for (size_t earlier = 0; earlier < i; ++earlier)
            if (entry->handle == manifest->files[earlier].handle) {
                free(manifest);
                return NULL;
            }
    }
    return manifest;
}

bool nt_runtime_inherited_file_count(int manifest_fd, size_t *count)
{
    if (count == NULL)
        return false;
    struct child_file_manifest *manifest = read_inherited_file_manifest(manifest_fd);
    if (manifest == NULL)
        return false;
    *count = manifest->count;
    free(manifest);
    return true;
}

bool nt_runtime_inherited_standard_handles(int manifest_fd, uintptr_t handles[3])
{
    if (handles == NULL)
        return false;
    struct child_file_manifest *manifest = read_inherited_file_manifest(manifest_fd);
    if (manifest == NULL)
        return false;
    memcpy(handles, manifest->standard_handles, sizeof(manifest->standard_handles));
    free(manifest);
    return true;
}

bool nt_runtime_restore_inherited_files(int manifest_fd)
{
    struct child_file_manifest *manifest = read_inherited_file_manifest(manifest_fd);
    if (manifest == NULL)
        return false;
    int copies[NT_CHILD_FILE_LIMIT], leases[NT_CHILD_FILE_LIMIT];
    char *names[NT_CHILD_FILE_LIMIT] = {0};
    struct stat stats[NT_CHILD_FILE_LIMIT];
    for (size_t i = 0; i < NT_CHILD_FILE_LIMIT; ++i) {
        copies[i] = -1;
        leases[i] = -1;
    }
    bool valid = true;
    for (size_t i = 0; i < manifest->count; ++i) {
        const int source = NT_CHILD_FILE_FD_BASE + (int)i;
        if (fstat(source, &stats[i]) != 0 ||
            (copies[i] = fcntl(source, F_DUPFD_CLOEXEC, 0)) < 0) {
            valid = false;
            break;
        }
        const int inherited_lease = NT_CHILD_LEASE_FD_BASE + (int)i;
        struct stat lease_info;
        if (fstat(inherited_lease, &lease_info) != 0 ||
            (manifest->files[i].lease_present &&
             (!S_ISREG(lease_info.st_mode) ||
              (leases[i] = fcntl(inherited_lease, F_DUPFD_CLOEXEC, 3)) < 0))) {
            valid = false;
            break;
        }
        const char *path = manifest->files[i].path;
        if (*path != '\0' && (names[i] = strdup(path)) == NULL) {
            valid = false;
            break;
        }
    }
    if (valid) {
        pthread_mutex_lock(&file_lock);
        size_t free_slots = 0;
        for (size_t i = 0; i < FILE_TABLE_SIZE; ++i)
            free_slots += files[i].owner == FREE_FILE;
        if (free_slots < manifest->count)
            valid = false;
        for (size_t i = 0; valid && i < manifest->count; ++i)
            if (find_handle(manifest->files[i].handle) != NULL ||
                manifest->files[i].handle > UINTPTR_MAX - 16)
                valid = false;
        if (valid) {
            /* Allocation, fstat, path copy and collisions were validated
             * first, so commit cannot partially import on failure. */
            for (size_t i = 0; i < manifest->count; ++i) {
                const struct child_file_record *entry = &manifest->files[i];
                struct guest_file *slot = new_file();
                *slot = (struct guest_file){
                    .owner = WIN_HANDLE, .handle = entry->handle, .fd = copies[i],
                    .access = entry->access, .share = entry->share,
                    .share_lease_fd = leases[i] > 0 ? leases[i] : 0,
                    .handle_flags = entry->flags, .device = stats[i].st_dev,
                    .inode = stats[i].st_ino, .path = names[i]
                };
                copies[i] = -1;
                leases[i] = -1;
                names[i] = NULL;
                if (entry->handle >= next_handle)
                    next_handle = entry->handle + 16;
            }
        }
        pthread_mutex_unlock(&file_lock);
    }
    for (size_t i = 0; i < manifest->count; ++i) {
        if (copies[i] >= 0)
            close(copies[i]);
        if (leases[i] >= 0)
            close(leases[i]);
        free(names[i]);
        /* Original protocol FDs are not exposed to the PE process after
         * restoring the sealed HANDLE table. The surviving dup retains
         * the OFD lease until the last inherited HANDLE is closed. */
        close(NT_CHILD_FILE_FD_BASE + (int)i);
        close(NT_CHILD_LEASE_FD_BASE + (int)i);
    }
    free(manifest);
    return valid;
}

int32_t NT_MS_ABI nt_GetHandleInformation(uintptr_t handle, uint32_t *flags)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_get_flags(handle,flags);
    if (!flags) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    pthread_mutex_lock(&file_lock);
    const struct guest_file *file = find_handle(handle);
    if (file)
        *flags = file->handle_flags;
    pthread_mutex_unlock(&file_lock);
    if (!file && nt_guest_token_get_flags(handle, flags))
        return 1;
    if (!file && nt_runtime_get_waitable_flags(handle, flags))
        return 1;
    if (!file && nt_runtime_section_get_flags(handle, flags))
        return 1;
    if (!file)
        nt_SetLastError(NT_ERROR_INVALID_HANDLE);
    return file != NULL;
}

/* Windows anonymous pipes are real Linux pipe objects, not fake buffered
 * handles. Both ends are entered into the same Win32 HANDLE table as files,
 * and a marked inheritable end may cross the existing sealed file protocol. */
int32_t NT_MS_ABI nt_CreatePipe(uintptr_t *reader, uintptr_t *writer,
                               const void *security, uint32_t size_hint)
{
    if (reader == NULL || writer == NULL || reader == writer) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    *reader = *writer = 0;
    const struct security_attributes *attributes = security;
    if (attributes != NULL && attributes->size != sizeof(*attributes)) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (attributes != NULL && attributes->descriptor != NULL) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) {
        nt_SetLastError(errno == EMFILE || errno == ENFILE ?
                        NT_ERROR_NOT_ENOUGH_MEMORY : NT_ERROR_GEN_FAILURE);
        return 0;
    }
    /* Windows treats nSize as a sizing hint. F_SETPIPE_SZ can be denied
     * under a cgroup; a functional pipe with default capacity is valid. */
    if (size_hint != 0 && size_hint <= UINT32_C(1048576))
        (void)fcntl(fds[0], F_SETPIPE_SZ, (int)size_hint);
    struct stat info[2];
    if (fstat(fds[0], &info[0]) != 0 || fstat(fds[1], &info[1]) != 0) {
        close(fds[0]);
        close(fds[1]);
        nt_SetLastError(NT_ERROR_GEN_FAILURE);
        return 0;
    }
    bool success = false;
    pthread_mutex_lock(&file_lock);
    if (next_handle <= UINTPTR_MAX - 32u) {
        struct guest_file *read_end = new_file();
        if (read_end != NULL) {
            /* Reserve this slot while locating the second free entry. */
            read_end->owner = WIN_HANDLE;
            struct guest_file *write_end = new_file();
            if (write_end != NULL) {
                const uint32_t flags = attributes && attributes->inherit ?
                                       HANDLE_FLAG_INHERIT : 0u;
                *reader = next_handle;
                *writer = next_handle + 16u;
                next_handle += 32u;
                *read_end = (struct guest_file){
                    .owner = WIN_HANDLE, .handle = *reader, .fd = fds[0],
                    .access = FILE_READ, .share = FILE_READ | FILE_WRITE,
                    .handle_flags = flags, .device = info[0].st_dev, .inode = info[0].st_ino
                };
                *write_end = (struct guest_file){
                    .owner = WIN_HANDLE, .handle = *writer, .fd = fds[1],
                    .access = FILE_WRITE, .share = FILE_READ | FILE_WRITE,
                    .handle_flags = flags, .device = info[1].st_dev, .inode = info[1].st_ino
                };
                success = true;
            } else {
                read_end->owner = FREE_FILE;
            }
        }
    }
    pthread_mutex_unlock(&file_lock);
    if (!success) {
        close(fds[0]);
        close(fds[1]);
        nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
    }
    return success;
}

int32_t NT_MS_ABI nt_SetHandleInformation(uintptr_t handle, uint32_t mask, uint32_t flags)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_set_flags(handle,mask,flags);
    if (((mask | flags) & ~(HANDLE_FLAG_INHERIT | HANDLE_FLAG_PROTECT_FROM_CLOSE)) != 0) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    pthread_mutex_lock(&file_lock);
    struct guest_file *file = find_handle(handle);
    if (file != NULL)
        file->handle_flags = (file->handle_flags & ~mask) | (flags & mask);
    pthread_mutex_unlock(&file_lock);
    if (file != NULL)
        return 1;
    uint32_t token_flags = 0;
    if (nt_guest_token_get_flags(handle, &token_flags)) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    if (nt_runtime_set_waitable_flags(handle, mask, flags))
        return 1;
    if (nt_runtime_section_set_flags(handle, mask, flags))
        return 1;
    nt_SetLastError(NT_ERROR_INVALID_HANDLE);
    return 0;
}

int32_t NT_MS_ABI nt_GetProcessHandleCount(uintptr_t process, uint32_t *count)
{
    if (count == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const nt_status status = nt_runtime_check_self_process(process, 0x1400u);
    if (status != NT_STATUS_SUCCESS) {
        nt_SetLastError(nt_runtime_nt_error(status));
        return 0;
    }
    pthread_mutex_lock(&file_lock);
    uint32_t handles = 0;
    for (size_t i = 0; i < FILE_TABLE_SIZE; ++i)
        if (files[i].owner == WIN_HANDLE && files[i].handle != 0)
            ++handles;
    pthread_mutex_unlock(&file_lock);
    *count = handles + (uint32_t)nt_fs4_remote_count() +
             nt_runtime_count_waitable_handles() +
             (uint32_t)nt_runtime_section_handle_count() + (uint32_t)active_iocp_count() +
             (uint32_t)nt_guest_token_count();
    return 1;
}

static int close_object(uintptr_t handle)
{
    if (nt_guest_token_close(handle))
        return 0;
    pthread_mutex_lock(&file_lock);
    struct guest_file *file = find_handle(handle);
    int error = EBADF;
    if (file != NULL) {
        if (file->handle_flags & HANDLE_FLAG_PROTECT_FROM_CLOSE)
            error = EACCES;
        else
            error = close_file(file) == 0 ? 0 : errno;
    }
    pthread_mutex_unlock(&file_lock);
    if (file == NULL) {
        if (close_iocp_port(handle))
            return 0;
        const nt_status status = nt_runtime_close_waitable_status(handle);
        if (status == NT_STATUS_SUCCESS)
            return 0;
        if (status == NT_STATUS_ACCESS_DENIED)
            return EACCES;
        return nt_runtime_section_close(handle);
    }
    return error;
}

nt_status NT_MS_ABI nt_NtDuplicateObject(uintptr_t source_process, uintptr_t source,
                                        uintptr_t target_process, uintptr_t *target,
                                        uint32_t access, uint32_t attributes, uint32_t options)
{
    /* A real cross-process object-manager requires a shared namespace and
     * broker. Do not pass host pid/FD values as foreign NT process handles. */
    if (!target)
        return NT_STATUS_ACCESS_VIOLATION;
    *target = 0;
    /* Same-process handles are distinct from pseudo handles. A real handle
     * must grant PROCESS_DUP_HANDLE; arbitrary child/foreign processes are
     * not handled by a shared NT namespace and remain unsupported. */
    nt_status status = nt_runtime_check_self_process(source_process, 0x40u);
    if (status != NT_STATUS_SUCCESS)
        return status;
    status = nt_runtime_check_self_process(target_process, 0x40u);
    if (status != NT_STATUS_SUCCESS)
        return status;
    if ((options & ~7u) || (attributes & ~2u))
        return NT_STATUS_INVALID_PARAMETER;
    if (nt_fs4_remote_handle(source)) {
        /* Only same-process noninheritable SAME_ACCESS duplicates.
         * Cross-session child inheritance requires an authenticated grant. */
        if (options != 2u || attributes)
            return NT_STATUS_NOT_SUPPORTED;
        uintptr_t duplicated=nt_fs4_remote_duplicate(source);
        if (duplicated==UINTPTR_MAX)
            return NT_STATUS_UNSUCCESSFUL;
        *target=duplicated;
        return NT_STATUS_SUCCESS;
    }
    if (options & 1u) {
        /* Don't create an alias when closing the protected source would
         * fail: CLOSE_SOURCE is not permitted to bypass handle protection. */
        uint32_t flags = 0;
        bool found = nt_runtime_get_waitable_flags(source, &flags);
        if (!found)
            found = nt_runtime_section_get_flags(source, &flags);
        if (!found) {
            pthread_mutex_lock(&file_lock);
            const struct guest_file *file = find_handle(source);
            if (file != NULL) {
                flags = file->handle_flags;
                found = true;
            }
            pthread_mutex_unlock(&file_lock);
        }
        if (found && (flags & HANDLE_FLAG_PROTECT_FROM_CLOSE))
            return NT_STATUS_ACCESS_DENIED;
    }
    uint32_t token_flags = 0;
    if (nt_guest_token_get_flags(source, &token_flags))
        return NT_STATUS_NOT_SUPPORTED; /* use DuplicateToken for this subset */
    status = nt_runtime_duplicate_waitable(source, access, attributes, options, target);
    if (status == NT_STATUS_INVALID_HANDLE)
        status = nt_runtime_section_duplicate(source, access, attributes, options, target);
    if (status == NT_STATUS_INVALID_HANDLE)
        status = duplicate_file_handle(source, access, attributes, options, target);
    if (status == NT_STATUS_SUCCESS && (options & 1u)) {
        /* After successful duplication each handle has an independent life. */
        const nt_status closed = nt_NtClose(source);
        if (closed != NT_STATUS_SUCCESS) {
            (void)nt_NtClose(*target);
            *target = 0;
            return closed;
        }
    }
    return status;
}

int32_t NT_MS_ABI nt_DuplicateHandle(uintptr_t source_process, uintptr_t source,
                                     uintptr_t target_process, uintptr_t *target,
                                     uint32_t access, int32_t inherit, uint32_t options)
{
    const nt_status status = nt_NtDuplicateObject(source_process, source, target_process,
                                                   target, access, inherit ? 2u : 0, options);
    if (status != NT_STATUS_SUCCESS)
        nt_SetLastError(nt_runtime_nt_error(status));
    return status == NT_STATUS_SUCCESS;
}

nt_status NT_MS_ABI nt_NtClose(uintptr_t handle)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_close(handle) ? NT_STATUS_SUCCESS : NT_STATUS_INVALID_HANDLE;
    const int error = close_object(handle);
    switch (error) {
    case 0: return NT_STATUS_SUCCESS;
    case EBADF: return NT_STATUS_INVALID_HANDLE;
    case EACCES: case EPERM: return NT_STATUS_ACCESS_DENIED;
    default: return NT_STATUS_UNSUCCESSFUL;
    }
}

int32_t NT_MS_ABI nt_CloseHandle(uintptr_t handle)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_close(handle);
    const int error = close_object(handle);
    if (error)
        nt_SetLastError(path_error(error, false));
    return !error;
}

/* DeleteFile is a namespace operation, not the close of a HANDLE.
 * The ordinary C: profile uses the cooperative per-inode OFD registry
 * to defer unlink until its final holder is released. The exclusive
 * target flock, already held by change_path(), blocks new participating
 * opens while this marker becomes visible. We refuse any mismatched
 * path/inode pair instead of touching a replacement host file. */
/* Conservative check before rename: a pending source or replacement
 * destination must not be moved out of the guarded name. This uses the
 * same private registry but is not a transaction with external Linux
 * writers, which remain outside the NT guest's namespace protocol. */
static int check_inode_not_pending(const struct stat *info)
{
    if (!S_ISREG(info->st_mode))
        return 0;
    const int gate = open_share_registry(info);
    if (gate < 0)
        return -1;
    int locked;
    do {
        locked = flock(gate, LOCK_SH);
    } while (locked < 0 && errno == EINTR);
    int error = locked < 0 ? errno : 0;
    if (!error) {
        struct share_pending_record marker;
        if (!read_share_pending(gate, &marker))
            error = errno;
        else if (marker.pending)
            error = EACCES;
        (void)flock(gate, LOCK_UN);
    }
    close(gate);
    if (error) {
        errno = error;
        return -1;
    }
    return 0;
}

static int remove_file_or_defer(int parent, const char *leaf, const char *dos_path,
                                const struct stat *target)
{
    if (!S_ISREG(target->st_mode))
        return unlinkat(parent, leaf, 0);
    int gate = open_share_registry(target);
    if (gate < 0)
        return -1;
    int status;
    do {
        status = flock(gate, LOCK_EX);
    } while (status < 0 && errno == EINTR);
    int error = status != 0 ? errno : 0;
    if (error == 0) {
        struct share_pending_record pending;
        if (!read_share_pending(gate, &pending))
            error = errno;
        else if (pending.pending)
            error = EACCES;
    }
    bool active = false;
    if (error == 0 && !share_registry_has_leases(gate, &active))
        error = errno;
    if (error == 0) {
        struct stat actual;
        if (fstatat(parent, leaf, &actual, AT_SYMLINK_NOFOLLOW) != 0)
            error = errno;
        else if (actual.st_dev != target->st_dev || actual.st_ino != target->st_ino)
            error = EBUSY;
    }
    if (error == 0) {
        /* Even an immediate DeleteFile is a durable disposition. The
         * pending record is committed BEFORE namespace mutation, so a
         * SIGKILL between xattr cleanup/unlink/parent fsync is replayable
         * from the per-inode registry. A surviving hardlink outside the
         * granted root must not retain the deleted entry's DOS83 alias. */
        if (!set_share_pending(gate, target, dos_path)) {
            error = errno;
        } else if (!active) {
            struct share_pending_record durable;
            if (!read_share_pending(gate, &durable) ||
                !finalize_share_pending_locked(gate, &durable))
                error = errno;
        }
    }
    if (status == 0)
        (void)flock(gate, LOCK_UN);
    close(gate);
    if (error != 0) {
        errno = error;
        return -1;
    }
    return 0;
}

/* Directory removal must obey the same DOS-name stability policy as rename.
 * A current directory or a granted known-folder root must not disappear
 * while its guest path is still in use. */
static bool path_breaks_guest_root(const char *source);

enum path_operation { MAKE_DIRECTORY, REMOVE_FILE, REMOVE_DIRECTORY };

static int32_t change_path(const char *input, enum path_operation operation)
{
    if (nt_fs4_remote_mode()) {
        if (operation != REMOVE_FILE) {
            nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
            return 0;
        }
        char remote_path[PATH_MAX];
        if (!guest_path(input, remote_path)) {
            nt_SetLastError(path_error(errno, true));
            return 0;
        }
        return nt_fs4_remote_delete(remote_path);
    }
    if (!wal_healthy()) {
        nt_SetLastError(NT_ERROR_ACCESS_DENIED);
        return 0;
    }
    char path[PATH_MAX];
    if (!guest_path(input, path)) {
        nt_SetLastError(path_error(errno, true));
        return 0;
    }
    if (operation == REMOVE_DIRECTORY && path_breaks_guest_root(path)) {
        nt_SetLastError(NT_ERROR_SHARING_VIOLATION);
        return 0;
    }
    const char *resolved = path;
    const int root = duplicate_root(&resolved);
    if (root < 0) {
        nt_SetLastError(path_error(errno, true));
        return 0;
    }
    if (!wal_namespace_ready(root)) {
        const int cause = errno;
        close(root);
        nt_SetLastError(path_error(cause ? cause : EUCLEAN, true));
        return 0;
    }
    char leaf[NAME_MAX + 1];
    const int parent = open_parent(root, resolved, leaf);
    const int parent_error = errno;
    close(root);
    if (parent < 0) {
        nt_SetLastError(path_error(parent_error, true));
        return 0;
    }

    pthread_mutex_lock(&file_lock);
    /* Match CreateFile's lock order: file_lock -> WAL -> per-inode share.
     * The old wal_namespace_ready preflight alone had a TOCTOU window
     * before mkdirat, unlinkat and durable delete-pending commits. */
    int mutation_guard = -1;
    if (private_c_path(path)) {
        mutation_guard = nt_runtime_begin_namespace_mutation(path);
        if (mutation_guard < 0) {
            const int error = errno ? errno : EUCLEAN;
            pthread_mutex_unlock(&file_lock);
            close(parent);
            nt_SetLastError(path_error(error, false));
            return 0;
        }
    }
    if (!wal_healthy()) {
        nt_runtime_end_namespace_mutation(mutation_guard);
        pthread_mutex_unlock(&file_lock);
        close(parent);
        nt_SetLastError(NT_ERROR_ACCESS_DENIED);
        return 0;
    }
    int status;
    int deletion_guard = -1;
    if (operation == MAKE_DIRECTORY) {
        status = mkdirat(parent, leaf, 0777);
    } else {
        struct stat info;
        status = fstatat(parent, leaf, &info, AT_SYMLINK_NOFOLLOW);
        if (status == 0 && S_ISLNK(info.st_mode)) {
            /* DeleteFile on a final reparse symlink removes the link,
             * never its target. A live metadata HANDLE pins the link and
             * must be closed first; no unsupported file lease is assumed. */
            bool opened = false;
            for (size_t i = 0; i < FILE_TABLE_SIZE; ++i)
                if (files[i].owner != FREE_FILE && files[i].reparse_handle &&
                    files[i].device == info.st_dev && files[i].inode == info.st_ino)
                    opened = true;
            if (operation != REMOVE_FILE || opened) {
                errno = opened ? EBUSY : EACCES;
                status = -1;
            } else {
                status = unlinkat(parent, leaf, 0);
                if (status == 0) {
                    dos83_test_crash("after-delete-entry");
                    if (!wal_sync_pinned(parent, true))
                        status = -1;
                    else
                        dos83_test_crash("after-delete-parent-fsync");
                    const int saved_error = errno;
                    nt_runtime_end_namespace_mutation(mutation_guard);
                    pthread_mutex_unlock(&file_lock);
                    close(parent);
                    errno = saved_error;
                    if (status != 0)
                        nt_SetLastError(path_error(saved_error, false));
                    return status == 0;
                }
            }
        } else if (status == 0 && operation == REMOVE_FILE &&
                   S_ISREG(info.st_mode) && (info.st_mode & 0222) == 0) {
            /* Linux allows unlinking readonly files through the parent
             * directory. Windows DeleteFile must respect READONLY. */
            errno = EACCES;
            status = -1;
        } else if (status == 0 && file_blocks_delete(&info)) {
            errno = EBUSY;
            status = -1;
        }
        if (status == 0) {
            deletion_guard = lock_delete_target(parent, leaf, &info);
            if (deletion_guard < 0)
                status = -1;
        }
        if (status == 0)
            status = operation == REMOVE_FILE ?
                remove_file_or_defer(parent, leaf, path, &info) :
                unlinkat(parent, leaf, AT_REMOVEDIR);
    }
    if (status == 0 && operation == MAKE_DIRECTORY) {
        dos83_test_crash("after-mkdir");
        int child = confined_open_raw(parent, leaf,
                                       O_RDONLY | O_DIRECTORY, 0);
        if (child < 0 || !wal_sync_pinned(child, true))
            status = -1;
        if (child >= 0)
            close(child);
        if (status == 0)
            dos83_test_crash("after-mkdir-inode-fsync");
    }
    if (status == 0) {
        if (operation != MAKE_DIRECTORY) {
            struct stat leftover;
            if (fstatat(parent, leaf, &leftover, AT_SYMLINK_NOFOLLOW) != 0 &&
                errno == ENOENT)
                dos83_test_crash("after-delete-entry");
        }
        if (!wal_sync_pinned(parent, true))
            status = -1;
        else if (operation == MAKE_DIRECTORY)
            dos83_test_crash("after-mkdir-parent-fsync");
        else
            dos83_test_crash("after-delete-parent-fsync");
    }
    const int error = errno;
    if (deletion_guard >= 0)
        close(deletion_guard);
    nt_runtime_end_namespace_mutation(mutation_guard);
    pthread_mutex_unlock(&file_lock);
    close(parent);
    if (status != 0)
        nt_SetLastError(path_error(error, operation == REMOVE_DIRECTORY));
    return status == 0;
}

int32_t NT_MS_ABI nt_CreateDirectoryA(const char *path, const void *security)
{
    if (security != NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    char utf8[PATH_MAX];
    return file_ansi_to_utf8(path, utf8) && change_path(utf8, MAKE_DIRECTORY);
}

int32_t NT_MS_ABI nt_DeleteFileA(const char *path)
{
    char utf8[PATH_MAX];
    return file_ansi_to_utf8(path, utf8) && change_path(utf8, REMOVE_FILE);
}

int32_t NT_MS_ABI nt_RemoveDirectoryA(const char *path)
{
    char utf8[PATH_MAX];
    return file_ansi_to_utf8(path, utf8) && change_path(utf8, REMOVE_DIRECTORY);
}

/* Check that cross-root copy+delete will be permitted before a new
 * destination is created. Otherwise a readonly or non-delete-shared
 * source can leave a completed but unwanted copy behind on failure. */
static bool move_source_can_be_deleted(const char *path)
{
    const char *relative = path;
    const int root = duplicate_root(&relative);
    if (root < 0)
        return false;
    char leaf[NAME_MAX + 1];
    const int parent = open_parent(root, relative, leaf);
    const int open_error = errno;
    close(root);
    if (parent < 0) {
        errno = open_error;
        return false;
    }
    struct stat info;
    int error = fstatat(parent, leaf, &info, AT_SYMLINK_NOFOLLOW) != 0 ? errno : 0;
    if (error == 0) {
        if (S_ISLNK(info.st_mode))
            error = EACCES;
        else if (!S_ISREG(info.st_mode))
            error = ENOTSUP;
        else if ((info.st_mode & 0222) == 0)
            error = EACCES;
    }
    if (error == 0 && faccessat(parent, ".", W_OK | X_OK, AT_EACCESS) != 0)
        error = errno;
    if (error == 0) {
        pthread_mutex_lock(&file_lock);
        const bool blocked = file_blocks_delete(&info);
        pthread_mutex_unlock(&file_lock);
        if (blocked)
            error = EBUSY;
    }
    close(parent);
    errno = error;
    return error == 0;
}

/* The current working directory and externally granted known folders
 * have stable DOS names. Renaming or deleting an ancestor would invalidate
 * the Win32 path-to-root mapping and could make a grant appear under a
 * stale name. This check shares the existing root-lock policy but does
 * not make Linux directory operations atomic against external writers. */
static bool path_breaks_guest_root(const char *source)
{
    pthread_mutex_lock(&root_lock);
    bool blocked = guest_cwd[0] != '\0' && guest_path_prefix(guest_cwd, source);
    for (size_t i = 0; !blocked && i < NT_USER_FOLDER_COUNT; ++i)
        if (folder_roots[i].active &&
            guest_path_prefix(nt_user_folders[i].relative, source))
            blocked = true;
    pthread_mutex_unlock(&root_lock);
    return blocked;
}

/* File copy uses the same UTF-8 core, also for cross-root MoveFileEx.
 * Declare before the move implementation without going through the A ABI. */
static int32_t copy_file_common(const char *source, const char *destination,
                                int32_t fail_if_exists,
                                nt_copy_progress_routine progress, void *context,
                                const int32_t *cancel);

int32_t NT_MS_ABI nt_MoveFileA(const char *from, const char *to)
{
    return nt_MoveFileExA(from, to, 0);
}

static int32_t move_file_utf8(const char *from, const char *to, uint32_t flags)
{
    char source[PATH_MAX], destination[PATH_MAX];
    /* MOVEFILE_REPLACE_EXISTING and MOVEFILE_COPY_ALLOWED are the
     * supported flags. Explicitly reject delayed and hard-link moves. */
    if ((flags & ~3u) != 0) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    if (!guest_path(from, source) || !guest_path(to, destination)) {
        nt_SetLastError(path_error(errno, true));
        return 0;
    }
    if (nt_fs4_remote_mode()) {
        if (flags & ~1u) {
            nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
            return 0;
        }
        return nt_fs4_remote_rename(source, destination, flags);
    }
    if (path_breaks_guest_root(source)) {
        nt_SetLastError(NT_ERROR_SHARING_VIOLATION);
        return 0;
    }
    const char *resolved_source = source, *resolved_destination = destination;
    pthread_mutex_lock(&root_lock);
    const int source_root = path_root(&resolved_source);
    const int destination_root = path_root(&resolved_destination);
    const int root = source_root >= 0 && source_root == destination_root ?
                     fcntl(source_root, F_DUPFD_CLOEXEC, 0) : -1;
    const int root_error = errno;
    pthread_mutex_unlock(&root_lock);
    if (root < 0) {
        if (source_root >= 0 && destination_root >= 0 && source_root != destination_root &&
            (flags & 2u) != 0) {
            /* Different authorized roots must never be joined using a
             * host path. A regular file is copied via guest handles, then
             * deleted only after the copy is complete. */
            if (!move_source_can_be_deleted(source)) {
                nt_SetLastError(path_error(errno, false));
                return 0;
            }
            if (!copy_file_common(from, to, (flags & 1u) == 0, NULL, NULL, NULL))
                return 0;
            if (change_path(from, REMOVE_FILE))
                return 1;
            const uint32_t saved = nt_GetLastError();
            /* Without replacement, the newly copied file is ours to
             * remove if the source could not be deleted. */
            if ((flags & 1u) == 0)
                (void)change_path(to, REMOVE_FILE);
            nt_SetLastError(saved);
            return 0;
        }
        nt_SetLastError(source_root < 0 || destination_root < 0 ? NT_ERROR_PATH_NOT_FOUND :
                        source_root != destination_root ? NT_ERROR_NOT_SAME_DEVICE : path_error(root_error, true));
        return 0;
    }
    char source_leaf[NAME_MAX + 1], destination_leaf[NAME_MAX + 1];
    const int source_parent = open_parent(root, resolved_source, source_leaf);
    const int source_error = errno;
    const int destination_parent = open_parent(root, resolved_destination, destination_leaf);
    const int destination_error = errno;
    if (source_parent < 0 || destination_parent < 0) {
        close(root);
        if (source_parent >= 0)
            close(source_parent);
        if (destination_parent >= 0)
            close(destination_parent);
        nt_SetLastError(path_error(source_parent < 0 ? source_error : destination_error, true));
        return 0;
    }

    /* A case-only rename must use the requested casing, not the resolved
     * Linux name, or the rename would become a no-op. */
    const char *rename_leaf = destination_leaf;
    const char *wanted = strrchr(resolved_destination, '/');
    wanted = wanted ? wanted + 1 : resolved_destination;
    struct stat src_dir, dst_dir;
    if (strcmp(source_leaf, wanted) != 0 && same_unicode_name(source_leaf, wanted) &&
        fstat(source_parent, &src_dir) == 0 && fstat(destination_parent, &dst_dir) == 0 &&
        src_dir.st_dev == dst_dir.st_dev && src_dir.st_ino == dst_dir.st_ino)
        rename_leaf = wanted;

    pthread_mutex_lock(&file_lock);
    struct stat info;
    int status = fstatat(source_parent, source_leaf, &info, AT_SYMLINK_NOFOLLOW);
    if (status == 0) {
        if (S_ISLNK(info.st_mode)) {
            errno = EACCES;
            status = -1;
        } else if (file_blocks_delete(&info)) {
            errno = EBUSY;
            status = -1;
        } else if (check_inode_not_pending(&info) != 0) {
            status = -1;
        } else {
            struct stat target;
            const int exists = fstatat(destination_parent, destination_leaf, &target,
                                       AT_SYMLINK_NOFOLLOW);
            if (exists == 0 && S_ISLNK(target.st_mode)) {
                errno = EACCES;
                status = -1;
            } else if (exists == 0 && (flags & 1u) != 0 && file_blocks_delete(&target)) {
                errno = EBUSY;
                status = -1;
            } else if (exists == 0 && (flags & 1u) != 0 &&
                       check_inode_not_pending(&target) != 0) {
                status = -1;
            } else if (exists < 0 && errno != ENOENT) {
                status = -1;
            } else {
                /* A rename consumes directory entries just as unlink does.
                 * Guard the source and, on replacement, the target while
                 * updating names for locally open NT handles. */
                int source_guard = lock_delete_target(source_parent, source_leaf, &info);
                int target_guard = -1;
                if (source_guard < 0) {
                    status = -1;
                } else if ((flags & 1u) != 0 && exists == 0 &&
                           (target.st_dev != info.st_dev || target.st_ino != info.st_ino)) {
                    target_guard = lock_delete_target(destination_parent, destination_leaf,
                                                      &target);
                    if (target_guard < 0)
                        status = -1;
                }
                if (status == 0) {
                    char *updated[FILE_TABLE_SIZE] = {0};
                    if (!prepare_renamed_paths(source, destination, updated)) {
                        status = -1;
                    } else {
                        /* A rename between distinct hardlinks of one inode
                         * succeeds as a Linux no-op. Do not move the entry
                         * alias or update open HANDLE paths in that case. */
                        const bool hardlink_noop = exists == 0 &&
                            info.st_dev == target.st_dev &&
                            info.st_ino == target.st_ino &&
                            strcmp(source_leaf, rename_leaf) != 0 &&
                            strcmp(rename_leaf, destination_leaf) == 0;
                        const bool same_entry_noop =
                            exists == 0 && info.st_dev == target.st_dev &&
                            info.st_ino == target.st_ino &&
                            strcmp(source_leaf, rename_leaf) == 0;
                        if (hardlink_noop || same_entry_noop) {
                            status = 0;
                            finish_renamed_paths(updated, false);
                        } else {
                            struct dos83_move_txn transaction;
                            const bool replacing = exists == 0 &&
                                (info.st_dev != target.st_dev ||
                                 info.st_ino != target.st_ino);
                            if (!dos83_move_begin(root, resolved_source,
                                                  resolved_destination,
                                                  source_parent, source_leaf,
                                                  destination_parent, rename_leaf,
                                                  &info, replacing, &transaction)) {
                                status = -1;
                            } else {
                                struct stat current;
                                if (fstatat(source_parent, source_leaf, &current,
                                            AT_SYMLINK_NOFOLLOW) != 0 ||
                                    current.st_dev != info.st_dev ||
                                    current.st_ino != info.st_ino) {
                                    errno = EBUSY;
                                    status = -1;
                                } else {
                                    status = (int)syscall(SYS_renameat2,
                                              source_parent, source_leaf,
                                              destination_parent, rename_leaf,
                                              (flags & 1u) == 0 ? RENAME_NOREPLACE : 0);
                                }
                                const int rename_error = errno;
                                if (status == 0)
                                    dos83_test_crash("after-rename");
                                if (!dos83_move_end(&transaction, status == 0)) {
                                    status = -1;
                                } else {
                                    errno = rename_error;
                                }
                            }
                            const int rename_error = errno;
                            finish_renamed_paths(updated, status == 0);
                            errno = rename_error;
                        }
                    }
                }
                const int rename_error = errno;
                if (target_guard >= 0)
                    close(target_guard);
                if (source_guard >= 0)
                    close(source_guard);
                errno = rename_error;
            }
        }
    }
    const int error = errno;
    pthread_mutex_unlock(&file_lock);
    close(source_parent);
    close(destination_parent);
    close(root);
    if (status != 0)
        nt_SetLastError(path_error(error, false));
    return status == 0;
}

int32_t NT_MS_ABI nt_MoveFileExA(const char *from, const char *to, uint32_t flags)
{
    char decoded_from[PATH_MAX], decoded_to[PATH_MAX];
    return file_ansi_to_utf8(from, decoded_from) &&
           file_ansi_to_utf8(to, decoded_to) &&
           move_file_utf8(decoded_from, decoded_to, flags);
}

enum { CRT_APPEND = 0x0008, CRT_TEXT = 0x4000, CRT_BINARY = 0x8000 };
static _Atomic int default_mode = CRT_TEXT;
static int default_commit;

int *NT_MS_ABI nt_p_commode(void)
{
    return &default_commit;
}

int NT_MS_ABI nt_set_fmode(int mode)
{
    if (mode != CRT_TEXT && mode != CRT_BINARY) {
        errno = EINVAL;
        return EINVAL;
    }
    atomic_store(&default_mode, mode);
    return 0;
}

struct stream_mode {
    char host[3];
    int flags;
    bool text, readable, writable, explicit_translation;
    bool commit;
};

static bool parse_mode(const char *mode, struct stream_mode *result)
{
    if (mode == NULL || (*mode != 'r' && *mode != 'w' && *mode != 'a'))
        return false;
    const char kind = *mode++;
    bool update = false;
    int translation = 0;
    char commit = 0;
    for (; *mode != '\0'; ++mode) {
        if (*mode == '+' && !update)
            update = true;
        else if ((*mode == 'b' || *mode == 't') && translation == 0)
            translation = *mode == 'b' ? CRT_BINARY : CRT_TEXT;
        else if ((*mode == 'c' || *mode == 'n') && commit == 0)
            commit = *mode;
        else
            return false;
    }
    const bool readable = kind == 'r' || update;
    const bool writable = kind != 'r' || update;
    const int access = update ? O_RDWR : (readable ? O_RDONLY : O_WRONLY);
    const int creation = kind == 'r' ? 0 : O_CREAT | (kind == 'w' ? O_TRUNC : O_APPEND);
    *result = (struct stream_mode){{kind, update ? '+' : '\0', '\0'},
        access | creation, (translation == 0 ? atomic_load(&default_mode) : translation) == CRT_TEXT,
        readable, writable, translation != 0, commit == 'c' || (commit == 0 && default_commit != 0)};
    return true;
}

struct guest_stream {
    struct guest_stream *next;
    FILE *file;
    struct guest_file *opened;
    struct stream_mode mode;
    bool text_eof;
};

static pthread_mutex_t stream_lock = PTHREAD_MUTEX_INITIALIZER;
static struct guest_stream *streams;
static struct guest_stream standard[3];

static struct guest_stream **find_stream(const void *handle)
{
    struct guest_stream **link = &streams;
    while (*link != NULL && *link != handle)
        link = &(*link)->next;
    return link;
}

void *NT_MS_ABI nt_acrt_iob_func(uint32_t index)
{
    if (index >= sizeof(standard) / sizeof(standard[0])) {
        errno = EINVAL;
        return NULL;
    }
    return &standard[index];
}

static bool set_win_standard_handles(const int fd[3])
{
    uintptr_t prepared[3] = {0};
    bool ok = true;
    pthread_mutex_lock(&file_lock);
    for (size_t i = 0; i < 3; ++i) {
        if (fd[i] < 0)
            continue;
        struct guest_file *slot = new_file();
        if (slot == NULL || next_handle > UINTPTR_MAX - 16) {
            errno = ENOMEM;
            ok = false;
            break;
        }
        const int duplicate = fcntl(fd[i], F_DUPFD_CLOEXEC, 3);
        if (duplicate < 0) {
            ok = false;
            break;
        }
        struct stat info;
        if (fstat(duplicate, &info) != 0) {
            const int error = errno;
            close(duplicate);
            errno = error;
            ok = false;
            break;
        }
        prepared[i] = next_handle;
        next_handle += 16;
        *slot = (struct guest_file){.owner = WIN_HANDLE, .handle = prepared[i], .fd = duplicate,
            .access = i == 0 ? FILE_READ : FILE_WRITE, .share = FILE_READ | FILE_WRITE,
            .device = info.st_dev, .inode = info.st_ino};
    }
    const int error = errno;
    for (size_t i = 0; i < 3; ++i) {
        struct guest_file *file = find_handle(ok ? initial_handles[i] : prepared[i]);
        if (file != NULL)
            close_file(file);
        if (ok)
            initial_handles[i] = standard_handles[i] = prepared[i];
    }
    pthread_mutex_unlock(&file_lock);
    errno = error;
    return ok;
}

bool nt_runtime_set_standard_streams(int input, int output, int error)
{
    const int fd[] = {input, output, error};
    FILE *files_to_attach[3] = {0};
    for (size_t i = 0; i < 3; ++i) {
        if (fd[i] < 0)
            continue;
        const int duplicate = fcntl(fd[i], F_DUPFD_CLOEXEC, 3);
        if (duplicate >= 0)
            files_to_attach[i] = fdopen(duplicate, i == 0 ? "r" : "w");
        if (files_to_attach[i] == NULL) {
            const int cause = errno;
            if (duplicate >= 0)
                close(duplicate);
            errno = cause;
            goto failed;
        }
    }
    if (!set_win_standard_handles(fd))
        goto failed;
    pthread_mutex_lock(&stream_lock);
    for (size_t i = 0; i < 3; ++i) {
        struct guest_stream *stream = &standard[i];
        if (stream->file != NULL) {
            *find_stream(stream) = stream->next;
            fclose(stream->file);
        }
        *stream = (struct guest_stream){.file = files_to_attach[i], .mode = {
            .text = true, .readable = i == 0, .writable = i != 0
        }};
        if (stream->file != NULL) {
            stream->next = streams;
            streams = stream;
        }
    }
    pthread_mutex_unlock(&stream_lock);
    return true;
failed: {
        const int cause = errno;
        for (size_t i = 0; i < 3; ++i) {
            if (files_to_attach[i] != NULL)
                fclose(files_to_attach[i]);
        }
        errno = cause;
        return false;
    }
}

static unsigned int mode_access(struct stream_mode mode)
{
    return (mode.readable ? FILE_READ : 0) | (mode.writable ? FILE_WRITE : 0);
}

static struct guest_stream *attach_stream(struct guest_file *opened, struct stream_mode mode)
{
    struct guest_stream *stream = malloc(sizeof(*stream));
    if (stream == NULL)
        return NULL;
    FILE *file = fdopen(opened->fd, mode.host);
    if (file == NULL) {
        const int error = errno;
        free(stream);
        errno = error;
        return NULL;
    }
    *stream = (struct guest_stream){.file = file, .opened = opened, .mode = mode};
    return stream;
}

static void register_stream(struct guest_stream *stream)
{
    stream->opened->owner = CRT_STREAM;
    pthread_mutex_lock(&stream_lock);
    stream->next = streams;
    streams = stream;
    pthread_mutex_unlock(&stream_lock);
}

void *NT_MS_ABI nt_fopen(const char *input, const char *mode)
{
    struct stream_mode parsed;
    char path[PATH_MAX];
    if (!parse_mode(mode, &parsed)) {
        errno = EINVAL;
        return NULL;
    }
    /* CRT fopen uses the same process ACP as Win32 A, not opportunistic
     * UTF-8. The native resolver receives only validated UTF-8. */
    char utf8[PATH_MAX];
    if (!input) {
        errno = EINVAL;
        return NULL;
    }
    if (!file_ansi_to_utf8(input, utf8)) {
        const uint32_t error = nt_GetLastError();
        errno = error == NT_ERROR_INSUFFICIENT_BUFFER ? ENAMETOOLONG :
                error == NT_ERROR_INVALID_PARAMETER ? EINVAL : EILSEQ;
        return NULL;
    }
    if (!guest_path(utf8, path))
        return NULL;
    const char *resolved = path;
    const int root = duplicate_root(&resolved);
    if (root < 0)
        return NULL;
    pthread_mutex_lock(&file_lock);
    struct guest_file *opened = new_file();
    bool created;
    const int fd = opened != NULL ?
        open_shared(opened, root, resolved, parsed.flags, mode_access(parsed), FILE_READ | FILE_WRITE, &created) : -1;
    int error = errno;
    close(root);
    struct guest_stream *stream = NULL;
    if (fd >= 0) {
        stream = attach_stream(opened, parsed);
        if (stream == NULL) {
            error = errno;
            close(fd);
            release_share_lease(&opened->share_lease_fd);
        } else if ((parsed.flags & O_TRUNC) != 0 && !created && ftruncate(fd, 0) != 0) {
            error = errno;
            fclose(stream->file);
            release_share_lease(&opened->share_lease_fd);
            free(stream);
            stream = NULL;
        } else {
            register_stream(stream);
        }
    }
    pthread_mutex_unlock(&file_lock);
    if (stream == NULL)
        errno = error == EBUSY ? EACCES : error;
    return stream;
}

int NT_MS_ABI nt_open_osfhandle(intptr_t handle, int flags)
{
    if ((flags & ~(CRT_TEXT | CRT_BINARY | CRT_APPEND)) != 0 ||
        (flags & (CRT_TEXT | CRT_BINARY)) == (CRT_TEXT | CRT_BINARY)) {
        errno = EINVAL;
        return -1;
    }
    pthread_mutex_lock(&file_lock);
    struct guest_file *file = find_handle((uintptr_t)handle);
    int result = -1;
    if (file == NULL) {
        errno = EBADF;
    } else {
        int options = (flags & CRT_APPEND) != 0 ? fcntl(file->fd, F_GETFL) : 0;
        if (options >= 0 && ((flags & CRT_APPEND) == 0 ||
                            fcntl(file->fd, F_SETFL, options | O_APPEND) == 0)) {
            file->text = (flags & CRT_BINARY) == 0 &&
                         ((flags & CRT_TEXT) != 0 || atomic_load(&default_mode) == CRT_TEXT);
            file->owner = CRT_DESCRIPTOR;
            result = 3 + (int)(file - files);
        }
    }
    pthread_mutex_unlock(&file_lock);
    return result;
}

static struct guest_file *find_descriptor(int descriptor)
{
    if (descriptor < 3 || descriptor - 3 >= FILE_TABLE_SIZE)
        return NULL;
    struct guest_file *file = &files[descriptor - 3];
    return file->owner == CRT_DESCRIPTOR ? file : NULL;
}

void *NT_MS_ABI nt_fdopen(int descriptor, const char *mode)
{
    struct stream_mode parsed;
    if (!parse_mode(mode, &parsed)) {
        errno = EINVAL;
        return NULL;
    }
    pthread_mutex_lock(&file_lock);
    struct guest_file *file = find_descriptor(descriptor);
    struct guest_stream *stream = NULL;
    if (file == NULL) {
        errno = EBADF;
    } else if ((mode_access(parsed) & ~file->access) != 0) {
        errno = EINVAL;
    } else {
        if (!parsed.explicit_translation)
            parsed.text = file->text;
        stream = attach_stream(file, parsed);
        if (stream != NULL)
            register_stream(stream);
    }
    pthread_mutex_unlock(&file_lock);
    return stream;
}

int NT_MS_ABI nt_close(int descriptor)
{
    pthread_mutex_lock(&file_lock);
    struct guest_file *file = find_descriptor(descriptor);
    const int result = file != NULL ? close_file(file) : -1;
    pthread_mutex_unlock(&file_lock);
    if (file == NULL)
        errno = EBADF;
    return result;
}

int NT_MS_ABI nt_fclose(void *handle)
{
    pthread_mutex_lock(&stream_lock);
    struct guest_stream **link = find_stream(handle);
    struct guest_stream *stream = *link;
    if (stream == NULL) {
        pthread_mutex_unlock(&stream_lock);
        errno = EINVAL;
        return EOF;
    }
    *link = stream->next;
    if (stream->opened == NULL) {
        const int result = fclose(stream->file);
        *stream = (struct guest_stream){0};
        pthread_mutex_unlock(&stream_lock);
        return result;
    }
    pthread_mutex_unlock(&stream_lock);
    pthread_mutex_lock(&file_lock);
    int result = 0;
    if (stream->mode.writable && stream->mode.commit) {
        if (fflush(stream->file) != 0 || fdatasync(fileno(stream->file)) != 0)
            result = EOF;
    }
    if (fclose(stream->file) != 0)
        result = EOF;
    release_share_lease(&stream->opened->share_lease_fd);
    free(stream->opened->path);
    stream->opened->path = NULL;
    stream->opened->owner = FREE_FILE;
    pthread_mutex_unlock(&file_lock);
    free(stream);
    return result;
}

static size_t text_read(struct guest_stream *stream, unsigned char *buffer, size_t bytes)
{
    size_t read = 0;
    while (read < bytes && !stream->text_eof) {
        int byte = fgetc(stream->file);
        if (byte == EOF || byte == 0x1a) {
            stream->text_eof = true;
            break;
        }
        if (byte == '\r') {
            const int next = fgetc(stream->file);
            if (next == '\n')
                byte = '\n';
            else if (next != EOF)
                ungetc(next, stream->file);
        }
        buffer[read++] = (unsigned char)byte;
    }
    return read;
}

size_t NT_MS_ABI nt_fread(void *buffer, size_t size, size_t count, void *handle)
{
    if (size == 0 || count == 0)
        return 0;
    if (buffer == NULL || count > SIZE_MAX / size) {
        errno = EINVAL;
        return 0;
    }
    pthread_mutex_lock(&stream_lock);
    struct guest_stream *stream = *find_stream(handle);
    size_t result = 0;
    if (stream == NULL || !stream->mode.readable)
        errno = EINVAL;
    else if (stream->mode.text)
        result = text_read(stream, buffer, size * count) / size;
    else
        result = fread(buffer, size, count, stream->file);
    pthread_mutex_unlock(&stream_lock);
    return result;
}

static size_t text_write(FILE *file, const unsigned char *buffer, size_t bytes)
{
    size_t written = 0;
    while (written < bytes) {
        const unsigned char byte = buffer[written];
        if ((byte == '\n' && fputc('\r', file) == EOF) || fputc(byte, file) == EOF)
            break;
        ++written;
    }
    return written;
}

size_t NT_MS_ABI nt_fwrite(const void *buffer, size_t size, size_t count, void *handle)
{
    if (size == 0 || count == 0)
        return 0;
    if (buffer == NULL || count > SIZE_MAX / size) {
        errno = EINVAL;
        return 0;
    }
    pthread_mutex_lock(&stream_lock);
    struct guest_stream *stream = *find_stream(handle);
    size_t result = 0;
    if (stream == NULL || !stream->mode.writable)
        errno = EINVAL;
    else if (stream->mode.text)
        result = text_write(stream->file, buffer, size * count) / size;
    else
        result = fwrite(buffer, size, count, stream->file);
    pthread_mutex_unlock(&stream_lock);
    return result;
}

void nt_runtime_flush_streams(void)
{
    pthread_mutex_lock(&stream_lock);
    for (struct guest_stream *stream = streams; stream != NULL; stream = stream->next) {
        if (stream->mode.writable && fflush(stream->file) == 0 && stream->mode.commit)
            fdatasync(fileno(stream->file));
    }
    pthread_mutex_unlock(&stream_lock);
}

_Static_assert(sizeof(struct nt_createfile2_params) == 32, "CREATEFILE2_EXTENDED_PARAMETERS layout");
_Static_assert(sizeof(struct nt_file_attribute_data) == 36, "WIN32_FILE_ATTRIBUTE_DATA layout");
_Static_assert(sizeof(struct nt_find_data_w) == 592, "WIN32_FIND_DATAW layout");

static bool wide_path(const uint16_t *input, char output[PATH_MAX])
{
    if (input == NULL || nt_runtime_wide_length(input, PATH_MAX) == PATH_MAX) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return false;
    }
    if (nt_WideCharToMultiByte(65001, 0x80, input, -1, output, PATH_MAX, NULL, NULL) == 0)
        return false;
    if (strncmp(output, "\\\\?\\", 4) == 0 &&
        ((output[4] >= 'A' && output[4] <= 'Z') ||
         (output[4] >= 'a' && output[4] <= 'z')) &&
        output[5] == ':' && separator(output[6]))
        memmove(output, output + 4, strlen(output + 4) + 1);
    return true;
}

static uint32_t path_result(const char *path, uint32_t size, uint16_t *buffer)
{
    const int32_t required = nt_MultiByteToWideChar(65001, 8, path, -1, NULL, 0);
    if (required == 0 || (uint32_t)required > size)
        return (uint32_t)required;
    if (buffer == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    return (uint32_t)(nt_MultiByteToWideChar(65001, 8, path, -1, buffer, required) - 1);
}

uintptr_t NT_MS_ABI nt_CreateFileW(const uint16_t *path, uint32_t access, uint32_t share,
                                  const void *security, uint32_t disposition, uint32_t flags,
                                  uintptr_t template_file)
{
    char narrow[PATH_MAX];
    return wide_path(path, narrow) ?
           create_file_common(narrow, access, share, security, disposition,
                              flags, template_file) : UINTPTR_MAX;
}

_Static_assert(sizeof(struct nt_io_status_block) == 16 &&
               offsetof(struct nt_io_status_block, information) == 8, "AMD64 IO_STATUS_BLOCK");

static nt_status nt_file_error(uint32_t error)
{
    switch (error) {
    case NT_ERROR_FILE_NOT_FOUND: return (nt_status)UINT32_C(0xc0000034);
    case NT_ERROR_PATH_NOT_FOUND: return (nt_status)UINT32_C(0xc000003a);
    case NT_ERROR_FILE_EXISTS: return (nt_status)UINT32_C(0xc0000035);
    case NT_ERROR_SHARING_VIOLATION: return (nt_status)UINT32_C(0xc0000043);
    case NT_ERROR_LOCK_VIOLATION: return (nt_status)UINT32_C(0xc0000054);
    case NT_ERROR_INVALID_NAME: return (nt_status)UINT32_C(0xc0000033);
    case NT_ERROR_INVALID_HANDLE: return NT_STATUS_INVALID_HANDLE;
    case NT_ERROR_BROKEN_PIPE: return (nt_status)UINT32_C(0xc000014b);
    case NT_ERROR_INVALID_PARAMETER: return NT_STATUS_INVALID_PARAMETER;
    case NT_ERROR_NOT_ENOUGH_MEMORY: return NT_STATUS_NO_MEMORY;
    case NT_ERROR_ACCESS_DENIED: return NT_STATUS_ACCESS_DENIED;
    case NT_ERROR_NOT_SUPPORTED: return NT_STATUS_NOT_SUPPORTED;
    default: return NT_STATUS_UNSUCCESSFUL;
    }
}

nt_status NT_MS_ABI nt_NtCreateFile(uintptr_t *handle, uint32_t access,
    const struct nt_object_attributes *attributes, struct nt_io_status_block *io,
    const int64_t *allocation, uint32_t file_attributes, uint32_t share,
    uint32_t disposition, uint32_t options, const void *ea, uint32_t ea_length)
{
    static const uint32_t win_dispositions[] = {
        0, OPEN_EXISTING, CREATE_NEW, OPEN_ALWAYS, TRUNCATE_EXISTING, CREATE_ALWAYS,
    };
    if (!handle || !io || !attributes || !attributes->name || !attributes->name->buffer)
        return NT_STATUS_ACCESS_VIOLATION;
    const struct nt_guest_unicode_string *name = attributes->name;
    const size_t length = name->length / sizeof(uint16_t);
    if (attributes->size != sizeof(*attributes) || disposition >= sizeof(win_dispositions) / sizeof(*win_dispositions) ||
        (name->length & 1u) || name->length > name->maximum_length || length >= PATH_MAX)
        return NT_STATUS_INVALID_PARAMETER;
    /* Keep the explicitly supported access and create-option subset narrow.
     * In particular do not pretend READ_CONTROL/WRITE_DAC or reparse support. */
    const uint32_t supported_access = UINT32_C(0xc01f0003);
    const uint32_t supported_options = UINT32_C(0x00001060);
    if (!disposition || attributes->root || attributes->security || attributes->qos ||
        (attributes->attributes & ~0x42u) || (allocation && *allocation) || ea || ea_length ||
        (access & ~supported_access) || (options & ~supported_options) || (share & ~7u) ||
        (file_attributes & ~FILE_ATTRIBUTE_NORMAL))
        return NT_STATUS_NOT_SUPPORTED;
    if ((options & 0x20u) && !(access & 0x100000u))
        return NT_STATUS_INVALID_PARAMETER;
    if ((options & 0x1000u) && !(access & 0x10000u))
        return NT_STATUS_ACCESS_DENIED;

    /* Accept explicit DOS device paths \??\C:\..., \??\D:\... etc. and
     * \??\UNC\server\share\... . Both are routed through the ordinary
     * descriptor-backed Win32 resolver: ungranted volumes stay inaccessible. */
    static const uint16_t prefix[] = {'\\', '?', '?', '\\'};
    if (length < 7 || memcmp(name->buffer, prefix, sizeof(prefix)))
        return (nt_status)UINT32_C(0xc000003b); /* STATUS_OBJECT_PATH_SYNTAX_BAD */
    const uint16_t *text = name->buffer;
    const bool dos = (text[4] >= 'C' && text[4] <= 'Z') ||
                     (text[4] >= 'c' && text[4] <= 'z');
    const bool unc = length >= 8 &&
        (text[4] == 'U' || text[4] == 'u') &&
        (text[5] == 'N' || text[5] == 'n') &&
        (text[6] == 'C' || text[6] == 'c') && text[7] == '\\';
    if ((!dos || text[5] != ':' || text[6] != '\\') && !unc)
        return (nt_status)UINT32_C(0xc000003b);
    uint16_t path[PATH_MAX];
    size_t used = 0, first = 4;
    if (unc) {
        path[used++] = '\\';
        path[used++] = '\\';
        first = 8;
    }
    for (size_t i = first; i < length; ++i) {
        if (!text[i])
            return NT_STATUS_INVALID_PARAMETER;
        path[used++] = text[i];
    }
    path[used] = 0;
    uint32_t desired = access & UINT32_C(0xc0000000);
    if (access & 1u)
        desired |= UINT32_C(0x80000000);
    if (access & 2u)
        desired |= UINT32_C(0x40000000);
    if (access & 0x10000u)
        desired |= UINT32_C(0x10000);
    desired |= access & UINT32_C(0x000e0000);
    const uint32_t win_flags = file_attributes |
        ((options & 0x1000u) ? FILE_FLAG_DELETE_ON_CLOSE : 0u);
    const struct security_attributes security = {sizeof(security), NULL, (attributes->attributes & 2u) != 0};
    const uint32_t saved = nt_GetLastError();
    const uintptr_t result = nt_CreateFileW(path, desired, share, &security,
                                            win_dispositions[disposition], win_flags, 0);
    const uint32_t error = nt_GetLastError();
    nt_SetLastError(saved);
    if (result == UINTPTR_MAX)
        return nt_file_error(error);
    uintptr_t action = 1; /* FILE_OPENED */
    if (disposition == 2 || ((disposition == 3 || disposition == 5) && error == NT_ERROR_SUCCESS))
        action = 2; /* FILE_CREATED */
    else if (disposition == 4 || disposition == 5)
        action = 3; /* FILE_OVERWRITTEN */
    *io = (struct nt_io_status_block){NT_STATUS_SUCCESS, action};
    *handle = result;
    return NT_STATUS_SUCCESS;
}

nt_status NT_MS_ABI nt_NtOpenFile(uintptr_t *handle, uint32_t access,
    const struct nt_object_attributes *attributes, struct nt_io_status_block *io,
    uint32_t share, uint32_t options)
{
    return nt_NtCreateFile(handle, access, attributes, io, NULL, 0, share, 1, options, NULL, 0);
}

uintptr_t NT_MS_ABI nt_CreateFile2(const uint16_t *path, uint32_t access, uint32_t share,
                                  uint32_t disposition, const struct nt_createfile2_params *params)
{
    if (params != NULL && (params->size != sizeof(*params) || params->security_qos != 0)) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return UINTPTR_MAX;
    }
    return nt_CreateFileW(path, access, share, params != NULL ? params->security : NULL, disposition,
                          params != NULL ? params->attributes | params->flags : 0,
                          params != NULL ? params->template_file : 0);
}

int32_t NT_MS_ABI nt_CreateDirectoryW(const uint16_t *path, const void *security)
{
    char narrow[PATH_MAX];
    if (security) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    return wide_path(path, narrow) && change_path(narrow, MAKE_DIRECTORY);
}

int32_t NT_MS_ABI nt_RemoveDirectoryW(const uint16_t *path)
{
    char narrow[PATH_MAX];
    return wide_path(path, narrow) && change_path(narrow, REMOVE_DIRECTORY);
}

int32_t NT_MS_ABI nt_DeleteFileW(const uint16_t *path)
{
    char narrow[PATH_MAX];
    return wide_path(path, narrow) && change_path(narrow, REMOVE_FILE);
}

/* A hardlink is a second *name* for one existing regular-file inode.
 * Only the protected private C: grant is authorized. The durable rename
 * WAL has a distinct hardlink intent; every cold recovery must be able to
 * distinguish no publication from publication of the exact original inode.
 * No POSIX path is ever made visible to a remote PE guest. */
static int32_t hardlink_utf8(const char *new_name, const char *existing_name)
{
    char to[PATH_MAX], from[PATH_MAX];
    if (!guest_path(new_name, to) || !guest_path(existing_name, from)) {
        nt_SetLastError(path_error(errno, true));
        return 0;
    }
    if (!private_c_path(from) || !private_c_path(to)) {
        /* Other DOS/UNC roots still require independent per-grant pending
         * and ACL contracts; do not silently cross volume boundaries. */
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    if (nt_fs4_remote_mode())
        return nt_fs4_remote_hardlink(from, to);

    int root = -1, source_parent = -1, target_parent = -1;
    int source_lock = -1, registry = -1, mutation_guard = -1;
    int error = EACCES;
    bool success = false;
    const char *source_relative = from, *target_relative = to;
    char source_leaf[NAME_MAX + 1], target_leaf[NAME_MAX + 1];
    pthread_mutex_lock(&file_lock);
    root = duplicate_root(&source_relative);
    if (root < 0) {
        error = errno;
        goto done;
    }
    int target_root = duplicate_root(&target_relative);
    if (target_root < 0) {
        error = errno;
        goto done;
    }
    struct stat root_info, other_root;
    const bool same_grant =
        fstat(root, &root_info) == 0 &&
        fstat(target_root, &other_root) == 0 &&
        root_info.st_dev == other_root.st_dev &&
        root_info.st_ino == other_root.st_ino;
    close(target_root);
    if (!same_grant) {
        error = EXDEV;
        goto done;
    }
    /* file_lock -> physical WAL -> inode delete lock -> registry lock.
     * The order matches cooperating CreateFile/MoveFile/DeleteFile.
     * WAL guards the namespace throughout intent, link, fsync and alias. */
    /* The mutation entrypoint normalizes its DOS argument itself.
     * Never normalize an already-normalized C: relative name a second
     * time: a PE's current directory could otherwise rebase the gate. */
    mutation_guard = nt_runtime_begin_namespace_mutation(new_name);
    if (mutation_guard < 0) {
        error = errno;
        goto done;
    }
    source_parent = open_parent(root, source_relative, source_leaf);
    if (source_parent < 0) {
        error = errno;
        goto done;
    }
    target_parent = open_parent(root, target_relative, target_leaf);
    if (target_parent < 0) {
        error = errno;
        goto done;
    }
    struct stat original, destination;
    if (fstatat(source_parent, source_leaf, &original,
                AT_SYMLINK_NOFOLLOW) != 0) {
        error = errno;
        goto done;
    }
    if (!S_ISREG(original.st_mode)) {
        error = EACCES;
        goto done;
    }
    if (fstatat(target_parent, target_leaf, &destination,
                AT_SYMLINK_NOFOLLOW) == 0) {
        error = EEXIST;
        goto done;
    }
    if (errno != ENOENT) {
        error = errno;
        goto done;
    }
    if (file_blocks_delete(&original)) {
        error = EBUSY;
        goto done;
    }
    source_lock = lock_delete_target(source_parent, source_leaf, &original);
    if (source_lock < 0) {
        error = errno;
        goto done;
    }
    registry = open_share_registry(&original);
    if (registry < 0) {
        error = errno;
        goto done;
    }
    int locked;
    do {
        locked = flock(registry, LOCK_EX);
    } while (locked < 0 && errno == EINTR);
    if (locked != 0) {
        error = errno;
        goto done;
    }
    struct share_pending_record pending;
    if (!read_share_pending(registry, &pending)) {
        error = errno;
        goto done;
    }
    if (pending.pending) {
        error = EACCES;
        goto done;
    }
    /* Record is synced BEFORE creating the second directory entry. The
     * original and parent identities make replay fail closed if a host
     * writer outside this protocol substituted a path after a crash. */
    struct stat source_dir, target_dir, current;
    if (fstat(source_parent, &source_dir) != 0 ||
        fstat(target_parent, &target_dir) != 0 ||
        fstatat(source_parent, source_leaf, &current,
                AT_SYMLINK_NOFOLLOW) != 0 ||
        current.st_dev != original.st_dev ||
        current.st_ino != original.st_ino) {
        error = EBUSY;
        goto done;
    }
    struct dos83_wal_entry intent = {
        .hardlink = true,
        .root_dev = (uint64_t)root_info.st_dev,
        .root_ino = (uint64_t)root_info.st_ino,
        .file_dev = (uint64_t)original.st_dev,
        .file_ino = (uint64_t)original.st_ino,
        .from_dir_dev = (uint64_t)source_dir.st_dev,
        .from_dir_ino = (uint64_t)source_dir.st_ino,
        .to_dir_dev = (uint64_t)target_dir.st_dev,
        .to_dir_ino = (uint64_t)target_dir.st_ino
    };
    if (snprintf(intent.from, sizeof(intent.from), "%s", source_relative) >=
            (int)sizeof(intent.from) ||
        snprintf(intent.to, sizeof(intent.to), "%s", target_relative) >=
            (int)sizeof(intent.to)) {
        error = ENAMETOOLONG;
        goto done;
    }
    struct dos83_wal wal = {.fd = mutation_guard, .directory = -1};
    if (!wal_write(&wal, &intent)) {
        error = errno;
        goto done;
    }
    dos83_test_crash("hardlink-after-wal");
    /* linkat without SYMLINK_FOLLOW never traverses a final source link.
     * Source is reverified while the real inode's flock is held. */
    if (fstatat(source_parent, source_leaf, &current,
                AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(current.st_mode) ||
        current.st_dev != original.st_dev ||
        current.st_ino != original.st_ino ||
        linkat(source_parent, source_leaf,
               target_parent, target_leaf, 0) != 0) {
        error = errno ? errno : EUCLEAN;
        goto done; /* Leave durable intent for cold recovery. */
    }
    dos83_test_crash("hardlink-after-link");
    if (fstatat(target_parent, target_leaf, &current,
                AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(current.st_mode) ||
        current.st_dev != original.st_dev ||
        current.st_ino != original.st_ino) {
        error = EUCLEAN;
        goto done;
    }
    if (!wal_sync_pinned(source_lock, false)) {
        error = errno;
        goto done;
    }
    dos83_test_crash("hardlink-after-inode-fsync");
    if (!wal_sync_pinned(target_parent, true)) {
        error = errno;
        goto done;
    }
    dos83_test_crash("hardlink-after-parent-fsync");
    char alias[14] = {0};
    if (!dos83_assign_at(target_parent, target_leaf, alias)) {
        error = errno ? errno : EUCLEAN;
        goto done;
    }
    dos83_test_crash("hardlink-after-alias");
    if (!wal_clear(&wal)) {
        error = errno;
        goto done;
    }
    dos83_test_crash("hardlink-after-wal-clear");
    success = true;

done:
    /* A failed fsync or ambiguous inode leaves the intent visible. Never
     * force-truncate the WAL or remove a name without knowing its identity. */
    if (registry >= 0)
        close(registry);
    if (source_lock >= 0)
        close(source_lock);
    if (target_parent >= 0)
        close(target_parent);
    if (source_parent >= 0)
        close(source_parent);
    nt_runtime_end_namespace_mutation(mutation_guard);
    if (root >= 0)
        close(root);
    pthread_mutex_unlock(&file_lock);
    if (!success)
        nt_SetLastError(path_error(error, false));
    return success;
}

int32_t NT_MS_ABI nt_CreateHardLinkW(const uint16_t *new_name,
                                     const uint16_t *existing_name,
                                     const void *security)
{
    if (security != NULL) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    char target[PATH_MAX], source[PATH_MAX];
    return wide_path(new_name, target) &&
           wide_path(existing_name, source) &&
           hardlink_utf8(target, source);
}

int32_t NT_MS_ABI nt_CreateHardLinkA(const char *new_name,
                                     const char *existing_name,
                                     const void *security)
{
    if (security != NULL) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    char target[PATH_MAX], source[PATH_MAX];
    return file_ansi_to_utf8(new_name, target) &&
           file_ansi_to_utf8(existing_name, source) &&
           hardlink_utf8(target, source);
}

int32_t NT_MS_ABI nt_MoveFileExW(const uint16_t *source, const uint16_t *destination, uint32_t flags)
{
    char from[PATH_MAX], to[PATH_MAX];
    return wide_path(source, from) && wide_path(destination, to) && move_file_utf8(from, to, flags);
}

int32_t NT_MS_ABI nt_MoveFileW(const uint16_t *source, const uint16_t *destination)
{
    return nt_MoveFileExW(source, destination, 0);
}

int32_t NT_MS_ABI nt_CopyFileW(const uint16_t *source, const uint16_t *destination,
                              int32_t fail_if_exists)
{
    char from[PATH_MAX], to[PATH_MAX];
    return wide_path(source, from) && wide_path(destination, to) &&
           copy_file_common(from, to, fail_if_exists, NULL, NULL, NULL);
}

uint32_t NT_MS_ABI nt_GetLogicalDrives(void)
{
    pthread_mutex_lock(&root_lock);
    uint32_t bits = drive_root >= 0 ? UINT32_C(1) << 2 : 0;
    for (unsigned int letter = 3; letter < 26; ++letter)
        if (drive_roots[letter].active)
            bits |= UINT32_C(1) << letter;
    pthread_mutex_unlock(&root_lock);
    return bits;
}

uint32_t NT_MS_ABI nt_GetDriveTypeW(const uint16_t *input)
{
    if (!input) {
        pthread_mutex_lock(&root_lock);
        const uint32_t result = guest_cwd[0] == '@' ? 4u :
                                guest_cwd[1] == ':' ? 3u : drive_root >= 0 ? 3u : 1u;
        pthread_mutex_unlock(&root_lock);
        return result;
    }
    char path[PATH_MAX], relative[PATH_MAX];
    if (!wide_path(input, path) || !normalize_path(path, relative, true))
        return 1; /* DRIVE_NO_ROOT_DIR, never infer a host mount. */
    const char *part = relative[0] ? relative : ".";
    const int root = duplicate_root(&part);
    if (root < 0)
        return 1;
    close(root);
    return strncmp(relative, "@UNC:/", 6) == 0 ? 4u : 3u; /* REMOTE / FIXED */
}

uint32_t NT_MS_ABI nt_GetCurrentDirectoryW(uint32_t size, uint16_t *buffer)
{
    char path[PATH_MAX + 3];
    pthread_mutex_lock(&root_lock);
    copy_dos_path(guest_cwd, path, sizeof(path));
    pthread_mutex_unlock(&root_lock);
    return path_result(path, size, buffer);
}

int32_t NT_MS_ABI nt_SetCurrentDirectoryW(const uint16_t *path)
{
    char narrow[PATH_MAX], canonical[PATH_MAX + 3], relative[PATH_MAX];
    if (!wide_path(path, narrow))
        return 0;
    const int fd = nt_runtime_open_guest_directory(narrow, canonical, sizeof(canonical));
    if (fd < 0 || !normalize_path(canonical, relative, true)) {
        const int error = errno;
        if (fd >= 0)
            close(fd);
        nt_SetLastError(path_error(error, true));
        return 0;
    }
    /* Linux flock locks belong to an open-file description, not to a PID.
     * Keep this fd alive across child processes and prevent another NT
     * worker from deleting/renaming the directory until CWD changes.
     * A concurrent protected rename wins by holding LOCK_EX first. */
    if (flock(fd, LOCK_SH | LOCK_NB) != 0) {
        const int error = errno == EWOULDBLOCK || errno == EAGAIN ? EBUSY : errno;
        close(fd);
        nt_SetLastError(path_error(error, true));
        return 0;
    }
    pthread_mutex_lock(&root_lock);
    const int previous = guest_cwd_fd;
    guest_cwd_fd = fd;
    strcpy(guest_cwd, relative);
    if (relative[0] == '\0') {
        guest_drive_cwds['C' - 'A'][0] = '\0';
    } else if (relative[0] >= 'D' && relative[0] <= 'Z' && relative[1] == ':') {
        strcpy(guest_drive_cwds[relative[0] - 'A'], relative);
    } else if (relative[0] != '@') {
        strcpy(guest_drive_cwds['C' - 'A'], relative);
    }
    pthread_mutex_unlock(&root_lock);
    if (previous >= 0)
        close(previous);
    return 1;
}

uint32_t NT_MS_ABI nt_GetFullPathNameW(const uint16_t *path, uint32_t size, uint16_t *buffer,
                                      uint16_t **leaf)
{
    char narrow[PATH_MAX], relative[PATH_MAX], absolute[PATH_MAX + 3];
    if (leaf != NULL)
        *leaf = NULL;
    if (!wide_path(path, narrow))
        return 0;
    if (!normalize_path(narrow, relative, true) || !copy_dos_path(relative, absolute, sizeof(absolute))) {
        nt_SetLastError(path_error(errno, true));
        return 0;
    }
    const uint32_t length = path_result(absolute, size, buffer);
    if (length != 0 && length < size && leaf != NULL && relative[0] != '\0') {
        size_t index = length;
        while (index > 0 && buffer[index - 1] != '\\')
            --index;
        *leaf = buffer + index;
    }
    return length;
}

/* The A path APIs decode the advertised Windows process ACP once.
 * Host/native paths remain UTF-8; callers of W never take this route. */
static bool file_ansi_to_wide(const char *path, uint16_t result[PATH_MAX])
{
    if (!path) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return false;
    }
    return nt_MultiByteToWideChar(nt_GetACP(), 0, path, -1,
                                  result, PATH_MAX) != 0;
}

/* Forward: path output conversion is shared with GetLongPathNameA. */
static uint32_t file_path_acp_output(const uint16_t *wide, char *buffer,
                                     uint32_t size);

uint32_t NT_MS_ABI nt_GetCurrentDirectoryA(uint32_t size, char *buffer)
{
    uint16_t path[PATH_MAX + 16];
    if (nt_GetCurrentDirectoryW(PATH_MAX + 16, path) == 0)
        return 0;
    return file_path_acp_output(path, buffer, size);
}

int32_t NT_MS_ABI nt_SetCurrentDirectoryA(const char *path)
{
    uint16_t wide[PATH_MAX];
    return file_ansi_to_wide(path, wide) && nt_SetCurrentDirectoryW(wide);
}

uint32_t NT_MS_ABI nt_GetFullPathNameA(const char *path, uint32_t size,
                                      char *buffer, char **leaf)
{
    uint16_t wide_path[PATH_MAX], dos[PATH_MAX + 16];
    if (leaf)
        *leaf = NULL;
    if (!file_ansi_to_wide(path, wide_path))
        return 0;
    const uint32_t count = nt_GetFullPathNameW(wide_path, PATH_MAX + 16, dos, NULL);
    if (!count || count >= PATH_MAX + 16) {
        if (count)
            nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    const uint32_t bytes = file_path_acp_output(dos, buffer, size);
    if (bytes && bytes < size && leaf && buffer) {
        char *base = strrchr(buffer, '\\');
        *leaf = base && base[1] != 0 ? base + 1 : NULL;
    }
    return bytes;
}

/* GetLongPathName performs an actual case-insensitive, component-by-
 * component directory lookup inside the granted Linux root. It does not
 * silently follow symlinks or treat guessed DOS 8.3 aliases as real names.
 * An ambiguous Unicode fold fails instead of picking an arbitrary inode. */
static bool canonical_existing_guest_path(const char *input,
                                          char output[PATH_MAX + 16])
{
    char normalized[PATH_MAX];
    if (!normalize_path(input, normalized, true))
        return false;
    const char *relative = normalized[0] ? normalized : ".";
    int directory = duplicate_root(&relative);
    if (directory < 0)
        return false;
    if (strcmp(relative, ".") == 0) {
        const bool ok = copy_dos_path(normalized, output, PATH_MAX + 16);
        close(directory);
        return ok;
    }
    const size_t normalized_len = strlen(normalized);
    const size_t relative_len = strlen(relative);
    if (relative_len > normalized_len ||
        strcmp(normalized + normalized_len - relative_len, relative) != 0) {
        close(directory);
        errno = EINVAL;
        return false;
    }
    char canonical[PATH_MAX];
    size_t used = normalized_len - relative_len;
    memcpy(canonical, normalized, used);
    if (used && canonical[used - 1] != '/')
        canonical[used++] = '/';
    const char *cursor = relative;
    for (;;) {
        const char *slash = strchr(cursor, '/');
        const size_t count = slash ? (size_t)(slash - cursor) : strlen(cursor);
        if (count == 0 || count > NAME_MAX) {
            close(directory);
            errno = EINVAL;
            return false;
        }
        char asked[NAME_MAX + 1], actual[NAME_MAX + 1];
        memcpy(asked, cursor, count);
        asked[count] = '\0';
        const int found = resolve_name(directory, asked, actual);
        if (found <= 0) {
            const int error = found == 0 ? ENOENT : errno;
            close(directory);
            errno = error;
            return false;
        }
        const size_t length = strlen(actual);
        if (used + length + 2 > sizeof(canonical)) {
            close(directory);
            errno = ENAMETOOLONG;
            return false;
        }
        memcpy(canonical + used, actual, length);
        used += length;
        if (!slash) {
            struct stat entry;
            const int ok = fstatat(directory, actual, &entry,
                                   AT_SYMLINK_NOFOLLOW);
            const int error = errno;
            close(directory);
            if (ok != 0) {
                errno = error;
                return false;
            }
            break;
        }
        canonical[used++] = '/';
        const int next = confined_open_raw(directory, actual,
                                           O_PATH | O_DIRECTORY, 0);
        const int error = errno;
        close(directory);
        if (next < 0) {
            errno = error;
            return false;
        }
        directory = next;
        cursor = slash + 1;
    }
    canonical[used] = '\0';
    return copy_dos_path(canonical, output, PATH_MAX + 16);
}

uint32_t NT_MS_ABI nt_GetLongPathNameW(const uint16_t *input, uint16_t *buffer,
                                       uint32_t size)
{
    char narrow[PATH_MAX], resolved[PATH_MAX + 16];
    if (!wide_path(input, narrow))
        return 0;
    if (!canonical_existing_guest_path(narrow, resolved)) {
        nt_SetLastError(path_error(errno, false));
        return 0;
    }
    return path_result(resolved, size, buffer);
}

/* Windows file API A boundaries use the process ACP for both input and
 * returned path bytes. The underlying guest paths are always UTF-8 and
 * W calls preserve unambiguous UTF-16. The CRT fopen boundary now follows
 * the same explicit ACP rule. */
static uint32_t file_path_acp_output(const uint16_t *wide, char *buffer,
                                     uint32_t size)
{
    const int32_t required = nt_WideCharToMultiByte(nt_GetACP(), 0,
                                                     wide, -1, NULL, 0,
                                                     NULL, NULL);
    if (required <= 0)
        return 0;
    if (size < (uint32_t)required)
        return (uint32_t)required;
    if (!buffer) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (nt_WideCharToMultiByte(nt_GetACP(), 0, wide, -1,
                               buffer, (int32_t)size, NULL, NULL) <= 0)
        return 0;
    return (uint32_t)required - 1;
}

uint32_t NT_MS_ABI nt_GetLongPathNameA(const char *input, char *buffer,
                                       uint32_t size)
{
    uint16_t narrow_as_wide[PATH_MAX], output[PATH_MAX + 16];
    if (!input) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (nt_MultiByteToWideChar(nt_GetACP(), 0, input, -1,
                                narrow_as_wide, PATH_MAX) <= 0)
        return 0;
    if (!nt_GetLongPathNameW(narrow_as_wide, output, PATH_MAX + 16))
        return 0;
    return file_path_acp_output(output, buffer, size);
}

/* Resolve each component to a native inode before allocating its
 * persistent 8.3 alias. The xattr is attached to the original Linux file,
 * never a copy or user-visible shortcut. Supported aliases are immediately
 * available to the normal no-follow directory resolver. */
static bool short_existing_guest_path(const char *input,
                                      char output[PATH_MAX + 16])
{
    char dos[PATH_MAX + 16], canonical[PATH_MAX];
    if (!canonical_existing_guest_path(input, dos) ||
        !normalize_path(dos, canonical, true))
        return false;
    const char *relative = canonical[0] ? canonical : ".";
    int directory = duplicate_root(&relative);
    if (directory < 0)
        return false;
    if (strcmp(relative, ".") == 0) {
        const bool result = copy_dos_path(canonical, output, PATH_MAX + 16);
        close(directory);
        return result;
    }
    const size_t count = strlen(canonical), suffix = strlen(relative);
    if (suffix > count) {
        close(directory);
        errno = EINVAL;
        return false;
    }
    char shortname[PATH_MAX];
    size_t used = count - suffix;
    memcpy(shortname, canonical, used);
    const char *cursor = relative;
    for (;;) {
        const char *slash = strchr(cursor, '/');
        const size_t length = slash ? (size_t)(slash - cursor) : strlen(cursor);
        if (!length || length > NAME_MAX) {
            close(directory);
            errno = EINVAL;
            return false;
        }
        char name[NAME_MAX + 1], alias[14] = {0};
        memcpy(name, cursor, length);
        name[length] = 0;
        if (!dos83_assign_at(directory, name, alias)) {
            const int error = errno;
            close(directory);
            errno = error;
            return false;
        }
        const size_t alias_length = strlen(alias);
        if (used + alias_length + 2 >= sizeof(shortname)) {
            close(directory);
            errno = ENAMETOOLONG;
            return false;
        }
        memcpy(shortname + used, alias, alias_length);
        used += alias_length;
        if (!slash) {
            close(directory);
            break;
        }
        shortname[used++] = '/';
        int next = confined_open_raw(directory, name, O_PATH | O_DIRECTORY, 0);
        const int error = errno;
        close(directory);
        if (next < 0) {
            errno = error;
            return false;
        }
        directory = next;
        cursor = slash + 1;
    }
    shortname[used] = 0;
    return copy_dos_path(shortname, output, PATH_MAX + 16);
}

uint32_t NT_MS_ABI nt_GetShortPathNameW(const uint16_t *input, uint16_t *buffer,
                                        uint32_t size)
{
    char narrow[PATH_MAX], dos[PATH_MAX + 16];
    if (!wide_path(input, narrow))
        return 0;
    if (!short_existing_guest_path(narrow, dos)) {
        nt_SetLastError(path_error(errno, false));
        return 0;
    }
    return path_result(dos, size, buffer);
}

uint32_t NT_MS_ABI nt_GetShortPathNameA(const char *input, char *buffer,
                                        uint32_t size)
{
    uint16_t narrow_as_wide[PATH_MAX], output[PATH_MAX + 16];
    if (!input) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (nt_MultiByteToWideChar(nt_GetACP(), 0, input, -1,
                                narrow_as_wide, PATH_MAX) <= 0)
        return 0;
    if (!nt_GetShortPathNameW(narrow_as_wide, output, PATH_MAX + 16))
        return 0;
    return file_path_acp_output(output, buffer, size);
}

/* Forward declaration: HANDLE duplication is implemented below. */
static int duplicate_handle(uintptr_t handle, unsigned int access);

/* Read-only NT SECURITY_DESCRIPTOR_RELATIVE derived from the Linux owner,
 * group and mode bits. Synthetic S-1-22-{1,2} Unix IDs are documented;
 * this is NOT an NTFS access-control engine or an ACL setter. */
static void security_le16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void security_le32(uint8_t *p, uint32_t value)
{
    for (int i = 0; i != 4; ++i)
        p[i] = (uint8_t)(value >> (8 * i));
}

static size_t security_sid(uint8_t *p, uint8_t authority, uint32_t kind, uint32_t identity)
{
    memset(p, 0, kind ? 16u : 12u);
    p[0] = 1; /* SID_REVISION */
    p[1] = kind ? 2u : 1u;
    p[7] = authority;
    if (kind) {
        security_le32(p + 8, kind);
        security_le32(p + 12, identity);
        return 16;
    }
    security_le32(p + 8, identity);
    return 12;
}

static uint32_t security_rights(mode_t bits)
{
    uint32_t rights = 0;
    if (bits & 4u)
        rights |= 0x00000081u; /* FILE_READ_DATA | FILE_READ_ATTRIBUTES */
    if (bits & 2u)
        rights |= 0x00000106u; /* FILE_WRITE_DATA | FILE_APPEND_DATA | WRITE_ATTRIBUTES */
    if (bits & 1u)
        rights |= 0x00000020u; /* FILE_EXECUTE / FILE_TRAVERSE */
    return rights;
}

static size_t security_allow_ace(uint8_t *p, uint32_t mask,
                                 uint8_t authority, uint32_t kind, uint32_t identity)
{
    const size_t sid_length = kind ? 16u : 12u;
    p[0] = 0; /* ACCESS_ALLOWED_ACE_TYPE */
    p[1] = 0;
    security_le16(p + 2, (uint16_t)(8u + sid_length));
    security_le32(p + 4, mask);
    (void)security_sid(p + 8, authority, kind, identity);
    return 8u + sid_length;
}

static int32_t security_descriptor_from_fd(int fd, uint32_t information,
                                         void *descriptor, uint32_t size, uint32_t *needed)
{
    if (needed == NULL || information == 0) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    if ((information & ~7u) != 0) {
        /* SACL requests need an explicit privilege model which this
         * user-space adapter cannot currently claim to implement. */
        nt_SetLastError((information & 8u) ? NT_ERROR_ACCESS_DENIED :
                        NT_ERROR_NOT_SUPPORTED);
        return 0;
    }

    /* Prefer a managed NT SD on this pinned inode. Its owner/group/DACL
     * are never silently overwritten by a POSIX mode projection. An
     * invalid or corrupted record fails closed, including on hardlink
     * aliases of the same physical inode. */
    uint8_t *persisted=malloc(NT_ACL_SD_MAX_BYTES);
    if (!persisted) {
        nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    size_t actual=0;
    const int stored=nt_acl_storage_read_fd(
        fd,persisted,NT_ACL_SD_MAX_BYTES,&actual);
    if (stored==NT_ACL_STORAGE_PRESENT) {
        size_t projected=0;
        const int state=nt_acl_project_descriptor(persisted,actual,
                        information,descriptor,size,&projected);
        free(persisted);
        if (projected>UINT32_MAX) {
            nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
            return 0;
        }
        *needed=(uint32_t)projected;
        if (state==NT_ACL_ALLOWED)
            return 1;
        nt_SetLastError(state==NT_ACL_DENIED ?
                        NT_ERROR_INSUFFICIENT_BUFFER :
                        NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    free(persisted);
    if (stored!=NT_ACL_STORAGE_ABSENT) {
        nt_SetLastError(NT_ERROR_ACCESS_DENIED);
        return 0;
    }

    struct stat st;
    const int status = fstat(fd, &st);
    const int stat_error = errno;
    if (status == 0 && (S_ISREG(st.st_mode) || S_ISDIR(st.st_mode))) {
        /* POSIX extended ACLs are not representable by the three mode
         * ACEs below. Detect them through the already-authorized FD and
         * fail closed rather than fabricate an incomplete NT DACL. */
        char proc_fd[64];
        const int name_len = snprintf(proc_fd, sizeof(proc_fd),
                                      "/proc/self/fd/%d", fd);
        uint8_t probe;
        ssize_t acl = -1;
        int acl_error = ENAMETOOLONG;
        if (name_len > 0 && (size_t)name_len < sizeof(proc_fd)) {
            acl = getxattr(proc_fd, "system.posix_acl_access", &probe, 1);
            acl_error = errno;
        }
        if (acl >= 0 || acl_error == ERANGE ||
            (acl_error != ENODATA && acl_error != ENOTSUP &&
             acl_error != EOPNOTSUPP)) {
            nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
            return 0;
        }
    }
    if (status < 0 || (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode))) {
        nt_SetLastError(status < 0 ? path_error(stat_error, false) :
                        NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    const uint32_t total = 20u + ((information & 1u) ? 16u : 0u) +
        ((information & 2u) ? 16u : 0u) + ((information & 4u) ? 76u : 0u);
    *needed = total;
    if (!descriptor || size < total) {
        nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }

    uint8_t bytes[128] = {0};
    bytes[0] = 1; /* SECURITY_DESCRIPTOR_REVISION */
    security_le16(bytes + 2, UINT16_C(0x8000) |
                  ((information & 4u) ? UINT16_C(0x0004) : 0u));
    size_t offset = 20u;
    if (information & 1u) {
        security_le32(bytes + 4, (uint32_t)offset);
        offset += security_sid(bytes + offset, 22u, 1u, (uint32_t)st.st_uid);
    }
    if (information & 2u) {
        security_le32(bytes + 8, (uint32_t)offset);
        offset += security_sid(bytes + offset, 22u, 2u, (uint32_t)st.st_gid);
    }
    if (information & 4u) {
        security_le32(bytes + 16, (uint32_t)offset);
        bytes[offset] = 2; /* ACL_REVISION */
        security_le16(bytes + offset + 2, 76u);
        security_le16(bytes + offset + 4, 3u);
        offset += 8u;
        offset += security_allow_ace(bytes + offset,
            security_rights((st.st_mode >> 6) & 7u), 22u, 1u, (uint32_t)st.st_uid);
        offset += security_allow_ace(bytes + offset,
            security_rights((st.st_mode >> 3) & 7u), 22u, 2u, (uint32_t)st.st_gid);
        offset += security_allow_ace(bytes + offset,
            security_rights(st.st_mode & 7u), 1u, 0u, 0u); /* Everyone S-1-1-0 */
    }
    if (offset != total) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    memcpy(descriptor, bytes, total);
    return 1;
}

/* The authenticated broker has already checked READ_CONTROL; it may
 * query the exact opened inode even when a Windows HANDLE has no DATA_READ
 * permission. Never expose the resulting Linux FD to the guest process. */
int32_t nt_runtime_fs4_query_security_handle(uintptr_t handle,
                  uint32_t information,void *descriptor,uint32_t size,
                  uint32_t *needed)
{
    char dos[PATH_MAX];
    int fd=nt_runtime_fs4_pin_security_handle(handle,dos,sizeof(dos));
    if (fd<0) {
        nt_SetLastError(NT_ERROR_INVALID_HANDLE);
        return 0;
    }
    int32_t result=security_descriptor_from_fd(
        fd,information,descriptor,size,needed);
    close(fd);
    return result;
}

/* SetFileSecurity has no descriptor size parameter. Use Linux's safe
 * same-process read syscall to copy only the self-relative components we
 * have verified to be bounded. A bad PE pointer cannot SIGSEGV the
 * storage service, and a guest never controls its own token identity. */
static bool security_guest_copy(const void *guest,size_t offset,
                                void *destination,size_t length)
{
    if (!guest || (uintptr_t)guest>UINTPTR_MAX-offset ||
        (uintptr_t)guest+offset>UINTPTR_MAX-length)
        return false;
    struct iovec local={.iov_base=destination,.iov_len=length};
    struct iovec remote={.iov_base=(void *)((uintptr_t)guest+offset),
                         .iov_len=length};
    return syscall(SYS_process_vm_readv,getpid(),&local,1,
                   &remote,1,0)==(ssize_t)length;
}
static uint32_t security_get32(const uint8_t *p)
{
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|
           ((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static bool security_copy_guest_descriptor(const void *guest,
                                           uint8_t out[2048],
                                           uint32_t *used)
{
    uint8_t header[20]={0};
    if (!used || !security_guest_copy(guest,0,header,sizeof(header)) ||
        header[0]!=1 || header[1]!=0 ||
        (header[3]&0x80u)==0 ||
        (header[2]&4u)==0 || (header[2]&0x10u)!=0 ||
        security_get32(header+12)!=0)
        return false;
    size_t max=20;
    for (int i=0;i<3;i++) {
        const uint32_t offset=security_get32(
            header+(i==2 ? 16 : 4+i*4));
        if (!offset) {
            if (i==2) return false; /* NULL DACL */
            continue;
        }
        if (offset<20 || offset>2040 || (offset&3u))
            return false;
        uint8_t mini[8]={0};
        if (!security_guest_copy(guest,offset,mini,sizeof(mini)))
            return false;
        size_t needed=0;
        if (i==2) {
            needed=(size_t)mini[2]|((size_t)mini[3]<<8);
            if (mini[0]!=2 || needed<8)
                return false;
        } else {
            if (mini[0]!=1 || mini[1]>15)
                return false;
            needed=8u+(size_t)mini[1]*4u;
        }
        if (needed>2048-offset)
            return false;
        if (max<offset+needed)
            max=offset+needed;
    }
    if (!security_guest_copy(guest,0,out,max) ||
        nt_acl_validate_descriptor(out,max)!=NT_ACL_ALLOWED)
        return false;
    *used=(uint32_t)max;
    return true;
}

int32_t NT_MS_ABI nt_SetFileSecurityW(const uint16_t *name,
                                      uint32_t information,
                                      const void *descriptor)
{
    if (information!=4) {
        nt_SetLastError((information&8u) ? NT_ERROR_ACCESS_DENIED :
                       NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    if (!nt_fs4_remote_mode()) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0; /* no ambient UID-based local setter */
    }
    uint8_t sd[2048]={0};
    uint32_t size=0;
    if (!security_copy_guest_descriptor(descriptor,sd,&size)) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    char path[PATH_MAX];
    return wide_path(name,path) &&
           nt_fs4_remote_set_security(path,information,sd,size);
}

int32_t NT_MS_ABI nt_SetFileSecurityA(const char *name,
                                      uint32_t information,
                                      const void *descriptor)
{
    uint16_t wide[PATH_MAX];
    return file_ansi_to_wide(name,wide) &&
           nt_SetFileSecurityW(wide,information,descriptor);
}

nt_status NT_MS_ABI nt_NtSetSecurityObject(uintptr_t handle,
                                            uint32_t information,
                                            const void *descriptor)
{
    if (information!=4)
        return NT_STATUS_NOT_SUPPORTED;
    if (!nt_fs4_remote_handle(handle))
        return NT_STATUS_NOT_SUPPORTED;
    uint8_t sd[2048]={0};
    uint32_t size=0;
    if (!security_copy_guest_descriptor(descriptor,sd,&size))
        return NT_STATUS_INVALID_PARAMETER;
    return nt_fs4_remote_native_set_security(handle,information,sd,size);
}

int32_t NT_MS_ABI nt_GetFileSecurityW(const uint16_t *name, uint32_t information,
                                      void *descriptor, uint32_t size, uint32_t *needed)
{
    if (nt_fs4_remote_mode()) {
        char remote[PATH_MAX];
        return wide_path(name,remote) &&
               nt_fs4_remote_get_security(remote,information,
                                          descriptor,size,needed);
    }
    char narrow[PATH_MAX], path[PATH_MAX];
    if (!wide_path(name, narrow))
        return 0;
    if (!normalize_path(narrow, path, true)) {
        nt_SetLastError(path_error(errno, true));
        return 0;
    }
    const char *relative = path;
    const int root = duplicate_root(&relative);
    if (root < 0) {
        nt_SetLastError(path_error(errno, true));
        return 0;
    }
    const int fd = confined_open(root, *relative ? relative : ".", O_PATH | O_NOFOLLOW, 0);
    const int opened_error = errno;
    close(root);
    if (fd < 0) {
        nt_SetLastError(path_error(opened_error, false));
        return 0;
    }
    const int32_t success = security_descriptor_from_fd(
        fd, information, descriptor, size, needed);
    close(fd);
    return success;
}

nt_status NT_MS_ABI nt_NtQuerySecurityObject(uintptr_t handle, uint32_t information,
                                              void *descriptor, uint32_t length,
                                              uint32_t *needed)
{
    if (!needed)
        return NT_STATUS_ACCESS_VIOLATION;
    if (nt_fs4_remote_handle(handle)) {
        if (!descriptor)
            return NT_STATUS_ACCESS_VIOLATION;
        const uint32_t saved=nt_GetLastError();
        const nt_status status=nt_fs4_remote_native_security(
            handle,information,descriptor,length,needed);
        nt_SetLastError(saved); /* Native queries do not set LastError. */
        return status;
    }
    const int fd = duplicate_handle(handle, FILE_READ);
    if (fd < 0)
        return nt_file_error(path_error(errno, false));

    /* Native NT status and Win32 LastError remain independent. This narrow
     * read-only projection requires FILE_READ until READ_CONTROL exists. */
    const uint32_t previous = nt_GetLastError();
    const int32_t result = security_descriptor_from_fd(fd, information,
                                                        descriptor, length, needed);
    const uint32_t error = nt_GetLastError();
    close(fd);
    nt_SetLastError(previous);
    if (result)
        return NT_STATUS_SUCCESS;
    if (error == NT_ERROR_INSUFFICIENT_BUFFER)
        return (nt_status)UINT32_C(0xc0000023); /* STATUS_BUFFER_TOO_SMALL */
    return nt_file_error(error);
}

int32_t NT_MS_ABI nt_GetFileSecurityA(const char *path, uint32_t information,
                                      void *descriptor, uint32_t size, uint32_t *needed)
{
    uint16_t wide[PATH_MAX];
    return file_ansi_to_wide(path, wide) &&
           nt_GetFileSecurityW(wide, information, descriptor, size, needed);
}

uint32_t NT_MS_ABI nt_GetFileAttributesA(const char *path)
{
    uint16_t wide[PATH_MAX];
    return file_ansi_to_wide(path, wide) ?
           nt_GetFileAttributesW(wide) : UINT32_MAX;
}

int32_t NT_MS_ABI nt_GetFileAttributesExA(const char *path, int32_t level,
                                         struct nt_file_attribute_data *info)
{
    uint16_t wide[PATH_MAX];
    return file_ansi_to_wide(path, wide) &&
           nt_GetFileAttributesExW(wide, level, info);
}

/* Only the meaningful native equivalents of NORMAL and READONLY can be
 * changed here. DIRECTORY, SYSTEM, HIDDEN and NTFS attributes are not
 * Linux chmod flags and must never be silently claimed as supported. */
static int32_t set_file_attributes_utf8(const char *input, uint32_t attributes)
{
    if (nt_fs4_remote_mode()) {
        char name[PATH_MAX];
        if (!guest_path(input,name)) {
            nt_SetLastError(path_error(errno,true));
            return 0;
        }
        return nt_fs4_remote_set_attributes(name,attributes);
    }
    if (!wal_healthy()) {
        nt_SetLastError(NT_ERROR_ACCESS_DENIED);
        return 0;
    }
    if (attributes == 0 || (attributes & ~(WIN_READONLY | WIN_EXTENDED | WIN_NORMAL)) ||
        ((attributes & WIN_NORMAL) && attributes != WIN_NORMAL)) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    char path[PATH_MAX];
    if (!guest_path(input, path)) {
        nt_SetLastError(path_error(errno, true));
        return 0;
    }
    int mutation_guard = -1;
    if (private_c_path(path)) {
        mutation_guard = nt_runtime_begin_namespace_mutation(path);
        if (mutation_guard < 0) {
            nt_SetLastError(path_error(errno ? errno : EUCLEAN, false));
            return 0;
        }
    }
    const char *relative = path;
    const int root = duplicate_root(&relative);
    if (root < 0) {
        const int error = errno;
        nt_runtime_end_namespace_mutation(mutation_guard);
        nt_SetLastError(path_error(error, true));
        return 0;
    }
    if (!wal_namespace_ready(root)) {
        const int cause = errno;
        close(root);
        nt_runtime_end_namespace_mutation(mutation_guard);
        nt_SetLastError(path_error(cause ? cause : EUCLEAN, true));
        return 0;
    }
    const int fd = confined_open(root, relative, O_RDONLY, 0);
    const int open_error = errno;
    close(root);
    if (fd < 0) {
        nt_runtime_end_namespace_mutation(mutation_guard);
        nt_SetLastError(path_error(open_error, false));
        return 0;
    }
    struct stat info;
    int result = fstat(fd, &info);
    if (result == 0 && !S_ISREG(info.st_mode) && !S_ISDIR(info.st_mode)) {
        errno = EACCES;
        result = -1;
    }
    if (result == 0) {
        const bool directory = S_ISDIR(info.st_mode);
        const mode_t original = info.st_mode & 07777;
        const mode_t changed = (attributes & WIN_READONLY) ? original & ~(mode_t)0222 :
                                                                 original | S_IWUSR;
        /* Directory READONLY is Windows metadata, not a POSIX permission
         * change that would prevent creating/removing child files. */
        const uint32_t stored = (attributes & WIN_EXTENDED) |
                                (directory ? attributes & WIN_READONLY : 0u);
        if (!directory && (attributes & WIN_READONLY) == 0 &&
            (result = fchmod(fd, changed)) != 0) {
            /* Preserve errno for the Win32 mapper. */
        } else {
            result = stored ? write_guest_xattr(fd, WIN_ATTR_XATTR, &stored,
                                                sizeof(stored)) :
                              clear_guest_xattr(fd, WIN_ATTR_XATTR);
            if (result == 0 && !directory && (attributes & WIN_READONLY) != 0)
                result = fchmod(fd, changed);
        }
    }
    if (result == 0 && !wal_sync_pinned(fd, S_ISDIR(info.st_mode)))
        result = -1;
    const int error = errno;
    close(fd);
    nt_runtime_end_namespace_mutation(mutation_guard);
    if (result < 0)
        nt_SetLastError(path_error(error, false));
    return result == 0;
}

int32_t NT_MS_ABI nt_SetFileAttributesA(const char *input, uint32_t attributes)
{
    char utf8[PATH_MAX];
    return file_ansi_to_utf8(input, utf8) && set_file_attributes_utf8(utf8, attributes);
}

int32_t NT_MS_ABI nt_SetFileAttributesW(const uint16_t *input, uint32_t attributes)
{
    char narrow[PATH_MAX];
    return wide_path(input, narrow) && set_file_attributes_utf8(narrow, attributes);
}

uint32_t NT_MS_ABI nt_GetTempPathA(uint32_t size, char *buffer)
{
    uint16_t wide[PATH_MAX];
    const uint32_t count = nt_GetTempPathW(PATH_MAX, wide);
    if (count == 0 || count >= PATH_MAX) {
        nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    return file_path_acp_output(wide, buffer, size);
}

static int duplicate_handle(uintptr_t handle, unsigned int access)
{
    pthread_mutex_lock(&file_lock);
    const struct guest_file *file = find_handle(handle);
    int fd = -1;
    if (file == NULL)
        errno = EBADF;
    else if ((access & ~file->access) != 0)
        errno = EACCES;
    else
        fd = fcntl(file->fd, F_DUPFD_CLOEXEC, 3);
    const int error = errno;
    pthread_mutex_unlock(&file_lock);
    errno = error;
    return fd;
}

static int32_t file_result(int fd, bool success)
{
    const int error = errno;
    if (fd >= 0)
        close(fd);
    if (!success)
        nt_SetLastError(path_error(error, false));
    return success;
}

_Static_assert(sizeof(struct nt_overlapped) == 32, "Win64 OVERLAPPED layout");
_Static_assert(offsetof(struct nt_overlapped, event) == 24, "Win64 OVERLAPPED.hEvent offset");

static bool byte_range_valid(uint64_t offset, uint64_t length)
{
    return length != 0 && offset <= INT64_MAX && length <= (uint64_t)INT64_MAX - offset;
}

static bool range_unlocked(int fd, uint64_t offset, uint64_t length, bool write_access)
{
    if (length == 0)
        return true;
    if (!byte_range_valid(offset, length)) {
        errno = EINVAL;
        return false;
    }
    struct flock query = {
        .l_type = write_access ? F_WRLCK : F_RDLCK, .l_whence = SEEK_SET,
        .l_start = (off_t)offset, .l_len = (off_t)length
    };
    if (fcntl(fd, F_OFD_GETLK, &query) < 0)
        return false;
    if (query.l_type != F_UNLCK) {
        errno = EAGAIN;
        return false;
    }
    return true;
}

static bool check_current_lock(int fd, uint32_t length, bool write_access)
{
    if (length == 0)
        return true;
    struct stat info;
    if (fstat(fd, &info) != 0)
        return false;
    if (!S_ISREG(info.st_mode))
        return true;
    const off_t current = lseek(fd, 0, SEEK_CUR);
    if (current < 0)
        return false;
    return range_unlocked(fd, (uint64_t)current, length, write_access);
}

enum { ASYNC_LIMIT = 32, ASYNC_WORKERS = 4, ASYNC_PENDING = NT_ERROR_IO_PENDING };
struct async_request {
    bool occupied, queued;
    /* Per-process ownership: different Win32 HANDLE aliases are distinct
     * cancellation targets even if they refer to the same Linux inode. */
    uintptr_t owner_handle;
    pid_t owner_pid, owner_tid;
    uintptr_t completion_port, completion_key;
    int fd;
    uintptr_t remote_handle; /* duplicated service capability pins I/O lifetime */
    void *buffer;
    uint32_t size;
    off_t offset;
    bool write_access;
    struct nt_overlapped *completion;
    uintptr_t event;
};
static struct async_request async_tasks[ASYNC_LIMIT];
static pthread_mutex_t async_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t async_condition = PTHREAD_COND_INITIALIZER;
static bool async_started;

static void *async_worker_loop(void *argument)
{
    (void)argument;
    for (;;) {
        pthread_mutex_lock(&async_lock);
        size_t index;
        for (;;) {
            index = ASYNC_LIMIT;
            for (size_t i = 0; i < ASYNC_LIMIT; ++i) {
                if (!async_tasks[i].queued)
                    continue;
                /* Serialize jobs from one guest HANDLE. Other handles
                 * may execute in parallel across native Linux workers. */
                bool busy_handle = false;
                for (size_t j = 0; j < ASYNC_LIMIT; ++j)
                    if (i != j && async_tasks[j].occupied &&
                        !async_tasks[j].queued &&
                        async_tasks[j].owner_handle == async_tasks[i].owner_handle &&
                        async_tasks[j].owner_pid == async_tasks[i].owner_pid) {
                        busy_handle = true;
                        break;
                    }
                if (!busy_handle) {
                    index = i;
                    break;
                }
            }
            if (index < ASYNC_LIMIT)
                break;
            pthread_cond_wait(&async_condition, &async_lock);
        }
        struct async_request job = async_tasks[index];
        async_tasks[index].queued = false;
        pthread_mutex_unlock(&async_lock);

        ssize_t result = -1;
        int error = 0;
        if (job.remote_handle) {
            uint32_t transferred = 0;
            const bool success = nt_fs4_remote_io_at(job.remote_handle,
                        job.buffer, job.size, &transferred, job.write_access,
                        (uint64_t)job.offset) != 0;
            error = success ? 0 : (int)nt_GetLastError();
            result = success ? (ssize_t)transferred : -1;
            /* The source guest may have closed its HANDLE, but this
             * independently duplicated capability keeps its OFD lease. */
            (void)nt_fs4_remote_close(job.remote_handle);
        } else {
            if (!range_unlocked(job.fd, (uint64_t)job.offset, job.size, job.write_access)) {
                error = errno;
            } else {
                do {
                    result = job.write_access ?
                        pwrite(job.fd, job.buffer, job.size, job.offset) :
                        pread(job.fd, job.buffer, job.size, job.offset);
                } while (result < 0 && errno == EINTR);
                error = errno;
            }
            close(job.fd);
        }
        const uint32_t status = result >= 0 ? NT_ERROR_SUCCESS :
            job.remote_handle ? (uint32_t)error :
            error == EAGAIN ? NT_ERROR_LOCK_VIOLATION : path_error(error, false);
        pthread_mutex_lock(&async_lock);
        __atomic_store_n(&job.completion->internal_high,
                         result > 0 ? (uintptr_t)result : 0, __ATOMIC_RELAXED);
        __atomic_store_n(&job.completion->internal, status, __ATOMIC_RELEASE);
        async_tasks[index].occupied = false;
        pthread_mutex_unlock(&async_lock);
        if (job.event)
            (void)nt_SetEvent(job.event);
        if (job.completion_port)
            (void)post_iocp_packet(job.completion_port,
                                   result > 0 ? (uint32_t)result : 0,
                                   job.completion_key, job.completion, status);
        pthread_mutex_lock(&async_lock);
        pthread_cond_broadcast(&async_condition);
        pthread_mutex_unlock(&async_lock);
    }
    return NULL;
}

static int32_t begin_overlapped(uintptr_t handle, void *buffer, uint32_t size,
                                struct nt_overlapped *completion, bool write_access)
{
    if (size != 0 && buffer == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const uint64_t offset = (uint64_t)completion->offset_high << 32 | completion->offset;
    if (offset > INT64_MAX || (uint64_t)size > (uint64_t)INT64_MAX - offset) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const bool remote=nt_fs4_remote_handle(handle);
    bool exists=false, enabled=false;
    uintptr_t completion_port=0,completion_key=0;
    if (remote) {
        exists=nt_fs4_remote_valid(handle);
        enabled=exists && nt_fs4_remote_overlapped(handle);
        if (enabled)
            (void)nt_fs4_remote_completion(handle,&completion_port,&completion_key);
    } else {
        pthread_mutex_lock(&file_lock);
        const struct guest_file *entry=find_handle(handle);
        exists=entry!=NULL;
        enabled=exists && entry->overlapped_io;
        if (enabled) {
            completion_port=entry->completion_port;
            completion_key=entry->completion_key;
        }
        pthread_mutex_unlock(&file_lock);
    }
    if (!enabled) {
        nt_SetLastError(exists ? NT_ERROR_NOT_SUPPORTED : NT_ERROR_INVALID_HANDLE);
        return 0;
    }
    int fd=-1;
    uintptr_t remote_copy=0;
    if (remote) {
        remote_copy=nt_fs4_remote_duplicate(handle);
        if (remote_copy==UINTPTR_MAX)
            return 0;
    } else {
        fd=duplicate_handle(handle,write_access ? FILE_WRITE : FILE_READ);
        if (fd<0)
            return file_result(fd,false);
    }
    const uintptr_t event=completion->event & ~(uintptr_t)1;
    if (event && !nt_ResetEvent(event)) {
        if (remote)
            (void)nt_fs4_remote_close(remote_copy);
        else
            close(fd);
        return 0;
    }

    pthread_mutex_lock(&async_lock);
    int slot = -1;
    for (int i = 0; i < ASYNC_LIMIT; ++i) {
        if (async_tasks[i].occupied && async_tasks[i].completion == completion) {
            slot = -2;
            break;
        }
        if (slot == -1 && !async_tasks[i].occupied)
            slot = i;
    }
    if (slot >= 0 && !async_started) {
        size_t launched = 0;
        for (size_t i = 0; i < ASYNC_WORKERS; ++i) {
            pthread_t worker;
            if (pthread_create(&worker, NULL, async_worker_loop, NULL) != 0)
                break;
            pthread_detach(worker);
            ++launched;
        }
        async_started = launched != 0;
        if (!async_started)
            slot = -1;
    }
    if (slot >= 0) {
        async_tasks[slot] = (struct async_request) {
            .occupied = true, .queued = true,
            .owner_handle = handle, .owner_pid = getpid(), .owner_tid = gettid(),
            .completion_port = (completion->event & 1) ? 0 : completion_port,
            .completion_key = completion_key,
            .fd = fd, .remote_handle = remote_copy, .buffer = buffer,
            .size = size, .offset = (off_t)offset, .write_access = write_access,
            .completion = completion, .event = event
        };
        __atomic_store_n(&completion->internal_high, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&completion->internal, ASYNC_PENDING, __ATOMIC_RELEASE);
        pthread_cond_broadcast(&async_condition);
    }
    pthread_mutex_unlock(&async_lock);
    if (slot < 0) {
        if (remote)
            (void)nt_fs4_remote_close(remote_copy);
        else
            close(fd);
        nt_SetLastError(slot == -2 ? NT_ERROR_INVALID_PARAMETER : NT_ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    nt_SetLastError(NT_ERROR_IO_PENDING);
    return 0;
}

/* Regular handles preserve immediate offset completion. FILE_FLAG_OVERLAPPED
 * handles instead use the bounded worker queue; cancellation only handles
 * requests which have not started. IOCP completion is provided for file
 * handles; NT APC completion and dispatched cancellation remain pending. */
static int32_t file_io(uintptr_t handle, void *buffer, uint32_t size,
                      uint32_t *done, struct nt_overlapped *overlap, bool writing)
{
    if (done)
        *done = 0;
    if (nt_fs4_remote_handle(handle)) {
        if (size && !buffer) {
            nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
            return 0;
        }
        if (overlap) {
            if (nt_fs4_remote_overlapped(handle))
                return begin_overlapped(handle,buffer,size,overlap,writing);
            const uint64_t at=(uint64_t)overlap->offset_high<<32 | overlap->offset;
            if (at>INT64_MAX || size>INT64_MAX-at) {
                nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
                return 0;
            }
            const uintptr_t event=overlap->event & ~(uintptr_t)1;
            if (event && !nt_ResetEvent(event))
                return 0;
            uint32_t transferred=0;
            const bool ok=nt_fs4_remote_io_at(handle,buffer,size,&transferred,
                                               writing,at)!=0;
            overlap->internal=ok ? NT_ERROR_SUCCESS : nt_GetLastError();
            overlap->internal_high=transferred;
            if (done) *done=transferred;
            if (event) (void)nt_SetEvent(event);
            return ok;
        }
        if (nt_fs4_remote_overlapped(handle)) {
            nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
            return 0;
        }
        return nt_fs4_remote_io(handle,buffer,size,done,writing);
    }
    if ((done == NULL && overlap == NULL) || (size && buffer == NULL)) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (overlap) {
        /* Preserve fast synchronous completion for existing non-overlapped
         * handles, but dispatch genuinely flagged handles to the worker. */
        pthread_mutex_lock(&file_lock);
        const struct guest_file *opened = find_handle(handle);
        const bool genuinely_async = opened != NULL && opened->overlapped_io;
        pthread_mutex_unlock(&file_lock);
        if (genuinely_async)
            return begin_overlapped(handle, buffer, size, overlap, writing);
        overlap->internal = NT_ERROR_IO_PENDING;
        overlap->internal_high = 0;
        if (overlap->event != 0 && !nt_ResetEvent(overlap->event)) {
            overlap->internal = nt_GetLastError();
            return 0;
        }
    }
    const int fd = duplicate_handle(handle, writing ? FILE_WRITE : FILE_READ);
    if (fd < 0) {
        const uint32_t err = path_error(errno, false);
        if (overlap)
            overlap->internal = err;
        nt_SetLastError(err);
        return 0;
    }
    uint64_t offset = 0;
    if (overlap) {
        offset = (uint64_t)overlap->offset_high << 32 | overlap->offset;
        if (offset > INT64_MAX) {
            close(fd);
            overlap->internal = NT_ERROR_INVALID_PARAMETER;
            nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
            return 0;
        }
    }
    const bool permitted = overlap ? range_unlocked(fd, offset, size, writing) :
                                    check_current_lock(fd, size, writing);
    if (!permitted) {
        const int lock_error = errno;
        close(fd);
        const uint32_t err = lock_error == EAGAIN ? NT_ERROR_LOCK_VIOLATION :
                             path_error(lock_error, false);
        if (overlap) {
            overlap->internal = err;
            if (overlap->event)
                (void)nt_SetEvent(overlap->event);
        }
        nt_SetLastError(err);
        return 0;
    }
    ssize_t count;
    do {
        count = writing ? (overlap ? pwrite(fd, buffer, size, (off_t)offset) :
                                     write(fd, buffer, size)) :
                          (overlap ? pread(fd, buffer, size, (off_t)offset) :
                                     read(fd, buffer, size));
    } while (count < 0 && errno == EINTR);
    if (count == 0 && size && !writing) {
        struct stat info;
        if (fstat(fd, &info) == 0 && S_ISFIFO(info.st_mode)) {
            errno = EPIPE;
            count = -1;
        }
    }
    const int saved_error = errno;
    close(fd);
    if (count < 0) {
        const uint32_t err = path_error(saved_error, false);
        if (overlap) {
            overlap->internal = err;
            if (overlap->event)
                (void)nt_SetEvent(overlap->event);
        }
        nt_SetLastError(err);
        return 0;
    }
    if (done)
        *done = (uint32_t)count;
    if (overlap) {
        overlap->internal = NT_ERROR_SUCCESS;
        overlap->internal_high = (uintptr_t)count;
        if (overlap->event)
            (void)nt_SetEvent(overlap->event);
    }
    return 1;
}

int32_t NT_MS_ABI nt_ReadFile(uintptr_t handle, void *buffer, uint32_t size,
                              uint32_t *done, void *overlap)
{
    return file_io(handle, buffer, size, done, overlap, false);
}

int32_t NT_MS_ABI nt_WriteFile(uintptr_t handle, const void *buffer, uint32_t size,
                               uint32_t *done, void *overlap)
{
    return file_io(handle, (void *)buffer, size, done, overlap, true);
}

/* CancelIoEx is deliberately limited to work not yet handed to the Linux
 * worker: no pthread cancellation, interruption of pwrite, or invented
 * completion. A running request is left alone; ERROR_NOT_FOUND tells the
 * guest that no queued request was cancelled by this call.
 *
 * The file HANDLE (not the inode or guest PID) owns each request. An
 * OVERLAPPED pointer restricts the selection; NULL selects all queued
 * requests issued through this HANDLE, including other guest threads. */
static int32_t cancel_queued_io(uintptr_t handle, struct nt_overlapped *completion,
                                bool issuing_thread_only)
{
    bool exists=false, enabled=false;
    if (nt_fs4_remote_handle(handle)) {
        exists=nt_fs4_remote_valid(handle);
        enabled=exists && nt_fs4_remote_overlapped(handle);
    } else {
        pthread_mutex_lock(&file_lock);
        const struct guest_file *entry=find_handle(handle);
        exists=entry!=NULL;
        enabled=exists && entry->overlapped_io;
        pthread_mutex_unlock(&file_lock);
    }
    if (!enabled) {
        nt_SetLastError(exists ? NT_ERROR_NOT_SUPPORTED : NT_ERROR_INVALID_HANDLE);
        return 0;
    }

    struct async_request cancelled[ASYNC_LIMIT];
    size_t count = 0;
    pthread_mutex_lock(&async_lock);
    for (size_t i = 0; i < ASYNC_LIMIT; ++i) {
        struct async_request *task = &async_tasks[i];
        if (!task->occupied || !task->queued || task->owner_handle != handle ||
            task->owner_pid != getpid() ||
            (issuing_thread_only && task->owner_tid != gettid()) ||
            (completion != NULL && task->completion != completion))
            continue;
        cancelled[count++] = *task;
        task->queued = false;
        task->occupied = false;
        __atomic_store_n(&task->completion->internal_high, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&task->completion->internal, NT_ERROR_OPERATION_ABORTED,
                         __ATOMIC_RELEASE);
    }
    if (count)
        pthread_cond_broadcast(&async_condition);
    pthread_mutex_unlock(&async_lock);

    for (size_t i = 0; i < count; ++i) {
        if (cancelled[i].remote_handle)
            (void)nt_fs4_remote_close(cancelled[i].remote_handle);
        else
            close(cancelled[i].fd);
        if (cancelled[i].event)
            (void)nt_SetEvent(cancelled[i].event);
        if (cancelled[i].completion_port)
            (void)post_iocp_packet(cancelled[i].completion_port, 0,
                                   cancelled[i].completion_key,
                                   cancelled[i].completion,
                                   NT_ERROR_OPERATION_ABORTED);
    }
    if (count == 0) {
        nt_SetLastError(NT_ERROR_NOT_FOUND);
        return 0;
    }
    return 1;
}

/* CancelIo can only affect requests issued by the calling thread,
 * whereas CancelIoEx may select requests from any guest thread. Linux
 * requests already in progress are not interrupted or misreported. */
int32_t NT_MS_ABI nt_CancelIo(uintptr_t handle)
{
    return cancel_queued_io(handle, NULL, true);
}

int32_t NT_MS_ABI nt_CancelIoEx(uintptr_t handle, struct nt_overlapped *completion)
{
    return cancel_queued_io(handle, completion, false);
}

int32_t NT_MS_ABI nt_GetOverlappedResult(uintptr_t handle, struct nt_overlapped *overlap,
                                         uint32_t *done, int32_t wait)
{
    if (!overlap || !done) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (nt_fs4_remote_handle(handle)) {
        if (!nt_fs4_remote_valid(handle)) {
            nt_SetLastError(NT_ERROR_INVALID_HANDLE);
            return 0;
        }
    } else {
        const int fd=duplicate_handle(handle,0);
        if (fd<0)
            return file_result(fd,false);
        close(fd);
    }
    pthread_mutex_lock(&async_lock);
    uintptr_t status = __atomic_load_n(&overlap->internal, __ATOMIC_ACQUIRE);
    while (status == NT_ERROR_IO_PENDING && wait) {
        bool active = false;
        for (size_t i = 0; i < ASYNC_LIMIT; ++i)
            if (async_tasks[i].occupied && async_tasks[i].completion == overlap) {
                active = true;
                break;
            }
        if (!active)
            break;
        pthread_cond_wait(&async_condition, &async_lock);
        status = __atomic_load_n(&overlap->internal, __ATOMIC_ACQUIRE);
    }
    const uintptr_t bytes = __atomic_load_n(&overlap->internal_high, __ATOMIC_RELAXED);
    pthread_mutex_unlock(&async_lock);
    if (status == NT_ERROR_IO_PENDING) {
        nt_SetLastError(NT_ERROR_IO_INCOMPLETE);
        return 0;
    }
    if (status != NT_ERROR_SUCCESS) {
        nt_SetLastError((uint32_t)status);
        return 0;
    }
    *done = (uint32_t)bytes;
    return 1;
}

/* Timed Win32 OVERLAPPED completion. Nonalertable waits share the same
 * condition variable as the original GetOverlappedResult, with no polling.
 * We intentionally reject alertable=TRUE until APC delivery semantics are
 * implemented: reporting success without honoring alertable waits would be
 * a false Windows compatibility claim. */
int32_t NT_MS_ABI nt_GetOverlappedResultEx(uintptr_t handle,
                                           struct nt_overlapped *overlap,
                                           uint32_t *done, uint32_t milliseconds,
                                           int32_t alertable)
{
    if (alertable) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    if (nt_GetOverlappedResult(handle, overlap, done, 0))
        return 1;
    if (nt_GetLastError() != NT_ERROR_IO_INCOMPLETE)
        return 0;
    if (milliseconds == 0) {
        /* Windows distinguishes a zero-time poll (IO_INCOMPLETE) from
         * expiration of an actual timed wait (WAIT_TIMEOUT). */
        nt_SetLastError(NT_ERROR_IO_INCOMPLETE);
        return 0;
    }
    struct timespec deadline = {0};
    const bool finite = milliseconds != UINT32_MAX;
    if (finite) {
        /* Use the host kernel clock rather than the guest Win32 clock
         * wrapper; tests deliberately replace clock_gettime. */
        if (syscall(SYS_clock_gettime, CLOCK_REALTIME, &deadline) != 0) {
            nt_SetLastError(NT_ERROR_GEN_FAILURE);
            return 0;
        }
        deadline.tv_sec += (time_t)(milliseconds / 1000);
        deadline.tv_nsec += (long)(milliseconds % 1000) * 1000000L;
        if (deadline.tv_nsec >= 1000000000L) {
            deadline.tv_nsec -= 1000000000L;
            ++deadline.tv_sec;
        }
    }
    pthread_mutex_lock(&async_lock);
    uintptr_t status = __atomic_load_n(&overlap->internal, __ATOMIC_ACQUIRE);
    int waited = 0;
    while (status == NT_ERROR_IO_PENDING) {
        bool active = false;
        for (size_t i = 0; i < ASYNC_LIMIT; ++i)
            if (async_tasks[i].occupied && async_tasks[i].completion == overlap) {
                active = true;
                break;
            }
        if (!active)
            break;
        waited = finite ? pthread_cond_timedwait(&async_condition, &async_lock,
                                                  &deadline) :
                          pthread_cond_wait(&async_condition, &async_lock);
        status = __atomic_load_n(&overlap->internal, __ATOMIC_ACQUIRE);
        if (waited != 0)
            break;
    }
    pthread_mutex_unlock(&async_lock);
    if (waited != 0 && waited != ETIMEDOUT) {
        nt_SetLastError(NT_ERROR_GEN_FAILURE);
        return 0;
    }
    if (nt_GetOverlappedResult(handle, overlap, done, 0))
        return 1;
    if (nt_GetLastError() == NT_ERROR_IO_INCOMPLETE)
        nt_SetLastError(NT_ERROR_WAIT_TIMEOUT);
    return 0;
}

static int32_t range_lock(uintptr_t handle, uint64_t offset, uint64_t length,
                          bool unlock, bool shared, bool wait)
{
    if (!length || offset > INT64_MAX || length > INT64_MAX ||
        offset > INT64_MAX - length) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const int fd = duplicate_handle(handle, unlock ? 0 : shared ? FILE_READ : FILE_WRITE);
    if (fd < 0)
        return file_result(fd, false);
    struct flock request = {
        .l_type = unlock ? F_UNLCK : shared ? F_RDLCK : F_WRLCK,
        .l_whence = SEEK_SET, .l_start = (off_t)offset, .l_len = (off_t)length
    };
    int status;
    do {
        status = fcntl(fd, wait ? F_OFD_SETLKW : F_OFD_SETLK, &request);
    } while (status < 0 && errno == EINTR && wait);
    const int error = errno;
    close(fd);
    if (status < 0) {
        nt_SetLastError(error == EAGAIN || error == EACCES ? NT_ERROR_LOCK_VIOLATION :
                        error == ENOLCK ? NT_ERROR_LOCK_FAILED : path_error(error, false));
        return 0;
    }
    return 1;
}

int32_t NT_MS_ABI nt_LockFile(uintptr_t handle, uint32_t low, uint32_t high,
                              uint32_t length_low, uint32_t length_high)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_lock(handle, (uint64_t)high << 32 | low,
                                  (uint64_t)length_high << 32 | length_low, false);
    return range_lock(handle, (uint64_t)high << 32 | low,
                      (uint64_t)length_high << 32 | length_low, false, false, false);
}

int32_t NT_MS_ABI nt_UnlockFile(uintptr_t handle, uint32_t low, uint32_t high,
                                uint32_t length_low, uint32_t length_high)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_lock(handle, (uint64_t)high << 32 | low,
                                  (uint64_t)length_high << 32 | length_low, true);
    return range_lock(handle, (uint64_t)high << 32 | low,
                      (uint64_t)length_high << 32 | length_low, true, false, false);
}

int32_t NT_MS_ABI nt_LockFileEx(uintptr_t handle, uint32_t flags, uint32_t reserved,
                                uint32_t low, uint32_t high, struct nt_overlapped *overlap)
{
    if (reserved || (flags & ~3u) || !overlap) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const int32_t ok = range_lock(handle, (uint64_t)overlap->offset_high << 32 | overlap->offset,
                                   (uint64_t)high << 32 | low, false,
                                   (flags & 2u) == 0, (flags & 1u) == 0);
    overlap->internal = ok ? NT_ERROR_SUCCESS : nt_GetLastError();
    overlap->internal_high = 0;
    if (overlap->event)
        (void)nt_SetEvent(overlap->event);
    return ok;
}

int32_t NT_MS_ABI nt_UnlockFileEx(uintptr_t handle, uint32_t reserved,
                                  uint32_t low, uint32_t high, struct nt_overlapped *overlap)
{
    if (reserved || !overlap) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const int32_t ok = range_lock(handle, (uint64_t)overlap->offset_high << 32 | overlap->offset,
                                   (uint64_t)high << 32 | low, true, false, false);
    overlap->internal = ok ? NT_ERROR_SUCCESS : nt_GetLastError();
    overlap->internal_high = 0;
    if (overlap->event)
        (void)nt_SetEvent(overlap->event);
    return ok;
}

/* CopyFile is built on the same guest HANDLE table and path confinement
 * as CreateFile. In particular, OPEN_ALWAYS does not truncate until
 * both descriptors are safely opened and the source/destination inodes
 * have been checked for identity. */
/* CopyFileEx shares exactly the same confined real-Linux file traversal as
 * CopyFile. The callback is a Windows guest function (ms_abi) and must not
 * run with file_lock held: it may invoke Win32 file APIs recursively. */
static bool copy_progress(nt_copy_progress_routine routine, void *context,
                          const int32_t *cancel, int64_t total, int64_t done,
                          uintptr_t from, uintptr_t to, uint32_t reason,
                          bool *quiet, bool *leave_partial, uint32_t *error)
{
    if (cancel && *cancel) {
        *error = NT_ERROR_REQUEST_ABORTED;
        return false;
    }
    if (!routine || *quiet)
        return true;
    const uint32_t action = routine(total, done, total, done, 1, reason, from, to, context);
    if (cancel && *cancel) {
        *error = NT_ERROR_REQUEST_ABORTED;
        return false;
    }
    if (action == 0)
        return true; /* PROGRESS_CONTINUE */
    if (action == 3) {
        *quiet = true;
        return true; /* PROGRESS_QUIET */
    }
    if (action == 2)
        *leave_partial = true; /* PROGRESS_STOP keeps partial output. */
    *error = action == 1 || action == 2 ? NT_ERROR_REQUEST_ABORTED :
             NT_ERROR_INVALID_PARAMETER;
    return false;
}

static int32_t copy_file_common(const char *source, const char *destination,
                                int32_t fail_if_exists,
                                nt_copy_progress_routine progress, void *context,
                                const int32_t *cancel)
{
    const uint32_t generic_read = UINT32_C(0x80000000);
    const uint32_t generic_write = UINT32_C(0x40000000);
    const uintptr_t from = create_file_common(source, generic_read, FILE_READ, NULL,
                                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (from == UINTPTR_MAX)
        return 0;
    /* Capture source metadata before reading: a copy must not lose the
     * original modification time or its native read-only mode. */
    struct stat source_info;
    const int source_fd = duplicate_handle(from, FILE_READ);
    const int stat_result = source_fd >= 0 ? fstat(source_fd, &source_info) : -1;
    const int stat_error = errno;
    if (source_fd >= 0)
        close(source_fd);
    if (stat_result != 0) {
        nt_CloseHandle(from);
        nt_SetLastError(path_error(stat_error, false));
        return 0;
    }

    const uintptr_t to = create_file_common(destination, generic_write, 0, NULL,
                                           fail_if_exists ? CREATE_NEW : OPEN_ALWAYS,
                                           FILE_ATTRIBUTE_NORMAL, 0);
    if (to == UINTPTR_MAX) {
        const uint32_t error = nt_GetLastError();
        nt_CloseHandle(from);
        nt_SetLastError(error);
        return 0;
    }
    const bool created = fail_if_exists || nt_GetLastError() != NT_ERROR_ALREADY_EXISTS;

    /* Hard links and different casings of the same path are equally
     * forbidden as a copy destination: never truncate the source inode. */
    bool identical = false;
    pthread_mutex_lock(&file_lock);
    const struct guest_file *read_file = find_handle(from);
    const struct guest_file *write_file = find_handle(to);
    if (read_file && write_file)
        identical = read_file->device == write_file->device &&
                    read_file->inode == write_file->inode;
    pthread_mutex_unlock(&file_lock);

    uint32_t error = NT_ERROR_SUCCESS;
    int32_t success = 0;
    bool quiet = false, leave_partial = false;
    unsigned char *buffer = NULL;
    if (identical) {
        error = NT_ERROR_ACCESS_DENIED;
    } else if ((buffer = malloc(64u * 1024u)) == NULL) {
        error = NT_ERROR_NOT_ENOUGH_MEMORY;
    } else if (!nt_SetEndOfFile(to)) {
        error = nt_GetLastError();
    } else {
        bool finished = false;
        int64_t transferred = 0;
        /* First switch to the one regular-file data stream. Subsequent
         * progress events report committed bytes after each write chunk. */
        if (copy_progress(progress, context, cancel, source_info.st_size,
                          transferred, from, to, 1u, &quiet,
                          &leave_partial, &error)) {
            for (;;) {
                uint32_t received = 0;
            if (!nt_ReadFile(from, buffer, 64u * 1024u, &received, NULL)) {
                error = nt_GetLastError();
                break;
            }
            if (received == 0) {
                finished = true;
                break;
            }
            uint32_t position = 0;
            while (position < received) {
                uint32_t written = 0;
                if (!nt_WriteFile(to, buffer + position, received - position, &written, NULL)) {
                    error = nt_GetLastError();
                    break;
                }
                if (written == 0) {
                    error = NT_ERROR_GEN_FAILURE;
                    break;
                }
                position += written;
            }
                if (error != NT_ERROR_SUCCESS)
                    break;
                transferred += received;
                if (!copy_progress(progress, context, cancel, source_info.st_size,
                                   transferred, from, to, 0u, &quiet,
                                   &leave_partial, &error))
                    break;
            }
        }
        if (finished && error == NT_ERROR_SUCCESS) {
            const int output_fd = duplicate_handle(to, FILE_WRITE);
            if (output_fd < 0) {
                error = path_error(errno, false);
            } else {
                const struct timespec times[2] = {source_info.st_atim, source_info.st_mtim};
                /* Do not copy setuid/setgid bits: those are Linux process
                 * credentials, not Windows file attributes. */
                const int source_attrs_fd = duplicate_handle(from, FILE_READ);
                const int metadata_ok = source_attrs_fd >= 0 &&
                    copy_guest_xattr(source_attrs_fd, output_fd, WIN_ATTR_XATTR, sizeof(uint32_t)) &&
                    copy_guest_xattr(source_attrs_fd, output_fd, WIN_BIRTH_XATTR, sizeof(uint64_t)) &&
                    fchmod(output_fd, source_info.st_mode & 0777) == 0 &&
                    futimens(output_fd, times) == 0;
                if (source_attrs_fd >= 0)
                    close(source_attrs_fd);
                const int metadata_error = errno;
                close(output_fd);
                if (!metadata_ok)
                    error = path_error(metadata_error, false);
            }
            if (error == NT_ERROR_SUCCESS) {
                if (nt_FlushFileBuffers(to))
                    success = 1;
                else
                    error = nt_GetLastError();
            }
        }
    }
    free(buffer);
    if (!nt_CloseHandle(to) && success) {
        success = 0;
        error = nt_GetLastError();
    }
    if (!nt_CloseHandle(from) && success) {
        success = 0;
        error = nt_GetLastError();
    }
    if (!success) {
        /* A newly created partial destination is not a valid copy. */
        if (created && !leave_partial)
            (void)change_path(destination, REMOVE_FILE);
        nt_SetLastError(error);
    }
    return success;
}

int32_t NT_MS_ABI nt_CopyFileA(const char *source, const char *destination,
                               int32_t fail_if_exists)
{
    char from[PATH_MAX], to[PATH_MAX];
    return file_ansi_to_utf8(source, from) &&
           file_ansi_to_utf8(destination, to) &&
           copy_file_common(from, to, fail_if_exists, NULL, NULL, NULL);
}

int32_t NT_MS_ABI nt_CopyFileExA(const char *source, const char *destination,
                                nt_copy_progress_routine progress, void *context,
                                const int32_t *cancel, uint32_t flags)
{
    /* COPY_FILE_FAIL_IF_EXISTS is implemented; all other flags have
     * different NT semantics and must not be silently ignored. */
    if ((flags & ~1u) != 0) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    if (cancel && *cancel) {
        nt_SetLastError(NT_ERROR_REQUEST_ABORTED);
        return 0;
    }
    char from[PATH_MAX], to[PATH_MAX];
    return file_ansi_to_utf8(source, from) &&
           file_ansi_to_utf8(destination, to) &&
           copy_file_common(from, to, (flags & 1u) != 0,
                            progress, context, cancel);
}

int32_t NT_MS_ABI nt_CopyFileExW(const uint16_t *source, const uint16_t *destination,
                                nt_copy_progress_routine progress, void *context,
                                const int32_t *cancel, uint32_t flags)
{
    char from[PATH_MAX], to[PATH_MAX];
    if ((flags & ~1u) != 0) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    if (cancel && *cancel) {
        nt_SetLastError(NT_ERROR_REQUEST_ABORTED);
        return 0;
    }
    return wide_path(source, from) && wide_path(destination, to) &&
           copy_file_common(from, to, (flags & 1u) != 0, progress, context, cancel);
}

/* Native NTDLL file operations use the same guest HANDLE table and the
 * same underlying Linux open-file description as Win32 ReadFile/WriteFile.
 * A plain offset uses read/write and therefore updates the shared pointer;
 * an explicit non-negative offset uses pread/pwrite. The Windows async
 * event/APC contract is not implemented and must fail explicitly. */
enum { FILE_STANDARD_INFORMATION_CLASS = 5, FILE_DISPOSITION_INFORMATION_CLASS = 13,
       FILE_POSITION_INFORMATION_CLASS = 14, FILE_END_OF_FILE_INFORMATION_CLASS = 20 };

struct nt_file_standard_information {
    int64_t allocation_size, end_of_file;
    uint32_t number_of_links;
    uint8_t delete_pending, directory;
    uint8_t padding[2];
};

struct nt_file_position_information {
    int64_t current_byte_offset;
};

_Static_assert(sizeof(struct nt_file_standard_information) == 24,
               "FILE_STANDARD_INFORMATION x64 layout");
_Static_assert(sizeof(struct nt_file_position_information) == 8,
               "FILE_POSITION_INFORMATION x64 layout");

static nt_status nt_file_complete(struct nt_io_status_block *io, nt_status status, uintptr_t information)
{
    if (io != NULL)
        *io = (struct nt_io_status_block){status, information};
    return status;
}

static nt_status nt_file_errno_status(int error)
{
    if (error == ESPIPE)
        return NT_STATUS_NOT_SUPPORTED; /* No seeking on pipes or consoles. */
    return nt_file_error(path_error(error, false));
}

static nt_status nt_guest_io(uintptr_t handle, uintptr_t event, void *apc, void *apc_context,
                             struct nt_io_status_block *io, void *buffer, uint32_t length,
                             const int64_t *offset, const uint32_t *key, bool write_operation)
{
    if (io == NULL)
        return NT_STATUS_ACCESS_VIOLATION;
    if (event != 0 || apc != NULL || apc_context != NULL || key != NULL)
        return nt_file_complete(io, NT_STATUS_NOT_SUPPORTED, 0);
    if (length != 0 && buffer == NULL)
        return nt_file_complete(io, NT_STATUS_ACCESS_VIOLATION, 0);
    /* The Win32 length is ULONG (32 bits); Linux AMD64 ssize_t is 64 bits,
     * so every possible length is representable by read/pread/write/pwrite. */
    if (offset != NULL && *offset < 0)
        return nt_file_complete(io, NT_STATUS_INVALID_PARAMETER, 0);

    if (nt_fs4_remote_handle(handle)) {
        /* Positional NtReadFile/NtWriteFile use the same broker-owned inode
         * and OFD lock registry as Win32 OVERLAPPED, without modifying
         * the shared file pointer of the source HANDLE. */
        uint32_t transferred = 0;
        const bool success = offset ?
            nt_fs4_remote_io_at(handle, buffer, length, &transferred,
                                 write_operation, (uint64_t)*offset) != 0 :
            nt_fs4_remote_io(handle, buffer, length, &transferred,
                             write_operation) != 0;
        if (success) {
            if (!write_operation && !transferred && length)
                return nt_file_complete(io, NT_STATUS_END_OF_FILE, 0);
            return nt_file_complete(io, NT_STATUS_SUCCESS, transferred);
        }
        return nt_file_complete(io, nt_file_error(nt_GetLastError()), 0);
    }
    const int fd = duplicate_handle(handle, write_operation ? FILE_WRITE : FILE_READ);
    if (fd < 0)
        return nt_file_complete(io, nt_file_errno_status(errno), 0);

    const bool unlocked = offset ? range_unlocked(fd, (uint64_t)*offset, length, write_operation) :
                                   check_current_lock(fd, length, write_operation);
    if (!unlocked) {
        const int lock_error = errno;
        close(fd);
        return nt_file_complete(io,
            lock_error == EAGAIN ? (nt_status)UINT32_C(0xc0000054) :
                                   nt_file_errno_status(lock_error), 0);
    }
    ssize_t transferred;
    do {
        if (offset != NULL) {
            transferred = write_operation ?
                pwrite(fd, buffer, length, (off_t)*offset) :
                pread(fd, buffer, length, (off_t)*offset);
        } else {
            transferred = write_operation ?
                write(fd, buffer, length) :
                read(fd, buffer, length);
        }
    } while (transferred < 0 && errno == EINTR);

    const int error = errno;
    (void)close(fd);
    if (transferred < 0)
        return nt_file_complete(io, nt_file_errno_status(error), 0);
    if (!write_operation && transferred == 0 && length > 0)
        return nt_file_complete(io, NT_STATUS_END_OF_FILE, 0);
    return nt_file_complete(io, NT_STATUS_SUCCESS, (uintptr_t)transferred);
}

/* NT may complete an offset I/O synchronously while still honoring
 * the supplied event. APC dispatch and genuinely pending I/O remain outside
 * this immediate-completion subset. */
static nt_status guest_io_with_event(uintptr_t handle, uintptr_t event, void *apc,
    void *apc_context, struct nt_io_status_block *io, void *buffer,
    uint32_t length, const int64_t *offset, const uint32_t *key, bool write_operation)
{
    /* NTDLL calls return NTSTATUS without modifying the Win32 thread's
     * GetLastError, even when the event belongs to the Win32 broker. */
    const uint32_t last_error = nt_GetLastError();
    if (event && !nt_ResetEvent(event)) {
        nt_SetLastError(last_error);
        return nt_file_complete(io, NT_STATUS_NOT_SUPPORTED, 0);
    }
    const nt_status status = nt_guest_io(handle, 0, apc, apc_context, io,
                                        buffer, length, offset, key, write_operation);
    if (event)
        (void)nt_SetEvent(event);
    nt_SetLastError(last_error);
    return status;
}

nt_status NT_MS_ABI nt_NtReadFile(uintptr_t handle, uintptr_t event, void *apc,
    void *apc_context, struct nt_io_status_block *io, void *buffer, uint32_t length,
    const int64_t *offset, const uint32_t *key)
{
    return guest_io_with_event(handle, event, apc, apc_context, io,
                               buffer, length, offset, key, false);
}

nt_status NT_MS_ABI nt_NtWriteFile(uintptr_t handle, uintptr_t event, void *apc,
    void *apc_context, struct nt_io_status_block *io, const void *buffer, uint32_t length,
    const int64_t *offset, const uint32_t *key)
{
    /* The shared POSIX implementation never writes to the caller's buffer. */
    return guest_io_with_event(handle, event, apc, apc_context, io, (void *)buffer,
                               length, offset, key, true);
}

/* NT and Win32 information classes must observe the same pending state.
 * st_nlink remains nonzero until the final cooperating handle closes; a
 * Linux stat by itself can no longer stand in for NT DeletePending. */
static int file_delete_pending(uintptr_t handle, const struct stat *info)
{
    if (info->st_nlink == 0)
        return 1;
    if (!S_ISREG(info->st_mode))
        return 0;
    pthread_mutex_lock(&file_lock);
    const struct guest_file *file = find_handle(handle);
    const int gate = file && file->share_lease_fd > 0 ?
                     reopen_share_gate(file->share_lease_fd) : -1;
    const bool has_registry = file && file->share_lease_fd > 0;
    pthread_mutex_unlock(&file_lock);
    if (gate < 0)
        return has_registry ? -1 : 0;
    int locked;
    do {
        locked = flock(gate, LOCK_SH);
    } while (locked < 0 && errno == EINTR);
    int result = 0;
    if (locked < 0) {
        result = -1;
    } else {
        struct share_pending_record marker;
        if (!read_share_pending(gate, &marker))
            result = -1;
        else if (marker.pending && marker.dev == (uint64_t)info->st_dev &&
                 marker.ino == (uint64_t)info->st_ino)
            result = 1;
        const int error = errno;
        (void)flock(gate, LOCK_UN);
        errno = error;
    }
    const int error = errno;
    close(gate);
    errno = error;
    return result;
}

nt_status NT_MS_ABI nt_NtQueryInformationFile(uintptr_t handle, struct nt_io_status_block *io,
                                                void *buffer, uint32_t length, uint32_t information_class)
{
    if (io == NULL)
        return NT_STATUS_ACCESS_VIOLATION;
    if (information_class != FILE_STANDARD_INFORMATION_CLASS &&
        information_class != FILE_POSITION_INFORMATION_CLASS)
        return nt_file_complete(io, NT_STATUS_INVALID_INFO_CLASS, 0);
    const uint32_t needed = information_class == FILE_STANDARD_INFORMATION_CLASS ?
                            sizeof(struct nt_file_standard_information) :
                            sizeof(struct nt_file_position_information);
    if (buffer == NULL)
        return nt_file_complete(io, NT_STATUS_ACCESS_VIOLATION, 0);
    if (length < needed)
        return nt_file_complete(io, NT_STATUS_INFO_LENGTH_MISMATCH, 0);

    if (nt_fs4_remote_handle(handle)) {
        const uint32_t saved_last_error=nt_GetLastError();
        uint32_t returned=0;
        const nt_status status=nt_fs4_remote_native_query(handle,buffer,length,
                                                          information_class,&returned);
        nt_SetLastError(saved_last_error);
        return nt_file_complete(io,status,status==NT_STATUS_SUCCESS ? returned : 0);
    }
    const int fd = duplicate_handle(handle, 0);
    if (fd < 0)
        return nt_file_complete(io, nt_file_errno_status(errno), 0);

    int error = 0;
    if (information_class == FILE_STANDARD_INFORMATION_CLASS) {
        struct stat file;
        if (fstat(fd, &file) != 0) {
            error = errno;
        } else {
            const int pending = file_delete_pending(handle, &file);
            if (pending < 0) {
                error = errno;
            } else {
                const struct nt_file_standard_information info = {
                    .allocation_size = (int64_t)file.st_blocks * 512,
                    .end_of_file = file.st_size,
                    .number_of_links = file.st_nlink > UINT32_MAX ? UINT32_MAX : (uint32_t)file.st_nlink,
                    .delete_pending = pending != 0,
                    .directory = S_ISDIR(file.st_mode) != 0
                };
                memcpy(buffer, &info, sizeof(info));
            }
        }
    } else {
        const off_t position = lseek(fd, 0, SEEK_CUR);
        if (position < 0) {
            error = errno;
        } else {
            const struct nt_file_position_information info = {(int64_t)position};
            memcpy(buffer, &info, sizeof(info));
        }
    }
    (void)close(fd);
    if (error != 0)
        return nt_file_complete(io, nt_file_errno_status(error), 0);
    return nt_file_complete(io, NT_STATUS_SUCCESS, needed);
}

static int32_t set_file_disposition(uintptr_t handle, bool deleting);

/* Single physical WAL/lease path for both Win32 SetEndOfFile and native
 * FileEndOfFileInformation. Prevent a concurrent FUSE namespace rename
 * crossing the truncation syscall. No raw pathname re-open of the inode.
 * Keep local file_lock before the WAL lock, matching CreateFile/MoveFile. */
static bool truncate_guest_handle(uintptr_t handle, off_t length, bool at_cursor)
{
    pthread_mutex_lock(&file_lock);
    struct guest_file *file=find_handle(handle);
    int err=0;
    if (!file)
        err=EBADF;
    else if (!(file->access & FILE_WRITE) || !file->path)
        err=EACCES;
    int guard=-1, fd=-1;
    if (!err && private_c_path(file->path)) {
        guard=nt_runtime_begin_namespace_mutation(file->path);
        if (guard<0)
            err=errno ? errno : EUCLEAN;
    }
    if (!err) {
        fd=fcntl(file->fd,F_DUPFD_CLOEXEC,3);
        if (fd<0)
            err=errno;
    }
    if (!err && at_cursor) {
        length=lseek(fd,0,SEEK_CUR);
        if (length<0)
            err=errno;
    }
    if (!err && length<0)
        err=EINVAL;
    if (!err) {
        /* NT byte-range locks apply to length changes as well as writes.
         * The query covers [0, EOF) including any locks past the new EOF. */
        struct flock block={.l_type=F_WRLCK,.l_whence=SEEK_SET,
                            .l_start=0,.l_len=0};
        if (fcntl(fd,F_OFD_GETLK,&block)<0)
            err=errno;
        else if (block.l_type!=F_UNLCK)
            err=EAGAIN;
    }
    if (!err && ftruncate(fd,length)<0)
        err=errno;
    if (!err && !wal_sync_pinned(fd,false))
        err=errno ? errno : EIO;
    if (err==EIO)
        (void)wal_poison(err);
    if (fd>=0)
        close(fd);
    if (guard>=0)
        nt_runtime_end_namespace_mutation(guard);
    pthread_mutex_unlock(&file_lock);
    if (err) {
        errno=err;
        return false;
    }
    return true;
}

nt_status NT_MS_ABI nt_NtSetInformationFile(uintptr_t handle, struct nt_io_status_block *io,
                                              const void *buffer, uint32_t length,
                                              uint32_t information_class)
{
    if (io == NULL)
        return NT_STATUS_ACCESS_VIOLATION;
    if (nt_fs4_remote_handle(handle)) {
        if (buffer == NULL)
            return nt_file_complete(io, NT_STATUS_ACCESS_VIOLATION, 0);
        if (information_class != FILE_DISPOSITION_INFORMATION_CLASS &&
            information_class != FILE_POSITION_INFORMATION_CLASS &&
            information_class != FILE_END_OF_FILE_INFORMATION_CLASS)
            return nt_file_complete(io, NT_STATUS_INVALID_INFO_CLASS, 0);
        const uint32_t needed=information_class == FILE_DISPOSITION_INFORMATION_CLASS ? 1 : 8;
        if (length < needed)
            return nt_file_complete(io, NT_STATUS_INFO_LENGTH_MISMATCH, 0);
        const uint32_t saved_last_error=nt_GetLastError();
        const nt_status status=nt_fs4_remote_native_set(handle,buffer,needed,
                                                        information_class);
        nt_SetLastError(saved_last_error);
        return nt_file_complete(io,status,0);
    }
    if (information_class == FILE_DISPOSITION_INFORMATION_CLASS) {
        if (buffer == NULL)
            return nt_file_complete(io, NT_STATUS_ACCESS_VIOLATION, 0);
        if (length < sizeof(uint8_t))
            return nt_file_complete(io, NT_STATUS_INFO_LENGTH_MISMATCH, 0);
        if (set_file_disposition(handle, *(const uint8_t *)buffer != 0))
            return nt_file_complete(io, NT_STATUS_SUCCESS, 0);
        const uint32_t error = nt_GetLastError();
        const nt_status status = error == NT_ERROR_INVALID_HANDLE ? NT_STATUS_INVALID_HANDLE :
                                 error == NT_ERROR_ACCESS_DENIED ? NT_STATUS_ACCESS_DENIED :
                                 error == NT_ERROR_NOT_SUPPORTED ? NT_STATUS_NOT_SUPPORTED :
                                 error == NT_ERROR_INVALID_PARAMETER ? NT_STATUS_INVALID_PARAMETER :
                                 NT_STATUS_UNSUCCESSFUL;
        return nt_file_complete(io, status, 0);
    }
    if (information_class != FILE_POSITION_INFORMATION_CLASS &&
        information_class != FILE_END_OF_FILE_INFORMATION_CLASS)
        return nt_file_complete(io, NT_STATUS_INVALID_INFO_CLASS, 0);
    if (buffer == NULL)
        return nt_file_complete(io, NT_STATUS_ACCESS_VIOLATION, 0);
    if (length < sizeof(struct nt_file_position_information))
        return nt_file_complete(io, NT_STATUS_INFO_LENGTH_MISMATCH, 0);

    struct nt_file_position_information info;
    memcpy(&info, buffer, sizeof(info));
    if (info.current_byte_offset < 0)
        return nt_file_complete(io, NT_STATUS_INVALID_PARAMETER, 0);

    if (information_class == FILE_END_OF_FILE_INFORMATION_CLASS) {
        const bool success=truncate_guest_handle(handle,(off_t)info.current_byte_offset,false);
        return nt_file_complete(io,success ? NT_STATUS_SUCCESS :
                                nt_file_errno_status(errno),0);
    }
    const int fd = duplicate_handle(handle, 0);
    if (fd < 0)
        return nt_file_complete(io, nt_file_errno_status(errno), 0);
    const bool success=lseek(fd,(off_t)info.current_byte_offset,SEEK_SET)>=0;
    const int error=errno;
    (void)close(fd);
    return nt_file_complete(io,success ? NT_STATUS_SUCCESS : nt_file_errno_status(error),0);
}

nt_status NT_MS_ABI nt_NtFlushBuffersFile(uintptr_t handle, struct nt_io_status_block *io)
{
    if (io == NULL)
        return NT_STATUS_ACCESS_VIOLATION;
    if (nt_fs4_remote_handle(handle)) {
        const uint32_t last_error=nt_GetLastError();
        const nt_status status=nt_fs4_remote_native_flush(handle);
        nt_SetLastError(last_error);
        return nt_file_complete(io,status,0);
    }
    /* Match Win32 FlushFileBuffers: a read-only guest HANDLE cannot flush. */
    const int fd = duplicate_handle(handle, FILE_WRITE);
    if (fd < 0)
        return nt_file_complete(io, nt_file_errno_status(errno), 0);
    const bool success = fsync(fd) == 0;
    const int error = errno;
    (void)close(fd);
    return nt_file_complete(io, success ? NT_STATUS_SUCCESS : nt_file_errno_status(error), 0);
}

int32_t NT_MS_ABI nt_FlushFileBuffers(uintptr_t handle)
{
    if (nt_fs4_remote_handle(handle)) {
        const nt_status status=nt_fs4_remote_native_flush(handle);
        if (status==NT_STATUS_SUCCESS)
            return 1;
        nt_SetLastError(nt_runtime_nt_error(status));
        return 0;
    }
    const int fd = duplicate_handle(handle, FILE_WRITE);
    return file_result(fd, fd >= 0 && fsync(fd) == 0);
}

int32_t NT_MS_ABI nt_GetFileSizeEx(uintptr_t handle, int64_t *size)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_size(handle, size);
    if (size == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const int fd = duplicate_handle(handle, 0);
    struct stat info;
    const bool ok = fd >= 0 && fstat(fd, &info) == 0;
    if (ok)
        *size = info.st_size;
    return file_result(fd, ok);
}

int32_t NT_MS_ABI nt_SetFilePointerEx(uintptr_t handle, int64_t offset, int64_t *position, uint32_t method)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_seek(handle, offset, method, position);
    const int whence[] = {SEEK_SET, SEEK_CUR, SEEK_END};
    if (method >= sizeof(whence) / sizeof(whence[0]) || (method == 0 && offset < 0)) {
        nt_SetLastError(method == 0 ? NT_ERROR_NEGATIVE_SEEK : NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const int fd = duplicate_handle(handle, 0);
    const off_t result = fd >= 0 ? lseek(fd, offset, whence[method]) : -1;
    if (result >= 0 && position != NULL)
        *position = result;
    if (result < 0 && fd >= 0 && errno == EINVAL) {
        close(fd);
        nt_SetLastError(NT_ERROR_NEGATIVE_SEEK);
        return 0;
    }
    return file_result(fd, result >= 0);
}

int32_t NT_MS_ABI nt_SetEndOfFile(uintptr_t handle)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_truncate(handle);
    const bool success=truncate_guest_handle(handle,0,true);
    if (!success)
        nt_SetLastError(path_error(errno,false));
    return success;
}

uint32_t NT_MS_ABI nt_GetFileType(uintptr_t handle)
{
    if (nt_fs4_remote_handle(handle))
        return 1; /* FILE_TYPE_DISK: real file remains broker-owned */
    const int fd = duplicate_handle(handle, 0);
    struct stat info;
    if (!file_result(fd, fd >= 0 && fstat(fd, &info) == 0))
        return 0;
    if (S_ISREG(info.st_mode) || S_ISDIR(info.st_mode))
        return 1;
    if (S_ISCHR(info.st_mode))
        return 2;
    if (S_ISFIFO(info.st_mode) || S_ISSOCK(info.st_mode))
        return 3;
    nt_SetLastError(NT_ERROR_SUCCESS);
    return 0;
}

static struct nt_file_time file_time(struct timespec time)
{
    if (time.tv_sec < -INT64_C(11644473600) ||
        time.tv_sec > INT64_C(1833029933770))
        return (struct nt_file_time){0};
    const uint64_t ticks = (uint64_t)(time.tv_sec + INT64_C(11644473600)) * UINT64_C(10000000) +
                           (uint64_t)time.tv_nsec / 100;
    return (struct nt_file_time){(uint32_t)ticks, (uint32_t)(ticks >> 32)};
}

static uint64_t ticks(struct nt_file_time time)
{
    return (uint64_t)time.high << 32 | time.low;
}

static struct nt_file_attribute_data file_attributes(int fd, const struct stat *stat_info)
{
    struct timespec created = stat_info->st_ctim;
    struct statx extended;
    if (statx(fd, "", AT_EMPTY_PATH | AT_STATX_DONT_SYNC, STATX_BTIME, &extended) == 0 &&
        (extended.stx_mask & STATX_BTIME) != 0)
        created = (struct timespec){extended.stx_btime.tv_sec, extended.stx_btime.tv_nsec};
    uint64_t saved_birth = 0;
    if (read_guest_xattr(fd, WIN_BIRTH_XATTR, &saved_birth, sizeof(saved_birth)) ==
        (ssize_t)sizeof(saved_birth))
        created = (struct timespec){
            (int64_t)(saved_birth / UINT64_C(10000000)) - INT64_C(11644473600),
            (long)(saved_birth % UINT64_C(10000000)) * 100
        };
    uint32_t stored = 0;
    if (read_guest_xattr(fd, WIN_ATTR_XATTR, &stored, sizeof(stored)) !=
        (ssize_t)sizeof(stored))
        stored = 0;
    uint32_t attributes = (S_ISDIR(stat_info->st_mode) ? WIN_DIRECTORY : 0) |
                          (stored & WIN_EXTENDED);
    if (S_ISDIR(stat_info->st_mode)) {
        struct nt_junction_metadata junction;
        const ssize_t count = read_guest_xattr(fd, NT_JUNCTION_XATTR,
                                                &junction, sizeof(junction));
        if (nt_junction_metadata_valid(&junction, count))
            attributes |= UINT32_C(0x400); /* FILE_ATTRIBUTE_REPARSE_POINT */
    }
    if (((stat_info->st_mode & 0222) == 0) ||
        (S_ISDIR(stat_info->st_mode) && (stored & WIN_READONLY) != 0))
        attributes |= WIN_READONLY;
    const uint64_t size = S_ISDIR(stat_info->st_mode) ? 0 : (uint64_t)stat_info->st_size;
    return (struct nt_file_attribute_data){attributes != 0 ? attributes : FILE_ATTRIBUTE_NORMAL,
        file_time(created), file_time(stat_info->st_atim), file_time(stat_info->st_mtim),
        (uint32_t)(size >> 32), (uint32_t)size};
}

/* Report Linux symbolic links as non-traversable reparse points. This
 * exposes directory metadata, never the target inode or contents. */
static struct nt_file_attribute_data reparse_attributes(const struct stat *info)
{
    const uint64_t length = info->st_size < 0 ? 0 : (uint64_t)info->st_size;
    return (struct nt_file_attribute_data){
        .attributes = 0x400u,
        .created = file_time(info->st_ctim),
        .accessed = file_time(info->st_atim),
        .written = file_time(info->st_mtim),
        .size_high = (uint32_t)(length >> 32),
        .size_low = (uint32_t)length
    };
}

/* A deliberately confined CreateSymbolicLink subset. Windows reparse
 * redirects are never allowed to expand the filesystem grant. Only a
 * relative, already-existing regular-file target in the same granted
 * directory tree can be linked. Directory links/junctions require a
 * separate broker with mount and share invariants; reject rather than
 * silently follow a Linux directory symlink as if it were a junction. */
static bool nt_relative_link_target(const char *target)
{
    if (!target || !target[0] || target[0] == '/' || target[0] == '\\' ||
        strnlen(target, PATH_MAX) >= PATH_MAX)
        return false;
    for (const char *cursor = target; *cursor;) {
        const char *end = strpbrk(cursor, "/\\");
        const size_t length = end ? (size_t)(end - cursor) : strlen(cursor);
        if (!length || (length == 1 && cursor[0] == '.') ||
            (length == 2 && cursor[0] == '.' && cursor[1] == '.') ||
            length > NAME_MAX || memchr(cursor, ':', length))
            return false;
        for (size_t i = 0; i < length; ++i) {
            const unsigned char ch = (unsigned char)cursor[i];
            if (ch < 0x20 || ch == 0x7f || strchr("<>\"|?*", ch))
                return false;
        }
        if (!end)
            break;
        cursor = end + 1;
        if (!*cursor)
            return false;
    }
    return true;
}

int32_t NT_MS_ABI nt_CreateSymbolicLinkW(const uint16_t *link_name,
                                          const uint16_t *target_name,
                                          uint32_t flags)
{
    if ((flags & ~3u) || (flags & 1u)) { /* directory junctions not modeled */
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    char link[PATH_MAX], target[PATH_MAX], normalized[PATH_MAX];
    if (!wide_path(link_name, link) || !wide_path(target_name, target))
        return 0;
    if (!nt_relative_link_target(target) || !guest_path(link, normalized)) {
        nt_SetLastError(NT_ERROR_INVALID_NAME);
        return 0;
    }
    const char *relative = normalized;
    int root = duplicate_root(&relative);
    if (root < 0) {
        nt_SetLastError(path_error(errno, true));
        return 0;
    }
    char leaf[NAME_MAX + 1];
    const int parent = open_parent(root, relative, leaf);
    const int parent_error = errno;
    close(root);
    if (parent < 0) {
        nt_SetLastError(path_error(parent_error, true));
        return 0;
    }
    /* Link targets must already be regular files, pinned through the
     * non-following, same-mount resolver. No Linux absolute symlink
     * target or cross-volume permission can be introduced. */
    for (char *p = target; *p; ++p)
        if (*p == '\\')
            *p = '/';
    const int target_fd = confined_open(parent, target, O_PATH, 0);
    const int target_error = errno;
    struct stat target_stat;
    const bool regular = target_fd >= 0 &&
                         fstat(target_fd, &target_stat) == 0 &&
                         S_ISREG(target_stat.st_mode);
    if (target_fd >= 0)
        close(target_fd);
    if (!regular) {
        close(parent);
        nt_SetLastError(path_error(target_fd < 0 ? target_error : EACCES, false));
        return 0;
    }
    char existing[NAME_MAX + 1];
    const int found = resolve_name(parent, leaf, existing);
    if (found != 0) {
        const int error = found < 0 ? errno : EEXIST;
        close(parent);
        nt_SetLastError(path_error(error, false));
        return 0;
    }
    for (char *p = target; *p; ++p)
        if (*p == '\\')
            *p = '/';
    /* Reparse creation must not race a WAL-backed rename on this grant.
     * The held flock serializes cooperating writers; it does not journal
     * symlinks or prevent raw POSIX writers outside the service UID. */
    int guard = nt_runtime_begin_namespace_mutation(link);
    if (guard < 0) {
        const int cause = errno;
        close(parent);
        nt_SetLastError(path_error(cause ? cause : EUCLEAN, false));
        return 0;
    }
    int result = symlinkat(target, parent, leaf);
    int error = errno;
    if (result == 0) {
        dos83_test_crash("after-symlink-at");
        if (!wal_sync_pinned(parent, true)) {
            error = errno;
            result = -1;
        } else {
            dos83_test_crash("after-symlink-parent-fsync");
        }
    }
    nt_runtime_end_namespace_mutation(guard);
    close(parent);
    if (result != 0)
        nt_SetLastError(path_error(error, false));
    return result == 0;
}

int32_t NT_MS_ABI nt_CreateSymbolicLinkA(const char *link_name,
                                          const char *target_name,
                                          uint32_t flags)
{
    uint16_t link[PATH_MAX], target[PATH_MAX];
    if (!link_name || !target_name) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    return nt_MultiByteToWideChar(nt_GetACP(), 0, link_name, -1,
                                   link, PATH_MAX) > 0 &&
           nt_MultiByteToWideChar(nt_GetACP(), 0, target_name, -1,
                                   target, PATH_MAX) > 0 &&
           nt_CreateSymbolicLinkW(link, target, flags);
}

#include "junction_control.inc"

/* FSCTL_GET_REPARSE_POINT, supported only for a final Linux symlink opened
 * explicitly with FILE_FLAG_OPEN_REPARSE_POINT. Windows relative symlink
 * buffer (tag 0xA000000C), not an NTFS junction or an emulated mount.
 * Do not export absolute Linux targets or any traversing/malformed target. */
int32_t NT_MS_ABI nt_DeviceIoControl(uintptr_t handle, uint32_t control,
                                    const void *input, uint32_t input_size,
                                    void *output, uint32_t output_size,
                                    uint32_t *returned, void *overlapped)
{
    const uint32_t get_reparse_point = UINT32_C(0x000900a8);
    const uint32_t symlink_tag = UINT32_C(0xa000000c);
    if (returned)
        *returned = 0;
    pthread_mutex_lock(&file_lock);
    const struct guest_file *file = find_handle(handle);
    const bool junction = file != NULL && file->reparse_handle &&
                          file->junction_handle;
    const unsigned int rights = junction ? file->access : 0;
    const int pinned = file && file->reparse_handle ?
                       fcntl(file->fd, F_DUPFD_CLOEXEC, 3) : -1;
    const char *path = junction && file->path ? file->path : NULL;
    char *saved_path = path ? strdup(path) : NULL;
    pthread_mutex_unlock(&file_lock);
    if (pinned < 0) {
        nt_SetLastError(NT_ERROR_INVALID_HANDLE);
        return 0;
    }
    if (junction) {
        if (!saved_path) {
            close(pinned);
            nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
            return 0;
        }
        const int32_t result = nt_junction_control(pinned, rights, saved_path,
                                 control, input, input_size, output,
                                 output_size, returned, overlapped);
        close(pinned);
        free(saved_path);
        return result;
    }
    free(saved_path);
    if (control != get_reparse_point || input || input_size || overlapped) {
        close(pinned);
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    if (!returned || !output) {
        close(pinned);
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    char target[PATH_MAX];
    const ssize_t length = readlinkat(pinned, "", target, sizeof(target) - 1);
    const int read_error = errno;
    close(pinned);
    if (length <= 0 || (size_t)length >= sizeof(target) - 1) {
        nt_SetLastError(path_error(length < 0 ? read_error : ENAMETOOLONG, false));
        return 0;
    }
    target[length] = '\0';
    /* A Windows-relative reparse target must not contain a DOS/UNC root,
     * parent traversal, empty component, control char or invalid UTF-8.
     * Symlink targets outside the explicitly granted tree are never
     * disclosed as absolute host paths. */
    if (target[0] == '/' || target[0] == '\\') {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    for (const char *cursor = target; *cursor;) {
        const char *end = strchr(cursor, '/');
        const size_t part = end ? (size_t)(end - cursor) : strlen(cursor);
        if (part == 0 || (part == 1 && cursor[0] == '.') ||
            (part == 2 && cursor[0] == '.' && cursor[1] == '.') ||
            memchr(cursor, '\\', part) != NULL ||
            memchr(cursor, ':', part) != NULL) {
            nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
            return 0;
        }
        for (size_t i = 0; i < part; ++i)
            if ((unsigned char)cursor[i] < 0x20) {
                nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
                return 0;
            }
        cursor += part;
        if (*cursor == '/')
            ++cursor;
    }
    for (char *p = target; *p; ++p)
        if (*p == '/')
            *p = '\\';
    uint16_t wide[PATH_MAX];
    const int32_t count = nt_MultiByteToWideChar(65001, 8, target, -1,
                                                 wide, PATH_MAX);
    if (count <= 1) {
        nt_SetLastError(NT_ERROR_NO_UNICODE_TRANSLATION);
        return 0;
    }
    const size_t bytes = ((size_t)count - 1) * sizeof(uint16_t);
    const size_t total = 20 + 2 * bytes;
    if (bytes > UINT16_MAX / 2 || total > UINT16_MAX + 8) {
        nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
        return 0;
    }
    if (output_size < total) {
        nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    unsigned char *p = output;
    memset(p, 0, total);
    security_le32(p, symlink_tag);
    security_le16(p + 4, (uint16_t)(total - 8));
    security_le16(p + 8, 0); /* SubstituteNameOffset */
    security_le16(p + 10, (uint16_t)bytes);
    security_le16(p + 12, (uint16_t)bytes); /* PrintNameOffset */
    security_le16(p + 14, (uint16_t)bytes);
    security_le32(p + 16, 1u); /* SYMLINK_FLAG_RELATIVE */
    for (size_t i = 0; i < bytes / 2; ++i) {
        security_le16(p + 20 + 2 * i, wide[i]);
        security_le16(p + 20 + bytes + 2 * i, wide[i]);
    }
    *returned = (uint32_t)total;
    return 1;
}

int32_t NT_MS_ABI nt_GetFileAttributesExW(const uint16_t *path, int32_t level,
                                         struct nt_file_attribute_data *info)
{
    if (nt_fs4_remote_mode()) {
        if (level != 0 || !info) {
            nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
            return 0;
        }
        char name[PATH_MAX];
        return wide_path(path,name) && nt_fs4_remote_get_attributes(name,info);
    }
    if (level != 0 || info == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    char narrow[PATH_MAX], relative[PATH_MAX];
    if (!wide_path(path, narrow))
        return 0;
    if (!normalize_path(narrow, relative, true)) {
        nt_SetLastError(path_error(errno, true));
        return 0;
    }
    const char *resolved = relative[0] != '\0' ? relative : ".";
    const int root = duplicate_root(&resolved);
    const int fd = root >= 0 ? confined_open(root, resolved, O_PATH, 0) : -1;
    int error = errno;
    if (fd < 0 && error == ELOOP && root >= 0) {
        /* Parent components still use confined_open with NO_SYMLINKS.
         * Only the final leaf is inspected with AT_SYMLINK_NOFOLLOW. */
        char leaf[NAME_MAX + 1];
        const int parent = open_parent(root, resolved, leaf);
        if (parent >= 0) {
            struct stat link;
            if (fstatat(parent, leaf, &link, AT_SYMLINK_NOFOLLOW) == 0 &&
                S_ISLNK(link.st_mode)) {
                *info = reparse_attributes(&link);
                close(parent);
                close(root);
                return 1;
            }
            error = errno;
            close(parent);
        }
    }
    if (root >= 0)
        close(root);
    errno = error;
    struct stat stat_info;
    if (fd < 0 || fstat(fd, &stat_info) != 0)
        return file_result(fd, false);
    if (S_ISLNK(stat_info.st_mode)) {
        /* With O_PATH|O_NOFOLLOW, openat2 may successfully return the
         * final link FD instead of ELOOP: keep reporting its metadata. */
        *info = reparse_attributes(&stat_info);
        return file_result(fd, true);
    }
    if (!S_ISREG(stat_info.st_mode) && !S_ISDIR(stat_info.st_mode)) {
        errno = EACCES;
        return file_result(fd, false);
    }
    *info = file_attributes(fd, &stat_info);
    return file_result(fd, true);
}

uint32_t NT_MS_ABI nt_GetFileAttributesW(const uint16_t *path)
{
    /* Keep the output initialized even under aggressive LTO. A failed
     * GetFileAttributesEx must never expose indeterminate metadata. */
    struct nt_file_attribute_data attributes = {0};
    return nt_GetFileAttributesExW(path, 0, &attributes) ?
           attributes.attributes : UINT32_MAX;
}

int32_t NT_MS_ABI nt_AreFileApisANSI(void)
{
    /* File APIs in this process keep their ANSI mode. */
    return 1;
}

enum { FIND_LIMIT = 64 };
struct directory_search {
    uintptr_t handle;
    DIR *directory;
    char pattern[PATH_MAX];
    bool directories_only;
};
static struct directory_search searches[FIND_LIMIT];
static uintptr_t next_search = 0x75000001;
static pthread_mutex_t search_lock = PTHREAD_MUTEX_INITIALIZER;

static struct directory_search *find_search(uintptr_t handle)
{
    for (size_t i = 0; i < FIND_LIMIT; ++i) {
        if (searches[i].handle == handle)
            return &searches[i];
    }
    return NULL;
}

static int next_entry(const struct directory_search *search, struct nt_find_data_w *data)
{
    const char *pattern = strcmp(search->pattern, "*.*") == 0 ? "*" : search->pattern;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(search->directory);
        if (entry == NULL)
            return errno;
        char normalized[PATH_MAX];
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0 ||
            !unicode_wildcard(pattern, entry->d_name))
            continue;
        /* Add a rooted prefix to validate the entry independently of CWD. */
        char rooted[PATH_MAX];
        if (snprintf(rooted, sizeof(rooted), "/%s", entry->d_name) >= (int)sizeof(rooted) ||
            !guest_path(rooted, normalized) || strcmp(normalized, entry->d_name) != 0)
            continue;
        struct nt_find_data_w result = {0};
        if (nt_MultiByteToWideChar(65001, 8, entry->d_name, -1, result.name, 260) == 0)
            continue;
        const int fd = confined_open(dirfd(search->directory), entry->d_name, O_PATH, 0);
        if (fd < 0) {
            if (errno == ELOOP && !search->directories_only) {
                struct stat link;
                if (fstatat(dirfd(search->directory), entry->d_name, &link,
                            AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(link.st_mode)) {
                    result.info = reparse_attributes(&link);
                    *data = result;
                    return -1;
                }
            }
            continue;
        }
        struct stat stat_info;
        if (fstat(fd, &stat_info) == 0 && S_ISLNK(stat_info.st_mode)) {
            close(fd);
            if (!search->directories_only) {
                result.info = reparse_attributes(&stat_info);
                *data = result;
                return -1;
            }
            continue;
        }
        const bool valid = fstat(fd, &stat_info) == 0 &&
                           (S_ISREG(stat_info.st_mode) || S_ISDIR(stat_info.st_mode));
        if (valid && search->directories_only && !S_ISDIR(stat_info.st_mode)) {
            close(fd);
            continue;
        }
        if (valid) {
            result.info = file_attributes(fd, &stat_info);
            char alias[14] = {0};
            if (dos83_read_at(dirfd(search->directory), entry->d_name, alias))
                for (size_t i = 0; i < sizeof(result.alternate) /
                                         sizeof(result.alternate[0]) - 1 &&
                                   alias[i]; ++i)
                    result.alternate[i] = (uint16_t)(unsigned char)alias[i];
        }
        close(fd);
        if (valid) {
            *data = result;
            return -1;
        }
    }
}

uintptr_t NT_MS_ABI nt_FindFirstFileExW(const uint16_t *path, int32_t level, struct nt_find_data_w *data,
                                       int32_t operation, void *filter, uint32_t flags)
{
    if (nt_fs4_remote_mode()) {
        if (!data || filter || (level != 0 && level != 1) ||
            (operation != 0 && operation != 1) || (flags & ~2u)) {
            nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
            return UINTPTR_MAX;
        }
        char name[PATH_MAX];
        return wide_path(path,name) ?
               nt_fs4_remote_find_first(name,level,operation,flags,data) : UINTPTR_MAX;
    }
    if (data == NULL || (level != 0 && level != 1) || (operation != 0 && operation != 1) ||
        filter != NULL || (flags & ~2u) != 0) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return UINTPTR_MAX;
    }
    char narrow[PATH_MAX], canonical[PATH_MAX + 3];
    if (!wide_path(path, narrow))
        return UINTPTR_MAX;
    char *pattern = narrow;
    for (char *cursor = narrow; *cursor != '\0'; ++cursor) {
        if (separator(*cursor))
            pattern = cursor + 1;
    }
    if (*pattern == '\0' || strchr(pattern, ':') != NULL) {
        nt_SetLastError(NT_ERROR_INVALID_NAME);
        return UINTPTR_MAX;
    }
    struct directory_search search = {.directories_only = operation == 1};
    strcpy(search.pattern, pattern);
    if (pattern != narrow)
        *pattern = '\0';
    const int fd = nt_runtime_open_guest_directory(pattern == narrow ? "." : narrow,
                                                    canonical, sizeof(canonical));
    if (fd < 0) {
        nt_SetLastError(path_error(errno, true));
        return UINTPTR_MAX;
    }
    search.directory = fdopendir(fd);
    if (search.directory == NULL) {
        file_result(fd, false);
        return UINTPTR_MAX;
    }
    struct nt_find_data_w first;
    const int result = next_entry(&search, &first);
    if (result != -1) {
        closedir(search.directory);
        nt_SetLastError(result == 0 ? NT_ERROR_FILE_NOT_FOUND : path_error(result, false));
        return UINTPTR_MAX;
    }
    pthread_mutex_lock(&search_lock);
    struct directory_search *slot = find_search(0);
    uintptr_t handle = UINTPTR_MAX;
    if (slot != NULL && next_search != UINTPTR_MAX) {
        handle = next_search++;
        search.handle = handle;
        *slot = search;
        *data = first;
    }
    pthread_mutex_unlock(&search_lock);
    if (handle == UINTPTR_MAX) {
        closedir(search.directory);
        nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
    }
    return handle;
}

uintptr_t NT_MS_ABI nt_FindFirstFileW(const uint16_t *path, struct nt_find_data_w *data)
{
    return nt_FindFirstFileExW(path, 0, data, 0, NULL, 0);
}

int32_t NT_MS_ABI nt_FindNextFileW(uintptr_t handle, struct nt_find_data_w *data)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_find_next(handle,data);
    if (data == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    pthread_mutex_lock(&search_lock);
    const struct directory_search *search = handle != 0 ? find_search(handle) : NULL;
    const int result = search != NULL ? next_entry(search, data) : EBADF;
    pthread_mutex_unlock(&search_lock);
    if (result != -1)
        nt_SetLastError(result == 0 ? NT_ERROR_NO_MORE_FILES : path_error(result, false));
    return result == -1;
}

/* ANSI enumeration uses the process ACP (currently Windows-1252);
 * filename scanning itself remains Unicode via the W implementation. */
static bool narrow_find_data(const struct nt_find_data_w *wide,
                             struct nt_find_data_a *ansi)
{
    struct nt_find_data_a result = {0};
    result.info = wide->info;
    memcpy(result.reserved, wide->reserved, sizeof(result.reserved));
    if (!nt_WideCharToMultiByte(nt_GetACP(), 0, wide->name, -1,
                                result.name, sizeof(result.name), NULL, NULL))
        return false;
    if (wide->alternate[0] &&
        !nt_WideCharToMultiByte(nt_GetACP(), 0, wide->alternate, -1,
                               result.alternate, sizeof(result.alternate), NULL, NULL))
        return false;
    *ansi = result;
    return true;
}

uintptr_t NT_MS_ABI nt_FindFirstFileExA(const char *path, int32_t level,
                                       struct nt_find_data_a *data, int32_t operation,
                                       void *filter, uint32_t flags)
{
    if (!path || !data) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return UINTPTR_MAX;
    }
    uint16_t wide_path_buf[PATH_MAX];
    if (!nt_MultiByteToWideChar(nt_GetACP(), 0, path, -1, wide_path_buf, PATH_MAX))
        return UINTPTR_MAX;
    struct nt_find_data_w found;
    const uintptr_t handle = nt_FindFirstFileExW(wide_path_buf, level, &found,
                                                 operation, filter, flags);
    if (handle == UINTPTR_MAX)
        return handle;
    if (!narrow_find_data(&found, data)) {
        const uint32_t error = nt_GetLastError();
        nt_FindClose(handle);
        nt_SetLastError(error);
        return UINTPTR_MAX;
    }
    return handle;
}

uintptr_t NT_MS_ABI nt_FindFirstFileA(const char *path, struct nt_find_data_a *data)
{
    return nt_FindFirstFileExA(path, 0, data, 0, NULL, 0);
}

int32_t NT_MS_ABI nt_FindNextFileA(uintptr_t handle, struct nt_find_data_a *data)
{
    if (!data) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    struct nt_find_data_w next;
    return nt_FindNextFileW(handle, &next) && narrow_find_data(&next, data);
}

int32_t NT_MS_ABI nt_FindClose(uintptr_t handle)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_find_close(handle);
    pthread_mutex_lock(&search_lock);
    struct directory_search *search = handle != 0 ? find_search(handle) : NULL;
    DIR *directory = search != NULL ? search->directory : NULL;
    if (search != NULL)
        search->handle = 0;
    pthread_mutex_unlock(&search_lock);
    if (directory == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_HANDLE);
        return 0;
    }
    return closedir(directory) == 0;
}

static bool open_path_name(uintptr_t handle, char path[PATH_MAX + 3])
{
    pthread_mutex_lock(&file_lock);
    const struct guest_file *file = find_handle(handle);
    const bool success = file != NULL && file->path != NULL &&
                         copy_dos_path(file->path, path, PATH_MAX + 3);
    pthread_mutex_unlock(&file_lock);
    if (!success)
        nt_SetLastError(NT_ERROR_INVALID_HANDLE);
    return success;
}

uint32_t NT_MS_ABI nt_GetFinalPathNameByHandleW(uintptr_t handle, uint16_t *buffer, uint32_t size, uint32_t flags)
{
    if ((flags & ~12u) != 0) {
        nt_SetLastError(NT_ERROR_INVALID_FLAGS);
        return 0;
    }
    char dos[PATH_MAX + 3], path[PATH_MAX + 12];
    if (!open_path_name(handle, dos))
        return 0;
    if (dos[0] == '\\' && dos[1] == '\\') {
        if (snprintf(path, sizeof(path), "\\\\?\\UNC\\%s", dos + 2) >= (int)sizeof(path)) {
            nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
            return 0;
        }
        return path_result(path + ((flags & 4u) != 0 ? 8 : 0), size, buffer);
    }
    if (snprintf(path, sizeof(path), "\\\\?\\%s", dos) >= (int)sizeof(path)) {
        nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    return path_result(path + ((flags & 4u) != 0 ? 6 : 0), size, buffer);
}

struct basic_file_info { uint64_t created, accessed, written, changed; uint32_t attributes; };
struct standard_file_info { int64_t allocation, size; uint32_t links; uint8_t pending, directory; };
_Static_assert(sizeof(struct basic_file_info) == 40, "FILE_BASIC_INFO layout");
_Static_assert(sizeof(struct standard_file_info) == 24, "FILE_STANDARD_INFO layout");

int32_t NT_MS_ABI nt_GetFileInformationByHandleEx(uintptr_t handle, int32_t kind, void *info, uint32_t size)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_info_get(handle,kind,info,size);
    if (info == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (kind == 2) {
        char path[PATH_MAX + 3];
        if (!open_path_name(handle, path))
            return 0;
        uint16_t *name = nt_runtime_utf8_to_wide(path + 2);
        if (name == NULL) {
            nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
            return 0;
        }
        const uint32_t bytes = (uint32_t)(nt_runtime_wide_length(name, PATH_MAX) * sizeof(*name));
        const bool fits = size >= sizeof(bytes) && size - sizeof(bytes) >= bytes;
        if (fits) {
            memcpy(info, &bytes, sizeof(bytes));
            memcpy((char *)info + sizeof(bytes), name, bytes);
        } else {
            nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
        }
        free(name);
        return fits;
    }
    const size_t needed = kind == 0 ? sizeof(struct basic_file_info) :
                          kind == 1 ? sizeof(struct standard_file_info) : kind == 9 ? 8 : 0;
    if (needed == 0 || size < needed) {
        nt_SetLastError(needed == 0 ? NT_ERROR_NOT_SUPPORTED : NT_ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    const int fd = duplicate_handle(handle, 0);
    struct stat stat_info;
    if (fd < 0 || fstat(fd, &stat_info) != 0)
        return file_result(fd, false);
    const struct nt_file_attribute_data attr = file_attributes(fd, &stat_info);
    if (kind == 0) {
        const struct basic_file_info basic = {ticks(attr.created), ticks(attr.accessed), ticks(attr.written),
                                              ticks(file_time(stat_info.st_ctim)), attr.attributes};
        memcpy(info, &basic, sizeof(basic));
    } else if (kind == 1) {
        const int pending = file_delete_pending(handle, &stat_info);
        if (pending < 0)
            return file_result(fd, false);
        const struct standard_file_info standard_info = {
            (int64_t)((uint64_t)stat_info.st_blocks * 512), stat_info.st_size,
            (uint32_t)stat_info.st_nlink, pending != 0, S_ISDIR(stat_info.st_mode) != 0
        };
        memcpy(info, &standard_info, sizeof(standard_info));
    } else {
        const uint32_t data[] = {attr.attributes, 0};
        memcpy(info, data, sizeof(data));
    }
    return file_result(fd, true);
}

_Static_assert(sizeof(struct nt_find_data_a) == 320, "WIN32_FIND_DATAA layout");
_Static_assert(sizeof(struct nt_handle_file_info) == 52, "BY_HANDLE_FILE_INFORMATION layout");

uint32_t NT_MS_ABI nt_GetFileSize(uintptr_t handle, uint32_t *high)
{
    int64_t length = 0;
    if (!nt_GetFileSizeEx(handle, &length))
        return UINT32_MAX;
    if (high)
        *high = (uint32_t)((uint64_t)length >> 32);
    nt_SetLastError(NT_ERROR_SUCCESS);
    return (uint32_t)length;
}

int32_t NT_MS_ABI nt_GetFileInformationByHandle(uintptr_t handle,
                                               struct nt_handle_file_info *info)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_handle_info(handle,info);
    if (!info) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const int fd = duplicate_handle(handle, 0);
    if (fd < 0)
        return file_result(fd, false);
    struct stat stat_info;
    if (fstat(fd, &stat_info) != 0)
        return file_result(fd, false);
    if (!S_ISREG(stat_info.st_mode) && !S_ISDIR(stat_info.st_mode)) {
        errno = EACCES;
        return file_result(fd, false);
    }
    const struct nt_file_attribute_data attrs = file_attributes(fd, &stat_info);
    *info = (struct nt_handle_file_info) {
        attrs.attributes, attrs.created, attrs.accessed, attrs.written,
        (uint32_t)stat_info.st_dev, attrs.size_high, attrs.size_low,
        (uint32_t)stat_info.st_nlink,
        (uint32_t)((uint64_t)stat_info.st_ino >> 32),
        (uint32_t)stat_info.st_ino
    };
    return file_result(fd, true);
}

int32_t NT_MS_ABI nt_GetFileTime(uintptr_t handle, struct nt_file_time *created,
                                struct nt_file_time *accessed, struct nt_file_time *written)
{
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_get_time(handle,created,accessed,written);
    const int fd = duplicate_handle(handle, 0);
    if (fd < 0)
        return file_result(fd, false);
    struct stat stat_info;
    if (fstat(fd, &stat_info) != 0)
        return file_result(fd, false);
    const struct nt_file_attribute_data attrs = file_attributes(fd, &stat_info);
    if (created)
        *created = attrs.created;
    if (accessed)
        *accessed = attrs.accessed;
    if (written)
        *written = attrs.written;
    return file_result(fd, true);
}

static struct timespec to_timespec(uint64_t ticks_value)
{
    if (ticks_value == 0)
        return (struct timespec){0, UTIME_OMIT};
    return (struct timespec){(int64_t)(ticks_value / UINT64_C(10000000)) - INT64_C(11644473600),
                             (long)(ticks_value % UINT64_C(10000000)) * 100};
}

int32_t NT_MS_ABI nt_SetFileTime(uintptr_t handle, const struct nt_file_time *created,
                                const struct nt_file_time *accessed,
                                const struct nt_file_time *written)
{
    if (!created && !accessed && !written)
        return 1;
    if (nt_fs4_remote_handle(handle))
        return nt_fs4_remote_set_time(handle,created,accessed,written);
    /* Metadata changes must not race a cooperating rename/delete on C:.
     * Match file_lock -> WAL lock ordering of truncate_guest_handle().
     * A return of success means the pinned inode was actually fsynced. */
    pthread_mutex_lock(&file_lock);
    struct guest_file *file=find_handle(handle);
    int error=0, fd=-1, guard=-1;
    if (!file)
        error=EBADF;
    else if (!(file->access & FILE_WRITE))
        error=EACCES;
    if (!error && file->path && private_c_path(file->path)) {
        char absolute[PATH_MAX+3];
        if (snprintf(absolute,sizeof(absolute),"C:/%s",file->path) >=
            (int)sizeof(absolute))
            error=ENAMETOOLONG;
        else {
            guard=nt_runtime_begin_namespace_mutation(absolute);
            if (guard<0)
                error=errno ? errno : EUCLEAN;
        }
    }
    if (!error) {
        fd=fcntl(file->fd,F_DUPFD_CLOEXEC,3);
        if (fd<0)
            error=errno;
    }
    /* An all-zero FILETIME is the Windows 'leave unchanged' sentinel. */
    if (!error && created && ticks(*created)!=0) {
        const uint64_t value=ticks(*created);
        if (write_guest_xattr(fd,WIN_BIRTH_XATTR,&value,sizeof(value))!=0)
            error=errno;
    }
    if (!error && (accessed || written)) {
        const struct timespec dates[2]={
            accessed ? to_timespec(ticks(*accessed)) :
                       (struct timespec){0,UTIME_OMIT},
            written ? to_timespec(ticks(*written)) :
                      (struct timespec){0,UTIME_OMIT}
        };
        if (futimens(fd,dates)!=0)
            error=errno;
    }
    if (!error && !wal_sync_pinned(fd,false))
        error=errno ? errno : EIO;
    if (fd>=0)
        close(fd);
    if (guard>=0)
        nt_runtime_end_namespace_mutation(guard);
    pthread_mutex_unlock(&file_lock);
    if (error) {
        nt_SetLastError(path_error(error,false));
        return 0;
    }
    return 1;
}

/* FILE_DISPOSITION_INFO (FileInfoByHandleClass=4) contains a single
 * BOOLEAN in the Win32 ABI. Only a HANDLE with explicit DELETE access
 * may request disposition. We never use a host pathname stored in the
 * record without rechecking its inode through an authorized directory. */
static int32_t set_file_disposition(uintptr_t handle, bool deleting)
{
    pthread_mutex_lock(&file_lock);
    struct guest_file *file = find_handle(handle);
    int error = file == NULL ? EBADF :
                (file->access & FILE_DELETE) == 0 ? EACCES : 0;
    if (error == 0 && (file->path == NULL || file->share_lease_fd <= 0))
        error = ENOTSUP;
    struct stat file_info;
    if (error == 0 && fstat(file->fd, &file_info) != 0)
        error = errno;
    if (error == 0 && (!S_ISREG(file_info.st_mode) ||
                       (file_info.st_mode & 0222) == 0))
        error = EACCES;
    if (error == 0 && deleting && !file->delete_disposition) {
        const char *relative = file->path;
        int root = duplicate_root(&relative);
        if (root < 0)
            error = errno;
        else {
            char leaf[NAME_MAX + 1];
            int parent = open_parent(root, relative, leaf);
            const int opened_error = errno;
            close(root);
            if (parent < 0) {
                error = opened_error;
            } else {
                struct stat current;
                if (fstatat(parent, leaf, &current, AT_SYMLINK_NOFOLLOW) != 0)
                    error = errno;
                else if (current.st_dev != file_info.st_dev ||
                         current.st_ino != file_info.st_ino)
                    error = EBUSY;
                close(parent);
            }
        }
    }
    if (error == 0) {
        int gate = reopen_share_gate(file->share_lease_fd);
        if (gate < 0) {
            error = errno;
        } else {
            int locked;
            do {
                locked = flock(gate, LOCK_EX);
            } while (locked < 0 && errno == EINTR);
            if (locked < 0) {
                error = errno;
            } else {
                if (deleting) {
                    if (!file->delete_disposition &&
                        !set_share_pending(gate, &file_info, file->path))
                        error = errno;
                    else if (error == 0)
                        file->delete_disposition = true;
                } else if (file->delete_disposition) {
                    if (!clear_share_pending(gate))
                        error = errno;
                    else
                        file->delete_disposition = false;
                } else {
                    struct share_pending_record current;
                    if (!read_share_pending(gate, &current))
                        error = errno;
                    else if (current.pending)
                        error = EACCES; /* Cannot undo another opener's deletion. */
                }
                (void)flock(gate, LOCK_UN);
            }
            close(gate);
        }
    }
    pthread_mutex_unlock(&file_lock);
    if (error != 0)
        nt_SetLastError(path_error(error, false));
    return error == 0;
}

int32_t NT_MS_ABI nt_SetFileInformationByHandle(uintptr_t handle, int32_t kind, const void *info, uint32_t size)
{
    if (info == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (kind == 0 && nt_fs4_remote_handle(handle))
        return nt_fs4_remote_info_set(handle,kind,info,size);
    if (kind == 4) {
        if (size < 1) {
            nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
            return 0;
        }
        return set_file_disposition(handle, *(const uint8_t *)info != 0);
    }
    if (kind == 6) {
        int64_t length;
        if (size < sizeof(length)) {
            nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
            return 0;
        }
        memcpy(&length, info, sizeof(length));
        if (length < 0) {
            nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
            return 0;
        }
        const bool success = truncate_guest_handle(handle, (off_t)length, false);
        if (!success)
            nt_SetLastError(path_error(errno, false));
        return success;
    }
    if (kind == 0) {
        struct basic_file_info basic;
        if (size < sizeof(basic)) {
            nt_SetLastError(NT_ERROR_INSUFFICIENT_BUFFER);
            return 0;
        }
        memcpy(&basic, info, sizeof(basic));
        if (basic.created != 0 || basic.changed != 0 || basic.attributes != 0 ||
            basic.accessed > INT64_MAX || basic.written > INT64_MAX) {
            nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
            return 0;
        }
        /* Reuse the same WAL/lease/durable metadata path as SetFileTime,
         * for both local Win32 and an authenticated remote HANDLE. */
        if (!basic.accessed && !basic.written) {
            /* A no-op FILE_BASIC_INFO update still requires a valid,
             * write-authorized HANDLE. Do not bypass permissions by
             * delegating three null FILETIME pointers. */
            const int fd=duplicate_handle(handle,FILE_WRITE);
            return file_result(fd,fd>=0);
        }
        const struct nt_file_time access_time = {
            (uint32_t)basic.accessed, (uint32_t)(basic.accessed >> 32)};
        const struct nt_file_time write_time = {
            (uint32_t)basic.written, (uint32_t)(basic.written >> 32)};
        return nt_SetFileTime(handle,
                              NULL, basic.accessed ? &access_time : NULL,
                              basic.written ? &write_time : NULL);
    }
    nt_SetLastError(NT_ERROR_NOT_SUPPORTED);
    return 0;
}

uintptr_t NT_MS_ABI nt_GetStdHandle(uint32_t which)
{
    const uint32_t index = (uint32_t)-10 - which;
    if (index >= 3) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return UINTPTR_MAX;
    }
    pthread_mutex_lock(&file_lock);
    const uintptr_t handle = standard_handles[index];
    pthread_mutex_unlock(&file_lock);
    return handle;
}

int32_t NT_MS_ABI nt_SetStdHandle(uint32_t which, uintptr_t handle)
{
    const uint32_t index = (uint32_t)-10 - which;
    if (index >= 3) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    pthread_mutex_lock(&file_lock);
    standard_handles[index] = handle;
    pthread_mutex_unlock(&file_lock);
    return 1;
}

uint32_t NT_MS_ABI nt_GetConsoleOutputCP(void)
{
    /* The console bridge writes UTF-8 to a Linux terminal. */
    return 65001;
}

int32_t NT_MS_ABI nt_GetConsoleMode(uintptr_t handle, uint32_t *mode)
{
    if (mode == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const int fd = duplicate_handle(handle, 0);
    struct termios options;
    const bool ok = fd >= 0 && tcgetattr(fd, &options) == 0;
    if (ok) {
        if (handle == nt_GetStdHandle((uint32_t)-10)) {
            *mode = ((options.c_lflag & ISIG) != 0 ? 1u : 0) |
                    ((options.c_lflag & ICANON) != 0 ? 2u : 0) |
                    ((options.c_lflag & ECHO) != 0 ? 4u : 0);
        } else {
            *mode = (options.c_oflag & OPOST) != 0 ? 3u : 0;
        }
    } else if (fd >= 0) {
        errno = EBADF;
    }
    return file_result(fd, ok);
}

/* Native console operations use the same real Linux TTY descriptors that
 * GetStdHandle, ReadFile and GetConsoleMode expose to the guest. */
int32_t NT_MS_ABI nt_ReadConsoleW(uintptr_t handle, uint16_t *buffer, uint32_t count,
                                  uint32_t *done, const void *control)
{
    if (done == NULL || (count != 0 && buffer == NULL) || control != NULL) {
        nt_SetLastError(control != NULL ? NT_ERROR_NOT_SUPPORTED : NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    *done = 0;
    const int fd = duplicate_handle(handle, FILE_READ);
    struct termios term;
    if (fd < 0 || tcgetattr(fd, &term) != 0) {
        if (fd >= 0)
            errno = EBADF;
        return file_result(fd, false);
    }
    static _Thread_local struct {
        uintptr_t handle;
        uint16_t low;
        bool ready;
    } pending;
    if (pending.handle != handle)
        pending.ready = false;
    pending.handle = handle;
    if (pending.ready && count != 0) {
        buffer[(*done)++] = pending.low;
        pending.ready = false;
    }
    while (*done < count) {
        if (!nt_runtime_console_wait(fd))
            return file_result(fd, false);
        char bytes[4];
        ssize_t got;
        do {
            got = read(fd, bytes, 1);
        } while (got < 0 && errno == EINTR);
        if (got < 0)
            return file_result(fd, false);
        if (got == 0)
            break;
        const unsigned char first = (unsigned char)bytes[0];
        unsigned int length = first < 0x80 ? 1 : first >= 0xc2 && first <= 0xdf ? 2 :
                              first >= 0xe0 && first <= 0xef ? 3 :
                              first >= 0xf0 && first <= 0xf4 ? 4 : 0;
        if (length == 0) {
            nt_SetLastError(NT_ERROR_NO_UNICODE_TRANSLATION);
            close(fd);
            return 0;
        }
        for (unsigned int i = 1; i < length; ++i) {
            do {
                got = read(fd, bytes + i, 1);
            } while (got < 0 && errno == EINTR);
            if (got != 1 || ((unsigned char)bytes[i] & 0xc0u) != 0x80u) {
                nt_SetLastError(NT_ERROR_NO_UNICODE_TRANSLATION);
                close(fd);
                return 0;
            }
        }
        uint16_t wide[2];
        const int32_t converted = nt_MultiByteToWideChar(65001, 8, bytes,
                                                          (int32_t)length, wide, 2);
        if (converted == 0) {
            close(fd);
            return 0;
        }
        buffer[(*done)++] = wide[0];
        if (converted == 2) {
            if (*done < count)
                buffer[(*done)++] = wide[1];
            else {
                pending.low = wide[1];
                pending.ready = true;
            }
        }
        if (first == '\n')
            break;
    }
    close(fd);
    return 1;
}

int32_t NT_MS_ABI nt_SetConsoleTitleA(const char *title)
{
    if (title == NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const size_t length = strnlen(title, 8193);
    if (length > 8192) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    const int fd = duplicate_handle(nt_GetStdHandle((uint32_t)-11), FILE_WRITE);
    struct termios term;
    if (fd < 0 || tcgetattr(fd, &term) != 0) {
        if (fd >= 0)
            errno = EBADF;
        return file_result(fd, false);
    }
    /* CP1252 is the current Win32 ANSI compatibility profile. Convert to
     * UTF-8 before sending an OSC 0 terminal title to the Linux console. */
    const int32_t units = nt_MultiByteToWideChar(1252, 0, title,
                                                  (int32_t)length, NULL, 0);
    uint16_t *wide = units >= 0 ? calloc((size_t)units + 1, sizeof(*wide)) : NULL;
    if (wide == NULL) {
        nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
        close(fd);
        return 0;
    }
    if (length != 0 && nt_MultiByteToWideChar(1252, 0, title,
                                             (int32_t)length, wide, units) != units) {
        free(wide);
        close(fd);
        return 0;
    }
    const int32_t needed = units != 0 ?
        nt_WideCharToMultiByte(65001, 0, wide, units, NULL, 0, NULL, NULL) : 0;
    char *text = needed >= 0 ? malloc((size_t)needed + 6) : NULL;
    if (text == NULL) {
        free(wide);
        close(fd);
        nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    if (needed != 0 && nt_WideCharToMultiByte(65001, 0, wide, units, text + 4,
                                              needed, NULL, NULL) != needed) {
        free(wide);
        free(text);
        close(fd);
        return 0;
    }
    free(wide);
    /* Reject controls to prevent terminal escape sequence injection. */
    for (int32_t i = 0; i < needed; ++i) {
        if ((unsigned char)text[4 + i] < 0x20 || (unsigned char)text[4 + i] == 0x7f) {
            free(text);
            close(fd);
            nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
            return 0;
        }
    }
    text[4 + needed] = 0;
    if (nt_runtime_console_title(text + 4)) {
        free(text);
        close(fd);
        return 1;
    }
    memcpy(text, "\x1b]0;", 4);
    text[4 + needed] = '\x07';
    size_t pos = 0, total = (size_t)needed + 5;
    while (pos < total) {
        ssize_t written = write(fd, text + pos, total - pos);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            break;
        pos += (size_t)written;
    }
    free(text);
    if (pos != total)
        return file_result(fd, false);
    close(fd);
    return 1;
}

int32_t NT_MS_ABI nt_WriteConsoleA(uintptr_t handle, const char *buffer, uint32_t count, uint32_t *done, void *reserved)
{
    if (reserved != NULL) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    uint32_t mode;
    return nt_GetConsoleMode(handle, &mode) && nt_WriteFile(handle, buffer, count, done, NULL);
}

int32_t NT_MS_ABI nt_WriteConsoleW(uintptr_t handle, const uint16_t *buffer, uint32_t count, uint32_t *done, void *reserved)
{
    if (reserved != NULL || done == NULL || (count != 0 && buffer == NULL) || count > INT32_MAX) {
        nt_SetLastError(NT_ERROR_INVALID_PARAMETER);
        return 0;
    }
    *done = 0;
    if (count == 0)
        return nt_WriteConsoleA(handle, NULL, 0, done, NULL);
    const int32_t bytes = nt_WideCharToMultiByte(65001, 0, buffer, (int32_t)count, NULL, 0, NULL, NULL);
    if (bytes == 0)
        return 0;
    char *utf8 = malloc((size_t)bytes);
    if (utf8 == NULL) {
        nt_SetLastError(NT_ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    nt_WideCharToMultiByte(65001, 0, buffer, (int32_t)count, utf8, bytes, NULL, NULL);
    uint32_t written;
    const bool ok = nt_WriteConsoleA(handle, utf8, (uint32_t)bytes, &written, NULL) &&
                    written == (uint32_t)bytes;
    free(utf8);
    if (ok)
        *done = count;
    return ok;
}
