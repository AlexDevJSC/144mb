/* SPDX-License-Identifier: MIT */
#include "host_profile_policy.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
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
    puts("PASS host profile policy");
    return 0;
}
