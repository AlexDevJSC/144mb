/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "dll_graph.h"
#include "image.h"
#include "pe_bytes.h"
#include "ntnative/runtime.h"
#include "ntnative/guest_boundary_runtime.h"
#include "../runtime/winbase.h"
#include "../runtime/host_profile_policy.h"
#include "../runtime/provider_lock.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { MAX_DLLS = 64, MAX_DLL_NAME = 128 };
struct graph_module {
    bool present, loading, attaching, attached, registered, pinned, failed;
    unsigned int references;
    uint64_t attach_order;
    uint32_t tls_index; /* Never reused while graph lives; 0 belongs to EXE. */
    char name[MAX_DLL_NAME];
    char dos_path[MAX_DLL_NAME + 4];
    struct pe_image image;
    struct graph_module *dependencies[MAX_DLLS];
    size_t dependency_count;
};
struct pe_dll_graph {
    int directory_fd;
    struct nt_provider_policy providers;
    struct nt_provider_lock provider_lock;
    bool reviewed_fixture;
    pthread_mutex_t lock; /* Recursive for DLL imports and DllMain callbacks. */
    struct graph_module modules[MAX_DLLS];
    struct graph_module *loading;
    unsigned int resolve_depth;
    uint64_t next_attach_order;
    uint32_t next_tls_index;
};

static bool valid_module_name(const char *input, char output[MAX_DLL_NAME])
{
    if (input == NULL)
        return false;
    size_t n = strnlen(input, MAX_DLL_NAME);
    if (n == 0 || n >= MAX_DLL_NAME || input[0] == '.' || strstr(input, "..") != NULL)
        return false;
    for (size_t i = 0; i < n; ++i) {
        const unsigned char c = (unsigned char)input[i];
        if (!((c>='a' && c<='z') || (c>='A' && c<='Z') ||
              (c>='0' && c<='9') || c=='_' || c=='-' || c=='.'))
            return false;
    }
    const char *dot = strrchr(input, '.');
    if (dot != NULL && strcasecmp(dot, ".dll") != 0)
        return false;
    if (dot == NULL) {
        if (n > MAX_DLL_NAME - sizeof(".dll"))
            return false;
        memcpy(output, input, n);
        memcpy(output + n, ".dll", sizeof(".dll"));
    } else {
        memcpy(output, input, n + 1);
    }
    return true;
}

static bool reserved_module(const char *name)
{
    if (nt_runtime_module_declared(name)) return true;
    static const char *const reserved[] = {
        "ntdll.dll", "kernel32.dll", "kernelbase.dll", "user32.dll",
        "gdi32.dll", "advapi32.dll", "ole32.dll", "shell32.dll",
        "comdlg32.dll", "ws2_32.dll", "ucrtbase.dll", "msvcrt.dll",
        "d3d12.dll", "dxgi.dll", "d3dcompiler_47.dll", "dxcompiler.dll", "sl.interposer.dll", "vulkan-1.dll"
    };
    if (strncasecmp(name, "api-ms-win-", 11) == 0 ||
        strncasecmp(name, "ext-ms-win-", 11) == 0)
        return true;
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i)
        if (strcasecmp(name, reserved[i]) == 0)
            return true;
    return false;
}

/* No profile string can authorize this reviewed owner replacement.
 * The only constructor that enables it is the explicit host test API. */
static bool reviewed_owns(const struct pe_dll_graph *graph,const char *name)
{
    return graph && graph->reviewed_fixture &&
           strcasecmp(name,"msimg32.dll")==0;
}

static bool graph_native(const struct pe_dll_graph *graph,const char *name)
{
    return reserved_module(name) && !reviewed_owns(graph,name);
}

static bool backend_owns_native(void *context,const char *name)
{
    return name && reviewed_owns(context,name);
}

/* System32 paths were native-only in v1. Keep that behavior for ordinary
 * external DLLs, but accept the exact reviewed owner after replacement. */
