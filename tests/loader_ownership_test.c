/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "ntnative/runtime.h"
#include <stdlib.h>
#include "dll_graph.h"
#include "compat.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>


/* The Make target provisions a disposable directory and supplies the
 * SHA256 of the actual MinGW-built companion fixture. */
static void check_locked_set(const char *dir, const char *digest)
{
    char lock[256], bad[256], file[4096], saved[4096];
    const char *prefix = "1:fixture:0123456789abcdef0123456789abcdef01234567:";
    assert(strlen(digest)==64);
    assert(snprintf(lock,sizeof(lock),"%sguest_companion.dll=%s",prefix,digest)<(int)sizeof(lock));
    assert(snprintf(file,sizeof(file),"%s/guest_companion.dll",dir)<(int)sizeof(file));
    assert(snprintf(saved,sizeof(saved),"%s/companion.saved",dir)<(int)sizeof(saved));
    assert(unsetenv("NT_HOST_DLL_NATIVE_ONLY")==0);
    assert(unsetenv("NT_HOST_DLL_EXTERNAL_ALLOW")==0);
    assert(setenv("NT_HOST_PROVIDER_LOCK",lock,1)==0);
    struct pe_dll_graph *g=pe_dll_graph_create(dir);
    assert(g);
    assert(setenv("NT_HOST_PROVIDER_LOCK","invalid",1)==0);
    pe_dll_graph_install(g);
    assert(pe_dll_graph_resolve("guest_companion.dll","GuestAnswer",0,g)!=0);
    uintptr_t h=nt_LoadLibraryA("guest_companion.dll");
    assert(h && nt_GetProcAddress(h,"GuestAnswer")!=NULL);
    assert(nt_FreeLibrary(h));
    assert(pe_dll_graph_resolve("kernel32","GetLastError",0,g)!=0);
    assert(pe_dll_graph_resolve("msimg32.dll","GuestAnswer",0,g)==0);
    assert(pe_dll_graph_resolve("unlisted.dll","GuestAnswer",0,g)==0);
    assert(nt_LoadLibraryA("unlisted.dll")==0);
    pe_dll_graph_uninstall();
    pe_dll_graph_destroy(g);
    assert(pe_dll_graph_create(dir)==NULL);

    /* Fail admission even before imports when one digest or owner is wrong. */
    memcpy(bad,lock,strlen(lock)+1);
    bad[strlen(bad)-1]=bad[strlen(bad)-1]=='0'?'1':'0';
    assert(setenv("NT_HOST_PROVIDER_LOCK",bad,1)==0);
    assert(pe_dll_graph_create(dir)==NULL);
    assert(snprintf(bad,sizeof(bad),"%smsimg32.dll=%s",prefix,digest)<(int)sizeof(bad));
    assert(setenv("NT_HOST_PROVIDER_LOCK",bad,1)==0);
    assert(pe_dll_graph_create(dir)==NULL);
    assert(snprintf(bad,sizeof(bad),"%smissing.dll=%s",prefix,digest)<(int)sizeof(bad));
    assert(setenv("NT_HOST_PROVIDER_LOCK",bad,1)==0);
    assert(pe_dll_graph_create(dir)==NULL);
    assert(setenv("NT_HOST_PROVIDER_LOCK",lock,1)==0);
    assert(setenv("NT_HOST_DLL_EXTERNAL_ALLOW","",1)==0);
    assert(pe_dll_graph_create(dir)==NULL);
    assert(unsetenv("NT_HOST_DLL_EXTERNAL_ALLOW")==0);

    /* Replace the file AFTER admission; mapping must reverify bytes. */
    g=pe_dll_graph_create(dir);
    assert(g);
    assert(rename(file,saved)==0);
    FILE *fp=fopen(file,"wb");
    assert(fp && fputs("changed",fp)>=0 && fclose(fp)==0);
    assert(pe_dll_graph_resolve("guest_companion.dll","GuestAnswer",0,g)==0);
    assert(unlink(file)==0 && rename(saved,file)==0);
    pe_dll_graph_destroy(g);
    /* The fixture replacement is admitted only by the explicit host
     * constructor, not by normal user profile text. */
    assert(snprintf(bad,sizeof(bad),"1:fixture-override:0123456789abcdef0123456789abcdef01234567:msimg32.dll=%s",digest)<(int)sizeof(bad));
    assert(setenv("NT_HOST_PROVIDER_LOCK",bad,1)==0);
    assert(pe_dll_graph_create(dir)==NULL);
    assert(nt_runtime_resolve("msimg32.dll","AlphaBlend")!=NULL);
    g=pe_dll_graph_create_reviewed_fixture(dir);
    assert(g);
    pe_dll_graph_install(g);
    assert(nt_runtime_module_declared("msimg32.dll"));
    assert(nt_runtime_resolve("msimg32.dll","AlphaBlend")==NULL);
    assert(pe_dll_graph_resolve("MSIMG32.DLL","GuestAnswer",0,g)!=0);
    assert(pe_dll_graph_resolve("msimg32.dll","AlphaBlend",0,g)==0);
    h=nt_LoadLibraryA("C:\\Windows\\System32\\MSIMG32.DLL");
    assert(h && nt_GetProcAddress(h,"GuestAnswer")!=NULL);
    assert(nt_GetProcAddress(h,"AlphaBlend")==NULL);
    assert(nt_FreeLibrary(h));
    assert(pe_dll_graph_resolve("kernel32","GetLastError",0,g)!=0);
    pe_dll_graph_uninstall();
    pe_dll_graph_destroy(g);
    assert(nt_runtime_resolve("msimg32.dll","AlphaBlend")!=NULL);
    assert(unsetenv("NT_HOST_PROVIDER_LOCK")==0);
    puts("PASS versioned PE provider set admission, revalidation and whole-module fixture replacement");
}

int main(int argc,char **argv)
{
    if (argc==3) { check_locked_set(argv[1],argv[2]); return 0; }
    assert(argc==2);
    assert(unsetenv("NT_HOST_PROVIDER_LOCK")==0);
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
