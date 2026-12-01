/* SPDX-License-Identifier: MIT */
#include "host_profile_policy.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    assert(nt_host_present_mode(NULL)==NT_PRESENT_DIRECT);
    assert(nt_host_present_mode("direct")==NT_PRESENT_DIRECT);
    assert(nt_host_present_mode("diagnostic-readback")==NT_PRESENT_DIAGNOSTIC);
    assert(nt_host_present_mode("")==NT_PRESENT_INVALID);
    assert(nt_host_present_mode("auto")==NT_PRESENT_INVALID);
    assert(nt_host_render_minor("renderD128")==128);
    assert(nt_host_render_minor("renderD255")==255);
    assert(nt_host_render_minor("renderD127")<0 && nt_host_render_minor("renderD256")<0);
    assert(nt_host_render_minor("/dev/dri/renderD128")<0 && nt_host_render_minor("card0")<0);
    assert(nt_host_render_minor("../renderD128")<0 && nt_host_render_minor(NULL)<0);
    assert(nt_host_gpu_sync_valid(NULL) && nt_host_gpu_sync_valid("ntsync") && nt_host_gpu_sync_valid("nt-event"));
    assert(!nt_host_gpu_sync_valid("") && !nt_host_gpu_sync_valid("auto"));
    assert(nt_host_render_vendor_matches("amd","0x1002\n",7));
    assert(!nt_host_render_vendor_matches("amd","0x8086\n",7));
    assert(!nt_host_render_vendor_matches("amd","0x1002\nextra",12));
    assert(!nt_host_render_vendor_matches("amd","0x10xx\n",7));
    assert(!nt_host_render_vendor_matches("cpu","0x1002\n",7));
    assert(nt_host_render_vendor_matches("auto",NULL,0));
    assert(nt_host_gpu_valid(NULL) && nt_host_gpu_valid("auto") && nt_host_gpu_valid("amd"));
    assert(!nt_host_gpu_valid("") && !nt_host_gpu_valid("AMD"));
    assert(nt_host_gpu_match("auto",0,true)==0);
    assert(nt_host_gpu_match("amd",0x1002,false)==1);
    assert(nt_host_gpu_match("amd",0x1002,true)==-1);
    assert(nt_host_gpu_match("intel",0x8086,false)==1);
    assert(nt_host_gpu_match("nvidia",0x10de,false)==1);
    assert(nt_host_gpu_match("cpu",0,true)==1);
    assert(nt_host_gpu_match("cpu",0,false)==-1);
    assert(nt_host_dll_list_valid(NULL) && nt_host_dll_list_valid(""));
    assert(nt_host_dll_list_valid("a.dll,b-c.dll,foo.bar.dll"));
    assert(!nt_host_dll_list_valid("a.dll,a.dll") && !nt_host_dll_list_valid("a.dll,"));
    assert(!nt_host_dll_list_valid("../x.dll") && !nt_host_dll_list_valid("a..dll") && !nt_host_dll_list_valid("A.dll"));
    assert(nt_host_dll_native_only("a.dll,b-c.dll","B-C.DLL"));
    assert(!nt_host_dll_native_only("a.dll,b-c.dll","c.dll"));
    assert(!nt_host_dll_native_only("a.dll,a.dll","a.dll"));
    struct nt_provider_policy policy;
    assert(nt_provider_policy_init(&policy,NULL,NULL));
    assert(nt_provider_choose(&policy,"foo.dll",false)==NT_PROVIDER_PE_LOCAL);
    assert(nt_provider_choose(&policy,"foo.dll",true)==NT_PROVIDER_NATIVE);
    char allow[]="foo.dll,bar.dll";
    assert(nt_provider_policy_init(&policy,"bar.dll",allow));
    allow[0]='x';
    assert(nt_provider_choose(&policy,"FOO.DLL",false)==NT_PROVIDER_PE_LOCAL);
    assert(nt_provider_choose(&policy,"bar.dll",false)==NT_PROVIDER_DENIED);
    assert(nt_provider_choose(&policy,"other.dll",false)==NT_PROVIDER_DENIED);
    assert(nt_provider_choose(&policy,"other.dll",true)==NT_PROVIDER_NATIVE);
    assert(nt_provider_policy_init(&policy,NULL,""));
    assert(nt_provider_choose(&policy,"foo.dll",false)==NT_PROVIDER_DENIED);
    assert(!nt_provider_policy_init(&policy,NULL,"../foo.dll"));
    assert(!nt_provider_policy_init(&policy,"a.dll,a.dll",NULL));
    puts("PASS host profile and whole-module provider policy");
    return 0;
}
