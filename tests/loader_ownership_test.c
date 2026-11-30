/* SPDX-License-Identifier: MIT */
#include "ntnative/runtime.h"
#include "dll_graph.h"
#include "compat.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

int main(int argc,char **argv)
{
    assert(argc==2);
    assert(nt_runtime_module_declared("MSIMG32.DLL"));
    assert(nt_runtime_module_declared("api-ms-win-core-file-l1-1-0.dll"));
    assert(!nt_runtime_module_declared("guest_companion.dll"));
    struct pe_dll_graph *g=pe_dll_graph_create(argv[1]);
    assert(g);
    pe_dll_graph_install(g);
    /* Directory contains a real guest_companion DLL under msimg32.dll.
     * Static resolution and dynamic lookup must agree with the native
     * module owner, not expose the foreign GuestAnswer export. */
    assert(pe_dll_graph_resolve("msimg32.dll","GuestAnswer",0,g)==0);
    uintptr_t h=nt_LoadLibraryA("msimg32.dll");
    assert(h && nt_GetProcAddress(h,"GuestAnswer")==NULL);
    assert(nt_FreeLibrary(h));
    pe_dll_graph_uninstall();
    pe_dll_graph_destroy(g);
    puts("PASS built-in module ownership, static/dynamic resolution parity");
    return 0;
}
