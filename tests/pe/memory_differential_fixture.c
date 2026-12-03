/* SPDX-License-Identifier: MIT */
#include "differential_emit.h"
__declspec(dllimport) LONG NTAPI NtAllocateVirtualMemory(HANDLE,void **,uintptr_t,SIZE_T *,ULONG,ULONG);
__declspec(dllimport) LONG NTAPI NtFreeVirtualMemory(HANDLE,void **,SIZE_T *,ULONG);
int import_fixture_entry(void)
{
    diff_header();
    HANDLE proc=GetCurrentProcess();
    static const SIZE_T requests[]={0,1,4095,4096,4097,8193};
    static const SIZE_T offsets[]={0,1,4095,4096,4097},lens[]={1,2,4096,4097};
    for(unsigned i=0;i<6;++i){
        void *base=NULL;SIZE_T size=requests[i],zero=0;
        MEMORY_BASIC_INFORMATION m={0};SIZE_T q=0;DWORD fr=UINT32_MAX;
        LONG status=NtAllocateVirtualMemory(proc,&base,0,&size,MEM_RESERVE,PAGE_READWRITE);
        if(!status&&base){q=VirtualQuery(base,&m,sizeof(m));fr=(DWORD)NtFreeVirtualMemory(proc,&base,&zero,MEM_RELEASE);}
        diff_begin("memory.reserve",i,"OBSERVED");diff_field("requested_size",requests[i]);
        diff_field("ntstatus",(DWORD)status);diff_field("returned_size",size);
        if(!status){diff_field("query_ok",q!=0);diff_field("state",m.State);diff_field("release_status",fr);}
        diff_end();
    }
    for(unsigned i=0;i<5;++i)for(unsigned j=0;j<4;++j){
        void *base=NULL;SIZE_T size=16384;
        LONG rs=NtAllocateVirtualMemory(proc,&base,0,&size,MEM_RESERVE,PAGE_READWRITE);
        unsigned index=i*4+j;
        if(rs||!base){diff_problem("memory.commit",index,"ERROR",(DWORD)rs);continue;}
        void *p=(BYTE*)base+offsets[i];SIZE_T z=lens[j],zero=0;
        LONG status=NtAllocateVirtualMemory(proc,&p,0,&z,MEM_COMMIT,PAGE_READWRITE);
        MEMORY_BASIC_INFORMATION m={0};SIZE_T q=!status?VirtualQuery(p,&m,sizeof(m)):0;
        uintptr_t off=(uintptr_t)p-(uintptr_t)base;
        LONG fr=NtFreeVirtualMemory(proc,&base,&zero,MEM_RELEASE);
        diff_begin("memory.commit",index,"OBSERVED");
        diff_field("reserve_size",16384);diff_field("input_offset",offsets[i]);diff_field("input_size",lens[j]);
        diff_field("ntstatus",(DWORD)status);diff_field("returned_size",z);diff_field("returned_offset",off);
        diff_field("query_ok",q!=0);diff_field("state",m.State);diff_field("protect",m.Protect);
        diff_field("region_size",m.RegionSize);diff_field("release_status",(DWORD)fr);diff_end();
    }
    BYTE *b=VirtualAlloc(NULL,12288,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if(b){
        DWORD old=0;SetLastError(0);BOOL ok=VirtualProtect(b+4096,4096,PAGE_READONLY,&old);
        DWORD e=ok?0:GetLastError();
        diff_begin("memory.protect",0,"OBSERVED");diff_field("offset",4096);diff_field("size",4096);
        diff_field("requested_protect",PAGE_READONLY);diff_field("ok",ok!=0);diff_field("old_protect",old);diff_field("last_error",e);diff_end();
        if(!VirtualFree(b,0,MEM_RELEASE))return 2;
    }else diff_problem("memory.protect",0,"ERROR",GetLastError());
    b=VirtualAlloc(NULL,12288,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    if(b){
        void *p=b+4095;SIZE_T z=2;
        LONG status=NtFreeVirtualMemory(proc,&p,&z,MEM_DECOMMIT);
        DWORD states[3]={0};
        for(unsigned i=0;i<3;++i){MEMORY_BASIC_INFORMATION m={0};VirtualQuery(b+i*4096,&m,sizeof(m));states[i]=m.State;}
        uintptr_t off=(uintptr_t)p-(uintptr_t)b;void *base=b;SIZE_T zero=0;
        LONG fr=NtFreeVirtualMemory(proc,&base,&zero,MEM_RELEASE);
        diff_begin("memory.decommit",0,"OBSERVED");diff_field("input_offset",4095);diff_field("input_size",2);
        diff_field("ntstatus",(DWORD)status);diff_field("returned_size",z);diff_field("returned_offset",off);
        diff_field("state_page0",states[0]);diff_field("state_page1",states[1]);diff_field("state_page2",states[2]);
        diff_field("release_status",(DWORD)fr);diff_end();
    }else diff_problem("memory.decommit",0,"ERROR",GetLastError());
    HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,4096,NULL);
    BYTE *v=section?MapViewOfFile(section,FILE_MAP_READ|FILE_MAP_WRITE,0,0,4096):NULL;
    BYTE *v2=v?MapViewOfFile(section,FILE_MAP_READ,0,0,4096):NULL;
    if(v&&v2){
        v[0]=42;v[4095]=99;
        diff_begin("memory.section",0,"OBSERVED");diff_field("view_size",4096);
        diff_field("first_byte",v2[0]);diff_field("last_byte",v2[4095]);diff_end();
    }else diff_problem("memory.section",0,"ERROR",GetLastError());
    if(v2&&!UnmapViewOfFile(v2))return 3;
    if(v&&!UnmapViewOfFile(v))return 4;
    if(section&&!CloseHandle(section))return 5;
    return diff_finish(29);
}