static const char *external_request_name(struct pe_dll_graph *graph,const char *name)
{
    static const char prefix[]="C:\\Windows\\System32\\";
    if(name && strncasecmp(name,prefix,sizeof(prefix)-1)==0) {
        const char *leaf=name+sizeof(prefix)-1;
        char normalized[MAX_DLL_NAME];
        if(valid_module_name(leaf,normalized) && reviewed_owns(graph,normalized))
            return leaf;
    }
    return name;
}

static struct graph_module *find_module(struct pe_dll_graph *graph, const char *name)
{
    for (size_t i = 0; i < MAX_DLLS; ++i)
        if (graph->modules[i].present && strcasecmp(graph->modules[i].name, name) == 0)
            return &graph->modules[i];
    return NULL;
}

static struct graph_module *find_base(struct pe_dll_graph *graph, uintptr_t base)
{
    for (size_t i = 0; i < MAX_DLLS; ++i) {
        struct graph_module *module = &graph->modules[i];
        if (module->present && !module->loading && !module->failed && (uintptr_t)module->image.base == base)
            return module;
    }
    return NULL;
}

static void track_dependency(struct pe_dll_graph *graph, struct graph_module *dependency)
{
    struct graph_module *parent = graph->loading;
    if (parent == NULL || dependency == parent)
        return;
    for (size_t i = 0; i < parent->dependency_count; ++i)
        if (parent->dependencies[i] == dependency)
            return;
    if (parent->dependency_count < MAX_DLLS)
        parent->dependencies[parent->dependency_count++] = dependency;
}

/* Linux filenames are case-sensitive while Windows DLL module names
 * (under this intentionally ASCII-only contract) are not. Enumerate the
 * already-opened directory, require a unique matching name,
 * and still open the result via O_NOFOLLOW beneath the same directory fd.
 * Never follow symlinks, escape to a host directory, or guess between two
 * differently-cased files with the same Windows module name. */
