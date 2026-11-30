/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "ntnative/runtime.h"
#include <stdlib.h>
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
    assert(setenv("NT_HOST_DLL_EXTERNAL_ALLOW","",1)==0);
    struct pe_dll_graph *g=pe_dll_graph_create(argv[1]);
    assert(g);
    pe_dll_graph_install(g);
    /* Changing the host env after graph creation must not change ownership. */
    assert(setenv("NT_HOST_DLL_EXTERNAL_ALLOW","guest_companion.dll",1)==0);
    assert(pe_dll_graph_resolve("guest_companion.dll","GuestAnswer",0,g)==0);
    assert(nt_LoadLibraryA("guest_companion.dll")==0);
    assert(pe_dll_graph_resolve("kernel32","GetLastError",0,g)!=0);
    /* Directory contains a real guest_companion DLL under msimg32.dll.
     * Static resolution and dynamic lookup must agree with the native
     * module owner, not expose the foreign GuestAnswer export. */
    assert(pe_dll_graph_resolve("msimg32.dll","GuestAnswer",0,g)==0);
    uintptr_t h=nt_LoadLibraryA("msimg32.dll");
    assert(h && nt_GetProcAddress(h,"GuestAnswer")==NULL);
    assert(nt_FreeLibrary(h));
    pe_dll_graph_uninstall();
    pe_dll_graph_destroy(g);
    g=pe_dll_graph_create(argv[1]);
    assert(g);
    pe_dll_graph_install(g);
    assert(pe_dll_graph_resolve("guest_companion.dll","GuestAnswer",0,g)!=0);
    h=nt_LoadLibraryA("guest_companion.dll");
    assert(h && nt_GetProcAddress(h,"GuestAnswer")!=NULL);
    assert(nt_FreeLibrary(h));
    pe_dll_graph_uninstall();
    pe_dll_graph_destroy(g);
    assert(setenv("NT_HOST_DLL_EXTERNAL_ALLOW","../bad.dll",1)==0);
    assert(pe_dll_graph_create(argv[1])==NULL);
    puts("PASS built-in and local provider selection, frozen policy, static/dynamic parity");
    return 0;
}