static int open_dll_case_insensitive(int directory_fd, const char *name)
{
    /* Even an exact case match must not hide an ambiguous second name. */
    int listing_fd = openat(directory_fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (listing_fd < 0)
        return -1;
    DIR *listing = fdopendir(listing_fd);
    if (listing == NULL) {
        const int error = errno;
        close(listing_fd);
        errno = error;
        return -1;
    }
    char candidate[MAX_DLL_NAME] = {0};
    bool ambiguous = false;
    struct dirent *item;
    int listing_error = 0;
    for (;;) {
        errno = 0;
        item = readdir(listing);
        if (!item) { listing_error = errno; break; }
        const size_t length = strnlen(item->d_name, MAX_DLL_NAME);
        if (length == 0 || length >= MAX_DLL_NAME || strcasecmp(item->d_name, name) != 0)
            continue;
        char validated[MAX_DLL_NAME];
        if (!valid_module_name(item->d_name, validated))
            continue;
        if (candidate[0] != 0) {
            ambiguous = true;
            break;
        }
        memcpy(candidate, item->d_name, length + 1);
    }
    closedir(listing);
    if (listing_error) { errno = listing_error; return -1; }
    if (ambiguous) {
        errno = EEXIST;
        return -1;
    }
    if (candidate[0] == 0) {
        errno = ENOENT;
        return -1;
    }
    return openat(directory_fd, candidate, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
}

/* Admission rejects even correctly hashed non-DLL or wrong-ABI files.
 * The actual loader remains responsible for complete PE validation. */
static bool locked_dll_header(const unsigned char *data,size_t size)
{
    if(size<64 || memcmp(data,"MZ",2)) return false;
    uint32_t pe=read_u32(data+60);
    if(pe<64 || !contains(size,pe,24) || memcmp(data+pe,"PE\0\0",4)) return false;
    const unsigned char *coff=data+pe+4;
    uint16_t sections=read_u16(coff+2), optional=read_u16(coff+16), flags=read_u16(coff+18);
    size_t opt=(size_t)pe+24;
    return read_u16(coff)==0x8664 && sections && sections<=PE_IMAGE_MAX_SECTIONS &&
           (flags&0x2002)==0x2002 && optional>=112 && contains(size,opt,optional) &&
           read_u16(data+opt)==0x20b && contains(size,opt+optional,(size_t)sections*40);
}

/* Only a single pre-opened root can supply guest libraries; Windows guest
 * names can never escape into arbitrary host folders or follow symlinks. */
static bool read_dll(struct pe_dll_graph *graph, const char *name,
                     unsigned char **bytes, size_t *size)
{
    const int fd = open_dll_case_insensitive(graph->directory_fd, name);
    if (fd < 0)
        return false;
    struct stat info;
    const bool regular = fstat(fd, &info) == 0 && S_ISREG(info.st_mode) &&
                         info.st_size > 0 && info.st_size <= PE_IMAGE_MAX_BYTES;
    if (!regular) {
        close(fd);
        return false;
    }
    *size = (size_t)info.st_size;
    unsigned char *data = malloc(*size);
    if (data == NULL) {
        close(fd);
        return false;
    }
    size_t done = 0;
    while (done < *size) {
        const ssize_t got = read(fd, data + done, *size - done);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            break;
        done += (size_t)got;
    }
    close(fd);
    if (done != *size) {
        free(data);
        return false;
    }
    if (graph->provider_lock.count &&
        (!nt_provider_lock_match(nt_provider_lock_find(&graph->provider_lock, name), data, *size) ||
         !locked_dll_header(data,*size))) {
        free(data);
        errno = EACCES;
        return false;
    }
    *bytes = data;
    return true;
}

static bool attach_module(struct pe_dll_graph *graph, struct graph_module *module)
{
    if (!module->present || module->loading || module->failed)
        return false;
    if (module->attached)
        return true;
    if (module->attaching)
        return false; /* A dependency cycle cannot be initialized safely. */
    module->attaching = true;
    for (size_t i = 0; i < module->dependency_count; ++i)
        if (!attach_module(graph, module->dependencies[i])) {
            module->attaching = false;
            module->failed = true;
            return false;
        }
    const uintptr_t address = (uintptr_t)module->image.base;
    const uintptr_t entry = module->image.entry_rva != 0 ?
                            address + module->image.entry_rva : 0;
    if (!nt_runtime_guest_register_dll(address, module->image.size, entry, module->dos_path)) {
        module->attaching = false;
        module->failed = true;
        return false;
    }
    module->registered = true;
    if (!pe_image_run_tls_callbacks(&module->image, 1) ||
        !pe_image_run_library_entry(&module->image, 1)) {
        nt_runtime_guest_unregister_dll(address);
        module->registered = false;
        module->attaching = false;
        return false;
    }
    module->attached = true;
    module->attach_order = ++graph->next_attach_order;
    module->attaching = false;
    return true;
}

static struct graph_module *load_module(struct pe_dll_graph *graph,
                                         const char *requested, bool explicit_reference)
{
    char name[MAX_DLL_NAME];
    if (!valid_module_name(requested, name) ||
        nt_provider_choose(&graph->providers,name,graph_native(graph,name)) != NT_PROVIDER_PE_LOCAL ||
        (graph->provider_lock.count && !nt_provider_lock_find(&graph->provider_lock, name)))
        return NULL;
    struct graph_module *module = find_module(graph, name);
    if (module != NULL) {
        if (module->loading || module->failed)
            return NULL; /* No partial/failed IATs in cycles. */
        if (explicit_reference) {
            if(module->references==UINT32_MAX) return NULL;
            ++module->references;
        } else module->pinned = true;
        track_dependency(graph, module);
        return module;
    }
    for (size_t i = 0; i < MAX_DLLS; ++i)
        if (!graph->modules[i].present) {
            module = &graph->modules[i];
            break;
        }
    if (module == NULL)
        return NULL;
    *module = (struct graph_module){.present = true, .loading = true,
                                     .pinned = !explicit_reference || graph->provider_lock.count != 0,
                                     .references = explicit_reference ? 1u : 0u};
    memcpy(module->name, name, strlen(name) + 1);
    snprintf(module->dos_path, sizeof(module->dos_path), "C:\\%s", name);

    unsigned char *bytes = NULL;
    size_t length = 0;
    if (!read_dll(graph, name, &bytes, &length)) {
        *module = (struct graph_module){0};
        return NULL;
    }
    struct graph_module *parent = graph->loading;
    graph->loading = module;
    char reason[160] = {0};
    const bool loaded = pe_image_load_library(bytes, length,
             pe_dll_graph_resolve, graph, &module->image, reason, sizeof(reason));
    graph->loading = parent;
    free(bytes);
    if (!loaded) {
        fprintf(stderr, "Guest PE DLL %s: %s\n", name, reason);
        *module = (struct graph_module){0};
        return NULL;
    }
    /* A pre-entry import can reserve its own static TLS slot. Loading a
     * new TLS DLL after guest threads have started requires stop-the-world
     * thread initialization and is deliberately unsupported here. Pin all
     * such startup DLLs so another thread can never retain a stale pointer
     * to a freed TLS template or callback. */
    if (module->image.tls.present) {
        if (nt_guest_thread_teb() != NULL || graph->next_tls_index >= 64) {
            fprintf(stderr, "Guest PE DLL %s: static TLS only supported for startup imports\n", name);
            pe_image_unload(&module->image);
            *module = (struct graph_module){0};
            return NULL;
        }
        module->tls_index = graph->next_tls_index++;
        memcpy(module->image.base + module->image.tls.index_rva,
               &module->tls_index, sizeof(module->tls_index));
        module->pinned = true;
    }
    module->loading = false;
    track_dependency(graph, module);
    return module;
}

uintptr_t pe_dll_graph_resolve(const char *module_name, const char *name,
                               uint16_t ordinal, void *context)
{
    struct pe_dll_graph *graph = context;
    char normalized[MAX_DLL_NAME];
    if (!valid_module_name(module_name,normalized)) return 0;
    const bool native=graph_native(graph,normalized);
    if (graph && nt_provider_choose(&graph->providers,normalized,native)==NT_PROVIDER_DENIED)
        return 0;
    nt_guest_proc built_in = native ? (name != NULL ? nt_runtime_resolve(normalized, name) :
                              nt_runtime_resolve_ordinal(normalized, ordinal)) : NULL;
    if (built_in != NULL) {
        uintptr_t result = 0;
        memcpy(&result, &built_in, sizeof(result));
        return result;
    }
    if (graph == NULL || native)
        return 0;
    pthread_mutex_lock(&graph->lock);
    uintptr_t result = 0;
    if (graph->resolve_depth++ < MAX_DLLS) {
        struct graph_module *module = load_module(graph, module_name, false);
        /* A late forwarded export can introduce a DLL after startup.
         * Initialize it before exposing code. Imports of a DLL still
         * being mapped are instead attached by its dependency graph. */
        if (module && !graph->loading && nt_guest_thread_teb()!=NULL &&
            !module->attached && !module->attaching && !attach_module(graph,module))
            module=NULL;
        if (module != NULL)
            (void)pe_image_resolve_export(&module->image, name, ordinal,
                                         pe_dll_graph_resolve, graph, &result);
    }
    --graph->resolve_depth;
    pthread_mutex_unlock(&graph->lock);
    return result;
}

static uintptr_t backend_load(void *context, const char *name)
{
    struct pe_dll_graph *graph = context;
    pthread_mutex_lock(&graph->lock);
    struct graph_module *module = load_module(graph, external_request_name(graph,name), true);
    uintptr_t result = module != NULL ? (uintptr_t)module->image.base : 0;
    if (result != 0 && nt_guest_thread_teb() != NULL && !attach_module(graph, module)) {
        /* Failed initialization cannot publish an address or later fall back.
         * Keep the mapping quarantined until graph teardown. */
        module->failed=true;
        if(module->references) --module->references;
        result = 0;
    }
    pthread_mutex_unlock(&graph->lock);
    return result;
}

static uintptr_t backend_find(void *context, const char *name)
{
    struct pe_dll_graph *graph = context;
    char normalized[MAX_DLL_NAME];
    if (!valid_module_name(external_request_name(graph,name), normalized))
        return 0;
    pthread_mutex_lock(&graph->lock);
    struct graph_module *module = find_module(graph, normalized);
    const uintptr_t result = module != NULL && !module->loading && !module->failed ?
                             (uintptr_t)module->image.base : 0;
    pthread_mutex_unlock(&graph->lock);
    return result;
}

static uintptr_t backend_getproc(void *context, uintptr_t base, const char *name, uint16_t ordinal)
{
    struct pe_dll_graph *graph = context;
    pthread_mutex_lock(&graph->lock);
    struct graph_module *module = find_base(graph, base);
    uintptr_t address = 0;
    if (module != NULL)
        (void)pe_image_resolve_export(&module->image, name, ordinal,
                                     pe_dll_graph_resolve, graph, &address);
    pthread_mutex_unlock(&graph->lock);
    return address;
}

static bool backend_acquire(void *context,uintptr_t base,bool pin)
{
    struct pe_dll_graph *graph=context;
    pthread_mutex_lock(&graph->lock);
    struct graph_module *module=find_base(graph,base);
    bool ok=module && (pin || module->references<UINT32_MAX);
    if(ok) {
        if(pin) module->pinned=true;
        else ++module->references;
    }
    pthread_mutex_unlock(&graph->lock);
    return ok;
}

static bool backend_release(void *context, uintptr_t base)
{
    struct pe_dll_graph *graph = context;
    pthread_mutex_lock(&graph->lock);
    struct graph_module *module = find_base(graph, base);
    const bool valid = module && (module->references || module->pinned);
    if (valid && module->references > 0)
        --module->references;
    if (valid && module->references == 0 && !module->pinned) {
        if (module->attached) {
            (void)pe_image_run_tls_callbacks(&module->image, 0);
            (void)pe_image_run_library_entry(&module->image, 0);
            module->attached = false;
        }
        if (module->registered) {
            nt_runtime_guest_unregister_dll(base);
            module->registered = false;
        }
        pe_image_unload(&module->image);
        *module = (struct graph_module){0};
    }
    pthread_mutex_unlock(&graph->lock);
    return valid;
}

static uintptr_t backend_at(void *context, uintptr_t address)
{
    struct pe_dll_graph *graph = context;
    pthread_mutex_lock(&graph->lock);
    uintptr_t base = 0;
    for (size_t i = 0; i < MAX_DLLS; ++i) {
        const struct graph_module *module = &graph->modules[i];
        if (module->present && !module->loading && !module->failed && module->image.base != NULL &&
            address >= (uintptr_t)module->image.base &&
            address - (uintptr_t)module->image.base < module->image.size) {
            base = (uintptr_t)module->image.base;
            break;
        }
    }
    pthread_mutex_unlock(&graph->lock);
    return base;
}

static const char *backend_filename(void *context, uintptr_t base)
{
    struct pe_dll_graph *graph = context;
    pthread_mutex_lock(&graph->lock);
    struct graph_module *module = find_base(graph, base);
    /* Names live in fixed slots until process shutdown or unload. */
    const char *name = module != NULL ? module->dos_path : NULL;
    pthread_mutex_unlock(&graph->lock);
    return name;
}

static void backend_thread_event(void *context, uint32_t reason)
{
    if (reason != 2 && reason != 3)
        return;
    struct pe_dll_graph *graph = context;
    pthread_mutex_lock(&graph->lock);
    uint64_t boundary = reason == 2 ? 0 : UINT64_MAX;
    for (size_t i = 0; i < MAX_DLLS; ++i) {
        struct graph_module *selected = NULL;
        for (size_t j = 0; j < MAX_DLLS; ++j) {
            struct graph_module *candidate = &graph->modules[j];
            if (!candidate->present || !candidate->attached ||
                (reason == 2 ? candidate->attach_order <= boundary :
                               candidate->attach_order >= boundary))
                continue;
            if (selected == NULL ||
                (reason == 2 ? candidate->attach_order < selected->attach_order :
                               candidate->attach_order > selected->attach_order))
                selected = candidate;
        }
        if (selected == NULL)
            break;
        boundary = selected->attach_order;
        (void)pe_image_run_tls_callbacks(&selected->image, reason);
        (void)pe_image_run_library_entry(&selected->image, reason);
    }
    pthread_mutex_unlock(&graph->lock);
}

static bool backend_prepare_thread(void *context, struct nt_guest_thread *thread)
{
    struct pe_dll_graph *graph = context;
    if (graph == NULL || thread == NULL)
        return false;
    pthread_mutex_lock(&graph->lock);
    bool okay = true;
    for (size_t i = 0; i < MAX_DLLS; ++i) {
        const struct graph_module *module = &graph->modules[i];
        if (module->present && !module->loading && module->tls_index != 0 &&
            !nt_guest_thread_set_static_tls(thread, module->tls_index,
                module->image.base + module->image.tls.data_rva,
                module->image.tls.bytes, module->image.tls.zero_fill)) {
            okay = false;
            break;
        }
    }
    pthread_mutex_unlock(&graph->lock);
    return okay;
}

static const struct nt_external_module_backend host_module_backend = {
    .owns_native = backend_owns_native,
    .load = backend_load, .find = backend_find, .getproc = backend_getproc,
    .release = backend_release, .acquire = backend_acquire, .at = backend_at, .filename = backend_filename,
    .thread_event = backend_thread_event,
    .prepare_thread = backend_prepare_thread
};

bool pe_dll_graph_snapshot_pinned_code(
    struct pe_dll_graph *graph, struct nt_guest_code_range *out,
    size_t capacity, size_t *count)
{
    if (!graph || !count || (!out && capacity))
        return false;
    /* The executable's initial IAT has already caused recursive mapping.
     * Only pinned, completed startup loads are safe for the lifetime of
     * this particular child; explicit LoadLibrary mappings are not. */
    pthread_mutex_lock(&graph->lock);
    struct nt_guest_code_range snapshot[NT_GUEST_ADDITIONAL_CODE_MAX] = {{0}};
    size_t used = 0;
    bool valid = true;
    for (size_t i = 0; i < MAX_DLLS; ++i) {
        const struct graph_module *module = &graph->modules[i];
        if (!module->present || !module->pinned)
            continue;
        if (module->loading || module->failed || module->image.base == NULL) {
            valid = false;
            break;
        }
        if (module->image.code_size == 0)
            continue; /* Data/resource-only module is not executable. */
        if (module->image.code_rva >= module->image.size ||
            module->image.code_size >
              module->image.size - module->image.code_rva ||
            used == NT_GUEST_ADDITIONAL_CODE_MAX) {
            valid = false;
            break;
        }
        const uintptr_t begin =
            (uintptr_t)module->image.base + module->image.code_rva;
        const uintptr_t end = begin + module->image.code_size;
        if (begin == 0 || end <= begin) {
            valid = false;
            break;
        }
        snapshot[used++] = (struct nt_guest_code_range){begin, end};
    }
    if (valid && used > capacity)
        valid = false;
    if (valid) {
        if (used)
            memcpy(out, snapshot, used * sizeof(*out));
        *count = used;
    }
    pthread_mutex_unlock(&graph->lock);
    return valid;
}

void pe_dll_graph_install(struct pe_dll_graph *graph)
{
    struct nt_external_module_backend backend = host_module_backend;
    backend.context = graph;
    nt_runtime_set_external_module_backend(graph != NULL ? &backend : NULL);
}

void pe_dll_graph_uninstall(void)
{
    nt_runtime_set_external_module_backend(NULL);
}

static struct pe_dll_graph *create_graph(const char *directory,bool reviewed_fixture)
{
    if (directory == NULL)
        return NULL;
    const int fd = open(directory, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    struct pe_dll_graph *graph = calloc(1, sizeof(*graph));
    if (graph == NULL) {
        close(fd);
        return NULL;
    }
    if (!nt_provider_policy_init(&graph->providers, getenv("NT_HOST_DLL_NATIVE_ONLY"),
                                 getenv("NT_HOST_DLL_EXTERNAL_ALLOW")) ||
        !nt_provider_lock_parse(&graph->provider_lock, getenv("NT_HOST_PROVIDER_LOCK"))) {
        close(fd);
        free(graph);
        errno=EINVAL;
        return NULL;
    }
    graph->reviewed_fixture=reviewed_fixture;
    if(reviewed_fixture &&
       (graph->provider_lock.count!=1 ||
        strcmp(graph->provider_lock.id,"fixture-override") ||
        !nt_provider_lock_find(&graph->provider_lock,"msimg32.dll"))) {
        close(fd);
        free(graph);
        errno=EINVAL;
        return NULL;
    }
    pthread_mutexattr_t attrs;
    if (pthread_mutexattr_init(&attrs) != 0) {
        close(fd);
        free(graph);
        return NULL;
    }
    const int type_error = pthread_mutexattr_settype(&attrs, PTHREAD_MUTEX_RECURSIVE);
    const int lock_error = type_error == 0 ? pthread_mutex_init(&graph->lock, &attrs) : type_error;
    pthread_mutexattr_destroy(&attrs);
    if (lock_error != 0) {
        close(fd);
        free(graph);
        return NULL;
    }
    graph->directory_fd = fd;
    /* Admit the whole declared set before resolving any guest imports.
     * Each subsequent mapping rehashes the bytes it actually consumes.
     * There is no fallback to another external DLL or a native override. */
    for (size_t i = 0; i < graph->provider_lock.count; ++i) {
        const char *name = graph->provider_lock.modules[i].name;
        unsigned char *data = NULL;
        size_t length = 0;
        if (nt_provider_choose(&graph->providers, name, graph_native(graph,name)) != NT_PROVIDER_PE_LOCAL ||
            !read_dll(graph, name, &data, &length)) {
            fprintf(stderr, "Provider set admission failed: %s\n", name);
            pe_dll_graph_destroy(graph);
            errno = EACCES;
            return NULL;
        }
        free(data);
    }
    graph->next_tls_index = 1; /* EXE static TLS is always index zero. */
    return graph;
}

struct pe_dll_graph *pe_dll_graph_create(const char *directory)
{
    return create_graph(directory,false);
}

struct pe_dll_graph *pe_dll_graph_create_reviewed_fixture(const char *directory)
{
    return create_graph(directory,true);
}

bool pe_dll_graph_attach_all(struct pe_dll_graph *graph)
{
    if (graph == NULL || nt_guest_thread_teb() == NULL)
        return false;
    pthread_mutex_lock(&graph->lock);
    bool okay = true;
    for (size_t i = 0; i < MAX_DLLS; ++i)
        if (graph->modules[i].present && !attach_module(graph, &graph->modules[i])) {
            okay = false;
            break;
        }
    pthread_mutex_unlock(&graph->lock);
    return okay;
}

void pe_dll_graph_detach_all(struct pe_dll_graph *graph)
{
    if (graph == NULL)
        return;
    pthread_mutex_lock(&graph->lock);
    uint64_t boundary = UINT64_MAX;
    for (size_t i = 0; i < MAX_DLLS; ++i) {
        struct graph_module *selected = NULL;
        for (size_t j = 0; j < MAX_DLLS; ++j) {
            struct graph_module *candidate = &graph->modules[j];
            if (!candidate->present || !candidate->attached ||
                candidate->attach_order >= boundary)
                continue;
            if (selected == NULL || candidate->attach_order > selected->attach_order)
                selected = candidate;
        }
        if (selected == NULL)
            break;
        boundary = selected->attach_order;
        (void)pe_image_run_tls_callbacks(&selected->image, 0);
        (void)pe_image_run_library_entry(&selected->image, 0);
        selected->attached = false;
    }
    for (size_t i = 0; i < MAX_DLLS; ++i) {
        struct graph_module *module = &graph->modules[i];
        if (module->present && module->registered) {
            nt_runtime_guest_unregister_dll((uintptr_t)module->image.base);
            module->registered = false;
        }
    }
    pthread_mutex_unlock(&graph->lock);
}

void pe_dll_graph_destroy(struct pe_dll_graph *graph)
{
    if (graph == NULL)
        return;
    pe_dll_graph_detach_all(graph);
    for (size_t i = 0; i < MAX_DLLS; ++i)
        if (graph->modules[i].present && !graph->modules[i].loading)
            pe_image_unload(&graph->modules[i].image);
    pthread_mutex_destroy(&graph->lock);
    close(graph->directory_fd);
    free(graph);
}
